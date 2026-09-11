/*
gcc -O2 -Wall -o I2C_Write I2C_Write.c \
      -L. \
      -lft4222 -lftd2xx \
      -lpthread -lrt -ldl \
      -Wl,-rpath,.

 *   sudo ./I2C_Write --list                 列出對照表與偵測結果
 *   sudo ./I2C_Write --all                  兩片都燒 (PBI 模式)
 *   sudo ./I2C_Write --all fd               兩片都燒 (User_Code 模式)
 *   sudo ./I2C_Write --panel 0              只燒 panel0
 *   sudo ./I2C_Write --usb 1-2.3            依實體埠位指定
 *   sudo ./I2C_Write                        無參數 = --all
 *
 * 其他選項:
 *   --no-reset        略過 PanelReset
 *   --gamma           額外寫入內建 Gamma_Table (預設關閉)
 *   --delay <ms>      每筆指令間隔 (預設 20)
 *
 * panel 編號由下方 g_panelMap[] 的實體 USB 埠位決定,
 * 不隨 USB 列舉順序或插拔順序改變。
 *
 * 離開碼:bitmask。bit0=第0片失敗, bit1=第1片失敗 ... 0 表示全部成功。
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <time.h>

#include "ftd2xx.h"
#include "libft4222.h"

#include "RM69C00.h"

/* ======================================================================
   高精度計時輔助函式 (CLOCK_MONOTONIC，精度達奈秒/微秒級)
====================================================================== */
static inline struct timespec TimeNow(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts;
}

static inline double TimeDiffSec(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) +
           (double)(end.tv_nsec - start.tv_nsec) * 1e-9;
}

static inline double TimeDiffMs(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) * 1000.0 +
           (double)(end.tv_nsec - start.tv_nsec) * 1e-6;
}

/* RM69C00.c 中的 Mode 定義在 main.h,這裡自行補上 */
typedef enum { PBI = 0, FD = 1 } Mode;

/* ======================================================================
   【要改就改這裡】Panel 對照表
   usb  : dmesg -w / lsusb -t 顯示的實體埠位,例如 1-2.1
   name : 顯示名稱
   表格順序即 panel 編號:第 0 列 = --panel 0
   ※ 請與 Gamma_Write.c 的 g_panelMap[] 保持一致
====================================================================== */
typedef struct {
    const char *usb;
    const char *name;
} PanelMap;

static const PanelMap g_panelMap[] = {
    { "1-2.1", "LEFT"  },   /* J6 上層 USB */
    { "1-2.3", "RIGHT" },   /* J7 上層 USB */
};
#define PANEL_COUNT ((int)(sizeof(g_panelMap) / sizeof(g_panelMap[0])))

/* ---------------- 參數設定 ---------------- */
#define PANEL_ADDR_7BIT     0x40                       /* 0x80 >> 1 */
#define ROW_STRIDE          (CMDDATA_LENGTH_MAX + 1)   /* 每列 6 bytes */
#define WRITE_RETRY         5
#define ABORT_AFTER_FAILS   8
#define I2C_KBPS            400
#define TABLE_ROWS(t)       (sizeof(t) / sizeof((t)[0]))

#define MAX_CHIPS           8

/* Reset 時序。
 * LEGACY_RESET_SEQ = 1 : 保留原本 2 圈 500ms 的目視序列 (約 2 秒/片)
 * LEGACY_RESET_SEQ = 0 : 精簡版 (約 0.12 秒/片)
 */
#define LEGACY_RESET_SEQ    0
#define RESET_HIGH_US       1000
#define RESET_LOW_US        1000
#define RESET_WAIT_US       120000

#define ENUM_SETTLE_MS      1000
#define ENUM_STEP_MS         100

/* ---------------- 全域選項 ---------------- */
static int  g_cmdDelayUs = 100;
static bool g_doReset    = true;
static bool g_doGamma    = false;

/* ======================================================================
   sysfs:找出每顆 FT4222 的實體 USB 埠位
====================================================================== */
#define SYSFS_USB_DIR   "/sys/bus/usb/devices"
#define MAX_USB_NODES   64

typedef struct {
    char port[32];      /* 1-2.1 */
    int  busnum;
    int  devnum;
    char serial[32];
} UsbNode;

static UsbNode g_usb[MAX_USB_NODES];
static int     g_usbCount = 0;

static int SysReadStr(const char *dir, const char *attr, char *out, size_t n)
{
    char   path[512];
    FILE  *f;
    size_t len;

    snprintf(path, sizeof(path), "%s/%s/%s", SYSFS_USB_DIR, dir, attr);
    f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)n, f)) { fclose(f); return -1; }
    fclose(f);

    len = strlen(out);
    while (len && (out[len-1] == '\n' || out[len-1] == '\r' || out[len-1] == ' '))
        out[--len] = '\0';
    return 0;
}

static int SysReadInt(const char *dir, const char *attr)
{
    char buf[32];
    if (SysReadStr(dir, attr, buf, sizeof(buf)) != 0) return -1;
    return (int)strtol(buf, NULL, 10);
}

static void ScanUsbNodes(void)
{
    DIR           *d;
    struct dirent *e;

    g_usbCount = 0;
    d = opendir(SYSFS_USB_DIR);
    if (!d)
    {
        printf("[警告] 無法開啟 %s,埠位判定將失效\n", SYSFS_USB_DIR);
        return;
    }

    while ((e = readdir(d)) != NULL)
    {
        char     vid[16], pid[16], prod[64];
        UsbNode *u;

        if (e->d_name[0] == '.')                continue;
        if (strchr(e->d_name, ':'))             continue;   /* 介面節點 */
        if (strncmp(e->d_name, "usb", 3) == 0)  continue;   /* root hub */

        if (SysReadStr(e->d_name, "idVendor",  vid, sizeof(vid)) != 0) continue;
        if (SysReadStr(e->d_name, "idProduct", pid, sizeof(pid)) != 0) continue;
        if (strcasecmp(vid, "0403") != 0) continue;

        prod[0] = '\0';
        SysReadStr(e->d_name, "product", prod, sizeof(prod));
        if (strcasecmp(pid, "601c") != 0 && strstr(prod, "FT4222") == NULL)
            continue;

        if (g_usbCount >= MAX_USB_NODES) break;
        u = &g_usb[g_usbCount++];
        memset(u, 0, sizeof(*u));
        snprintf(u->port, sizeof(u->port), "%s", e->d_name);
        u->busnum = SysReadInt(e->d_name, "busnum");
        u->devnum = SysReadInt(e->d_name, "devnum");
        SysReadStr(e->d_name, "serial", u->serial, sizeof(u->serial));
    }
    closedir(d);
}

/* locId → 實體埠位:序號 → bus/dev → locId nibble 拓撲,三段式比對 */
static const char *ResolveUsbPath(DWORD locId, const char *serial)
{
    int i;

    if (serial && serial[0])
    {
        size_t l = strlen(serial);
        for (i = 0; i < g_usbCount; i++)
        {
            if (g_usb[i].serial[0] == '\0') continue;
            if (strcmp(g_usb[i].serial, serial) == 0)
                return g_usb[i].port;
            /* D2XX 會在晶片序號後面加介面字母 A/B */
            if (l > 1 && strlen(g_usb[i].serial) == l - 1
                && strncmp(g_usb[i].serial, serial, l - 1) == 0)
                return g_usb[i].port;
        }
    }

    {   /* locId = (bus<<12) | (devnum<<4) | interface */
        int bus = (int)((locId >> 12) & 0xF);
        int dev = (int)((locId >> 4)  & 0xFF);
        for (i = 0; i < g_usbCount; i++)
            if (g_usb[i].busnum == bus && g_usb[i].devnum == dev)
                return g_usb[i].port;
    }

    {   /* nibble 拓撲: 0x1211 → "1-2.1" */
        char  path[32];
        int   tmp[16], n = 0, k, len;
        DWORD v = locId >> 4;

        while (v && n < 16) { tmp[n++] = (int)(v & 0xF); v >>= 4; }
        if (n >= 2)
        {
            len = snprintf(path, sizeof(path), "%d-%d", tmp[n-1], tmp[n-2]);
            for (k = n - 3; k >= 0 && len < (int)sizeof(path) - 4; k--)
                len += snprintf(path + len, sizeof(path) - len, ".%d", tmp[k]);
            for (i = 0; i < g_usbCount; i++)
                if (strcmp(g_usb[i].port, path) == 0)
                    return g_usb[i].port;
        }
    }
    return NULL;
}

/* ======================================================================
   FT4222 晶片列舉:把 A/B 兩個 interface 收斂成一顆晶片
====================================================================== */
typedef struct {
    DWORD locBase;
    DWORD locA, locB;
    bool  hasA, hasB;
    char  usbPath[32];
} Chip;

static Chip g_chip[MAX_CHIPS];
static int  g_chipCount = 0;

static int FindOrAddChip(DWORD base)
{
    int i;
    for (i = 0; i < g_chipCount; i++)
        if (g_chip[i].locBase == base)
            return i;

    if (g_chipCount >= MAX_CHIPS)
        return -1;

    memset(&g_chip[g_chipCount], 0, sizeof(Chip));
    g_chip[g_chipCount].locBase = base;
    return g_chipCount++;
}

static int EnumerateChips(void)
{
    DWORD     n = 0, i;
    FT_STATUS st;

    g_chipCount = 0;
    ScanUsbNodes();

    st = FT_CreateDeviceInfoList(&n);
    if (st != FT_OK)
    {
        printf("[錯誤] FT_CreateDeviceInfoList 失敗, status=%d\n", (int)st);
        return -1;
    }
    if (n == 0)
    {
        printf("[錯誤] 找不到任何 FTDI 裝置 (請確認 USB 連接,並以 sudo 執行)\n");
        return -1;
    }

    for (i = 0; i < n; i++)
    {
        DWORD     flags = 0, type = 0, id = 0, locId = 0;
        char      serial[16] = {0};
        char      desc[64]   = {0};
        FT_HANDLE h = NULL;
        DWORD     base;
        int       idx;

        if (FT_GetDeviceInfoDetail(i, &flags, &type, &id, &locId,
                                   serial, desc, &h) != FT_OK)
            continue;

        if (strstr(desc, "FT4222") == NULL)
            continue;

        base = locId & 0xFFFFFFF0u;
        idx  = FindOrAddChip(base);
        if (idx < 0)
            continue;

        if (g_chip[idx].usbPath[0] == '\0')
        {
            const char *up = ResolveUsbPath(locId, serial);
            if (up)
                snprintf(g_chip[idx].usbPath,
                         sizeof(g_chip[idx].usbPath), "%s", up);
        }

        if (strstr(desc, "FT4222 A") != NULL || (locId & 0xF) == 1)
        {
            g_chip[idx].locA = locId;
            g_chip[idx].hasA = true;
        }
        else if (strstr(desc, "FT4222 B") != NULL || (locId & 0xF) == 2)
        {
            g_chip[idx].locB = locId;
            g_chip[idx].hasB = true;
        }
    }

    return g_chipCount;
}

static int FindChipByUsb(const char *usb)
{
    int i;
    for (i = 0; i < g_chipCount; i++)
        if (g_chip[i].usbPath[0] && strcmp(g_chip[i].usbPath, usb) == 0)
            return i;
    return -1;
}

/* 本程式需要 A (I2C) 與 B (GPIO Reset) 兩個 interface */
static bool AllMappedReady(const bool *selected)
{
    int i;
    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (selected && !selected[i])
            continue;
        int c = FindChipByUsb(g_panelMap[i].usb);
        if (c < 0 || !g_chip[c].hasA || !g_chip[c].hasB)
            return false;
    }
    return true;
}

static int EnumerateChipsStable(const bool *selected)
{
    int  waited = 0, n;
    bool warned = false;

    for (;;)
    {
        n = EnumerateChips();

        if (n > 0 && AllMappedReady(selected))
        {
            if (waited > 0)
                printf("[提示] 等待 %d ms 後 USB 列舉完成 (%d 顆)\n", waited, n);
            return n;
        }

        if (waited >= ENUM_SETTLE_MS)
            break;

        if (!warned)
        {
            printf("[提示] USB 列舉尚未完成,等待中...\n");
            warned = true;
        }

        usleep(ENUM_STEP_MS * 1000);
        waited += ENUM_STEP_MS;
    }

    if (n <= 0)
        printf("[錯誤] 等待 %d ms 後仍找不到 FT4222\n", ENUM_SETTLE_MS);
    else
        printf("[警告] 等待 %d ms 後仍有對照表中的埠位不完整,繼續嘗試\n",
               ENUM_SETTLE_MS);
    return n;
}

static void ListPanels(void)
{
    int i;

    printf("\n=== Panel 對照 (依內建埠位表) ===\n");
    for (i = 0; i < PANEL_COUNT; i++)
    {
        int c = FindChipByUsb(g_panelMap[i].usb);
        printf("  [%d] %-6s usb=%-9s ", i, g_panelMap[i].name, g_panelMap[i].usb);
        if (c < 0)
            printf("未連接\n");
        else
            printf("base=0x%08X A=0x%08X B=0x%08X %s\n",
                   (unsigned)g_chip[c].locBase,
                   (unsigned)g_chip[c].locA, (unsigned)g_chip[c].locB,
                   (g_chip[c].hasA && g_chip[c].hasB) ? "OK" : "interface 不完整");
    }

    printf("\n--- 目前掃到的 FT4222 ---\n");
    if (g_chipCount == 0)
        printf("  (無)\n");
    for (i = 0; i < g_chipCount; i++)
    {
        int j, mapped = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (g_chip[i].usbPath[0]
                && strcmp(g_chip[i].usbPath, g_panelMap[j].usb) == 0)
            { mapped = 1; break; }

        printf("  usb=%-9s base=0x%08X A=%c B=%c %s\n",
               g_chip[i].usbPath[0] ? g_chip[i].usbPath : "?",
               (unsigned)g_chip[i].locBase,
               g_chip[i].hasA ? 'Y' : '-',
               g_chip[i].hasB ? 'Y' : '-',
               mapped ? "" : "← 不在對照表內,不會被燒");
    }
    printf("\n");
}

/* ======================================================================
   I2C 寫入基本動作
====================================================================== */
static int I2C_RandomWrite_1_Byte(FT_HANDLE ftHandle, uint8 slaveAddr,
                                  uint8 cmd, uint8 data)
{
    uint8  buf[2] = { cmd, data };
    uint16 bytesTransferred = 0;
    FT4222_STATUS status;

    status = FT4222_I2CMaster_Write(ftHandle, slaveAddr,
                                    buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf))
        return 1;

    return 0;
}

static int I2C_RandomWrite_2_Byte(FT_HANDLE ftHandle, uint8 slaveAddr,
                                  uint8 cmd, uint8 data, uint8 data2)
{
    uint8  buf[3] = { cmd, data, data2 };
    uint16 bytesTransferred = 0;
    FT4222_STATUS status;

    status = FT4222_I2CMaster_Write(ftHandle, slaveAddr,
                                    buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf))
        return 1;

    return 0;
}

/* ======================================================================
   讀表送指令
====================================================================== */
static int SendInitTable(FT_HANDLE ftHandle, uint8 slaveAddr,
                         const uint8_t (*table)[ROW_STRIDE], size_t rows,
                         const char *tableName, const char *panelName)
{
    int             failCount  = 0;
    int             consecFail = 0;
    size_t          i;
    size_t          validRows  = 0;
    struct timespec tStart     = TimeNow();
    double          pureI2cSec = 0.0;

    printf("[%s] === 開始寫入 %s (%zu 列) ===\n", panelName, tableName, rows);

    for (i = 0; i < rows; i++)
    {
        const uint8_t *row = table[i];
        uint8_t        len = row[0];
        uint8_t        cmd = row[1];
        uint8_t        d0  = row[2];
        uint8_t        d1  = row[3];
        int            rc;
        int            retry;

        if (len == 0xFF)                 /* 表格結束符號 */
            break;

        validRows++;

        struct timespec tCmd0 = TimeNow();
        if (len <= 1)
            rc = I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, cmd, d0);
        else if (len == 2)
            rc = I2C_RandomWrite_2_Byte(ftHandle, slaveAddr, cmd, d0, d1);
        else
        {
            printf("[%s][警告] 第 %zu 列 len=%u 不支援,已跳過\n",
                   panelName, i, len);
            continue;
        }
        struct timespec tCmd1 = TimeNow();
        pureI2cSec += TimeDiffSec(tCmd0, tCmd1);

        if (rc != 0)
        {
            for (retry = 0; retry < WRITE_RETRY; retry++)
            {
                /* 失敗多半是 bus 卡住,重試前先重置控制器 */
                FT4222_I2CMaster_Reset(ftHandle);

                struct timespec tRetry0 = TimeNow();
                if (len <= 1)
                    rc = I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, cmd, d0);
                else
                    rc = I2C_RandomWrite_2_Byte(ftHandle, slaveAddr, cmd, d0, d1);
                struct timespec tRetry1 = TimeNow();
                pureI2cSec += TimeDiffSec(tRetry0, tRetry1);

                if (rc == 0)
                    break;
            }

            if (rc != 0)
            {
                failCount++;
                consecFail++;

                if (len <= 1)
                    printf("[%s][錯誤] 第 %zu 列寫入失敗: cmd=0x%02X, data=0x%02X\n",
                           panelName, i, cmd, d0);
                else
                    printf("[%s][錯誤] 第 %zu 列寫入失敗: cmd=0x%02X, data=0x%02X 0x%02X\n",
                           panelName, i, cmd, d0, d1);

                if (consecFail >= ABORT_AFTER_FAILS)
                {
                    printf("[%s][錯誤] 連續 %d 列失敗,判定面板未連接,"
                           "中止此片剩餘指令\n", panelName, consecFail);
                    failCount++;
                    break;
                }
            }
            else
            {
                consecFail = 0;
                printf("[%s][提示] 第 %zu 列 cmd=0x%02X 重試後成功\n",
                       panelName, i, cmd);
            }
        }
        else
        {
            consecFail = 0;
        }

        if (g_cmdDelayUs > 0)
            usleep(g_cmdDelayUs);
    }

    struct timespec tEnd = TimeNow();
    double totalSec = TimeDiffSec(tStart, tEnd);
    double totalMs  = TimeDiffMs(tStart, tEnd);
    double pureMs   = pureI2cSec * 1000.0;
    double avgMs    = (validRows > 0) ? (pureMs / validRows) : 0.0;

    printf("[%s] === %s 寫入結束, 失敗 %d 筆, 耗時: %.6f 秒 (%.3f ms) [純 I2C: %.6f 秒 (%.3f ms), 平均每筆: %.3f ms] ===\n",
           panelName, tableName, failCount,
           totalSec, totalMs, pureI2cSec, pureMs, avgMs);
    return failCount;
}

static int InitPanel(FT_HANDLE ftHandle, uint8 slaveAddr, Mode m,
                     const char *panelName)
{
    switch (m)
    {
    case PBI:
        return SendInitTable(ftHandle, slaveAddr,
                             PBI_Initial_Table, TABLE_ROWS(PBI_Initial_Table),
                             "PBI_Initial_Table", panelName);
    case FD:
        return SendInitTable(ftHandle, slaveAddr,
                             User_Code, TABLE_ROWS(User_Code),
                             "User_Code", panelName);
    default:
        printf("[%s][錯誤] 未知模式\n", panelName);
        return -1;
    }
}

static int SendGammaTable(FT_HANDLE ftHandle, uint8 slaveAddr,
                          const char *panelName)
{
    return SendInitTable(ftHandle, slaveAddr,
                         (const uint8_t (*)[ROW_STRIDE])Gamma_Table,
                         TABLE_ROWS(Gamma_Table), "Gamma_Table", panelName);
}

/* ======================================================================
   Reset:使用該顆晶片的 B interface
====================================================================== */
static bool PanelReset(DWORD locB, const char *panelName)
{
    struct timespec tStart = TimeNow();
    FT_HANDLE ftHandle = NULL;
    FT_STATUS ftStatus;
    GPIO_Dir  gpioDir[4];

    ftStatus = FT_OpenEx((PVOID)(uintptr_t)locB, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        struct timespec tEnd = TimeNow();
        printf("[%s][錯誤] 無法開啟 GPIO 裝置 loc=0x%08X (code=%d) (耗時: %.6f 秒)\n",
               panelName, (unsigned)locB, (int)ftStatus, TimeDiffSec(tStart, tEnd));
        return false;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);
    FT4222_SetClock(ftHandle, SYS_CLK_80);

    gpioDir[0] = GPIO_OUTPUT;
    gpioDir[1] = GPIO_OUTPUT;
    gpioDir[2] = GPIO_OUTPUT;
    gpioDir[3] = GPIO_OUTPUT;
    FT4222_GPIO_Init(ftHandle, gpioDir);

    FT4222_SetSuspendOut(ftHandle, false);       /* 啟用 GPIO2 */
    FT4222_SetWakeUpInterrupt(ftHandle, false);  /* 啟用 GPIO3 */

#if LEGACY_RESET_SEQ
    {
        int i;
        for (i = 0; i < 2; i++)
        {
            printf("[%s] 迴圈 %d: Pin 15 -> HIGH\n", panelName, i + 1);
            FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
            usleep(500000);

            printf("[%s] 迴圈 %d: Pin 15 -> LOW\n", panelName, i + 1);
            FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 0);
            usleep(500000);
        }
    }
#else
    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    usleep(RESET_HIGH_US);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 0);
    usleep(RESET_LOW_US);
#endif

    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1);
    usleep(RESET_WAIT_US);

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);

    struct timespec tEnd = TimeNow();
    printf("[%s] PanelReset 完成, 耗時: %.6f 秒 (%.3f ms)\n",
           panelName, TimeDiffSec(tStart, tEnd), TimeDiffMs(tStart, tEnd));
    return true;
}

/* ======================================================================
   單片完整流程:reset → I2C init → gamma
   回傳 0 = 成功
====================================================================== */
static int ProcessPanel(int panelIdx, Mode mode)
{
    struct timespec tPanelStart = TimeNow();
    const PanelMap *m = &g_panelMap[panelIdx];
    FT_HANDLE       ftHandle = NULL;
    FT_STATUS       ftStatus;
    FT4222_STATUS   ft4222Status;
    const Chip     *c;
    int             chipIdx;
    int             failCount = 0;
    int             rc;

    printf("\n──────────────────────────────────────────────\n");
    printf(" [%d] %s  (usb=%s)  mode=%s\n",
           panelIdx, m->name, m->usb, (mode == FD) ? "User_Code" : "PBI");
    printf("──────────────────────────────────────────────\n");

    chipIdx = FindChipByUsb(m->usb);
    if (chipIdx < 0)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] usb=%s 上找不到 FT4222,跳過 (耗時: %.6f 秒)\n",
               m->name, m->usb, TimeDiffSec(tPanelStart, tPanelEnd));
        return 1;
    }

    c = &g_chip[chipIdx];
    if (!c->hasA || !c->hasB)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] interface 不完整 (A=%c B=%c),跳過 (耗時: %.6f 秒)\n",
               m->name, c->hasA ? 'Y' : '-', c->hasB ? 'Y' : '-',
               TimeDiffSec(tPanelStart, tPanelEnd));
        return 1;
    }

    /* ---------- 1. Reset ---------- */
    if (g_doReset)
    {
        if (!PanelReset(c->locB, m->name))
        {
            struct timespec tPanelEnd = TimeNow();
            printf("[%s][錯誤] PanelReset 失敗, 中止此 panel (耗時: %.6f 秒)\n",
                   m->name, TimeDiffSec(tPanelStart, tPanelEnd));
            return 1;
        }
    }
    else
    {
        printf("[%s] 略過 Reset\n", m->name);
    }

    /* ---------- 2. 開啟 I2C Master ---------- */
    ftStatus = FT_OpenEx((PVOID)(uintptr_t)c->locA, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] 無法開啟 I2C 裝置 loc=0x%08X (code=%d) (耗時: %.6f 秒)\n",
               m->name, (unsigned)c->locA, (int)ftStatus,
               TimeDiffSec(tPanelStart, tPanelEnd));
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);
    FT4222_SetClock(ftHandle, SYS_CLK_80);

    ft4222Status = FT4222_I2CMaster_Init(ftHandle, I2C_KBPS);
    if (ft4222Status != FT4222_OK)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] I2C 初始化失敗: %d (耗時: %.6f 秒)\n",
               m->name, ft4222Status, TimeDiffSec(tPanelStart, tPanelEnd));
        FT_Close(ftHandle);
        return 1;
    }

    /* ---------- 3. 讀表送指令 ---------- */
    rc = InitPanel(ftHandle, PANEL_ADDR_7BIT, mode, m->name);
    if (rc < 0)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] InitPanel 失敗 (耗時: %.6f 秒)\n",
               m->name, TimeDiffSec(tPanelStart, tPanelEnd));
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }
    failCount += rc;

    if (g_doGamma)
        failCount += SendGammaTable(ftHandle, PANEL_ADDR_7BIT, m->name);

    /* ---------- 4. 釋放資源 ---------- */
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);

    struct timespec tPanelEnd = TimeNow();
    double panelSec = TimeDiffSec(tPanelStart, tPanelEnd);
    double panelMs  = TimeDiffMs(tPanelStart, tPanelEnd);

    if (failCount == 0)
        printf("[%s] 全部指令寫入成功, 耗時: %.6f 秒 (%.3f ms)。\n", m->name, panelSec, panelMs);
    else
        printf("[%s] 共有 %d 筆指令寫入失敗, 耗時: %.6f 秒 (%.3f ms)。\n", m->name, failCount, panelSec, panelMs);

    return (failCount == 0) ? 0 : 1;
}

/* ======================================================================
   pthread 雙執行緒平行處理
====================================================================== */
typedef struct {
    int  panelIdx;
    Mode mode;
    int  result;
} PanelThreadArg;

static void *I2CPanelThread(void *arg)
{
    PanelThreadArg *p = (PanelThreadArg *)arg;
    p->result = ProcessPanel(p->panelIdx, p->mode);
    return NULL;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "用法: sudo %s [選項] [pbi|fd]\n"
        "\n"
        "  --list            列出對照表與偵測結果後離開\n"
        "  --all             燒錄全部 panel (預設)\n"
        "  --panel <N>       只燒錄第 N 片 (可重複)\n"
        "  --usb <X-Y.Z>     依實體 USB 埠位指定 (可重複)\n"
        "  --no-reset        略過 PanelReset\n"
        "  --gamma           額外寫入內建 Gamma_Table (預設關閉)\n"
        "  --delay <ms>      每筆指令間隔,預設 0.1 (原本為 20)\n"
        "  pbi | fd          初始化表格模式,預設 pbi\n"
        "\n"
        "內建 panel 對照表 (要改請修改原始碼 g_panelMap[] 後重新編譯):\n",
        prog);

    for (i = 0; i < PANEL_COUNT; i++)
        printf("  panel%d  usb=%-9s name=%s\n",
               i, g_panelMap[i].usb, g_panelMap[i].name);

    printf("\n離開碼為 bitmask:bit0=第0片失敗, bit1=第1片失敗 ... "
           "0 表示全部成功\n");
}

int main(int argc, char *argv[])
{
    struct timespec tStartMain = TimeNow();
    Mode        mode      = PBI;
    bool        doList    = false;
    bool        selectAll = true;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount = 0;
    int         result = 0;
    int         i;

    memset(selected, 0, sizeof(selected));

    /* ---------- 解析參數 ---------- */
    for (i = 1; i < argc; i++)
    {
        const char *a = argv[i];

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)
        {
            Usage(argv[0]);
            return 0;
        }
        else if (strcmp(a, "--list") == 0)      doList = true;
        else if (strcmp(a, "--all") == 0)       selectAll = true;
        else if (strcmp(a, "--no-reset") == 0)  g_doReset = false;
        else if (strcmp(a, "--gamma") == 0)     g_doGamma = true;
        else if (strcmp(a, "--panel") == 0 && i + 1 < argc)
        {
            int idx = atoi(argv[++i]);
            if (idx < 0 || idx >= PANEL_COUNT)
            {
                printf("[錯誤] --panel %d 超出範圍 (0~%d)\n",
                       idx, PANEL_COUNT - 1);
                return 0xFF;
            }
            selected[idx] = true;
            selectAll = false;
        }
        else if (strcmp(a, "--usb") == 0 && i + 1 < argc)
        {
            if (wantUsbCount < PANEL_COUNT)
                wantUsb[wantUsbCount++] = argv[++i];
            else
                i++;
            selectAll = false;
        }
        else if (strcmp(a, "--delay") == 0 && i + 1 < argc)
        {
            g_cmdDelayUs = atoi(argv[++i]) * 1000;
            if (g_cmdDelayUs < 0) g_cmdDelayUs = 0;
        }
        else if (strcasecmp(a, "fd") == 0)      mode = FD;
        else if (strcasecmp(a, "pbi") == 0)     mode = PBI;
        else
        {
            printf("[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    /* ---------- --usb 與 --all 換算成 index ---------- */
    for (i = 0; i < wantUsbCount; i++)
    {
        int j, hit = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (strcmp(g_panelMap[j].usb, wantUsb[i]) == 0)
            { selected[j] = true; hit = 1; break; }
        if (!hit)
            printf("[警告] usb=%s 不在內建對照表內\n", wantUsb[i]);
    }

    if (selectAll)
        for (i = 0; i < PANEL_COUNT; i++)
            selected[i] = true;

    /* ---------- 列舉裝置 ---------- */
    if (EnumerateChipsStable(selectAll ? NULL : selected) <= 0)
        return 0xFF;

    if (doList)
    {
        ListPanels();
        return 0;
    }

    ListPanels();

    /* ---------- pthread 雙執行緒平行執行 ---------- */
    {
        int chosen = 0;
        pthread_t threads[PANEL_COUNT];
        PanelThreadArg threadArgs[PANEL_COUNT];
        bool threadStarted[PANEL_COUNT];
        memset(threadStarted, 0, sizeof(threadStarted));

        for (i = 0; i < PANEL_COUNT; i++)
            if (selected[i]) chosen++;

        if (chosen == 0)
        {
            printf("[錯誤] 沒有選到任何 panel\n");
            return 0xFF;
        }

        struct timespec tBurnStart = TimeNow();
        printf("\n=== 啟動平行燒錄 (%d 片 panel 同時執行) ===\n", chosen);

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (!selected[i])
                continue;

            threadArgs[i].panelIdx = i;
            threadArgs[i].mode     = mode;
            threadArgs[i].result   = 0;

            if (pthread_create(&threads[i], NULL, I2CPanelThread, &threadArgs[i]) != 0)
            {
                printf("[%s][警告] 無法建立 pthread 執行緒,改為直接執行\n", g_panelMap[i].name);
                threadArgs[i].result = ProcessPanel(i, mode);
            }
            else
            {
                threadStarted[i] = true;
            }
        }

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (threadStarted[i])
            {
                pthread_join(threads[i], NULL);
            }
            if (selected[i] && threadArgs[i].result != 0)
            {
                result |= (1 << i);
            }
        }

        struct timespec tBurnEnd = TimeNow();
        printf("\n=== 平行燒錄完成, 總耗時: %.6f 秒 (%.3f ms) ===\n",
               TimeDiffSec(tBurnStart, tBurnEnd), TimeDiffMs(tBurnStart, tBurnEnd));
    }

    printf("\n==============================================\n");
    if (result == 0)
        printf("全部 panel 初始化成功。\n");
    else
    {
        printf("有 panel 失敗,bitmask = 0x%02X:", result);
        for (i = 0; i < PANEL_COUNT; i++)
            if (result & (1 << i))
                printf(" %s", g_panelMap[i].name);
        printf("\n");
    }

    struct timespec tMainEnd = TimeNow();
    printf("操作完成,設備已關閉, 程式總執行時間: %.6f 秒 (%.3f ms)。\n",
           TimeDiffSec(tStartMain, tMainEnd), TimeDiffMs(tStartMain, tMainEnd));

    return result;
}