/*
 * I2C_Read.c  —  FT4222 I2C Master 暫存器回讀工具 (支援雙面板指定與實體 USB 埠位拓撲)
 *
gcc -O2 -Wall -o I2C_Read I2C_Read.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
 
 * 或使用 g++：
 *   g++ -O2 -Wall -o I2C_Read I2C_Read.c \
 *       -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
 *
 * 執行範例：
 *   sudo ./I2C_Read --list                  // 列出對照表與 USB 偵測結果
 *   sudo ./I2C_Read --panel 0               // 只讀 panel 0 (LEFT, usb 1-2.1) 預設清單
 *   sudo ./I2C_Read --panel 1               // 只讀 panel 1 (RIGHT, usb 1-2.3) 預設清單
 *   sudo ./I2C_Read --usb 1-2.1             // 依實體 USB 埠位指定 panel 0
 *   sudo ./I2C_Read --all                   // 兩片都讀
 *   sudo ./I2C_Read                         // 無參數 = 讀取所有連線的 panel
 *
 * 指定暫存器範例：
 *   sudo ./I2C_Read --panel 0 0x40 0x22     // 讀取 panel 0 之 page 0x40 的 0x22 (1 byte)
 *   sudo ./I2C_Read --panel 1 0x40 0x22 4   // 讀取 panel 1 之 page 0x40 從 0x22 起連續 4 bytes
 *   sudo ./I2C_Read --panel 0 0x61 0x00 0x2A// 讀取 panel 0 之 page 0x61 GOUT mapping (42 bytes)
 *   sudo ./I2C_Read 0x40 0x22               // 讀取所有 panel 之 0x40 0x22
 *
 * 離開碼：bitmask。bit0=第0片失敗, bit1=第1片失敗 ... 0 表示全部成功。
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

#ifdef __cplusplus
extern "C" {
#endif
#include "ftd2xx.h"
#include "libft4222.h"
#ifdef __cplusplus
}
#endif
#include "ft4222_lock.h"

/* ======================================================================
   高精度計時輔助函式 (CLOCK_MONOTONIC)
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

/* ======================================================================
   Panel 對照表 (與 I2C_Write.c / SPI_Read.c / Gamma_Write.c 保持完全一致)
   usb  : dmesg -w / lsusb -t 顯示的實體埠位 (例如 1-2.1)
   name : 顯示名稱
   第 0 列 = --panel 0 (LEFT), 第 1 列 = --panel 1 (RIGHT)
====================================================================== */
typedef struct {
    const char *usb;
    const char *name;
} PanelMap;

static const PanelMap g_panelMap[] = {
    { "1-2.1", "LEFT"  },   /* J6 上層 USB - panel 0 */
    { "1-2.3", "RIGHT" },   /* J7 上層 USB - panel 1 */
};
#define PANEL_COUNT ((int)(sizeof(g_panelMap) / sizeof(g_panelMap[0])))

/* ---------------- I2C 與裝置參數 ---------------- */
#define DEFAULT_SLAVE_ADDR    0x40
#define DEFAULT_I2C_KBPS      100
#define MAX_CHIPS             8
#define ENUM_SETTLE_MS        1000
#define ENUM_STEP_MS          100

#define RESET_HIGH_US         1000
#define RESET_LOW_US          1000
#define RESET_WAIT_US         120000

/* I2C Master flag (對應 libft4222.h 的 I2C_MasterFlag) */
#define I2C_F_NONE            0x80
#define I2C_F_START           0x02
#define I2C_F_REPEATED_START  0x03
#define I2C_F_STOP            0x04
#define I2C_F_START_AND_STOP  0x06

/* 全域設定 */
static uint8 g_slaveAddr        = DEFAULT_SLAVE_ADDR;
static int   g_i2cKbps          = DEFAULT_I2C_KBPS;
static int   g_useRepeatedStart = 1;     /* 1 = Repeated START, 0 = Write+Read 相容模式 */
static bool  g_doReset          = false; /* 讀取暫存器預設不 Reset 面板，避免狀態遺失 */

/* ======================================================================
   sysfs: 找出每顆 FT4222 的實體 USB 埠位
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
        printf("[警告] 無法開啟 %s，埠位判定將失效\n", SYSFS_USB_DIR);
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

/* locId → 實體埠位：序號 → bus/dev → locId nibble 拓撲，三段式比對 */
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
   FT4222 晶片列舉：將 A/B 兩個 interface 收斂成一顆晶片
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
        printf("[錯誤] 找不到任何 FTDI 裝置 (請確認 USB 連接，並以 sudo 執行)\n");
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

static bool AllMappedReady(const bool *selected, bool needReset)
{
    int i;
    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (selected && !selected[i])
            continue;
        int c = FindChipByUsb(g_panelMap[i].usb);
        if (c < 0 || !g_chip[c].hasA)
            return false;
        if (needReset && !g_chip[c].hasB)
            return false;
    }
    return true;
}

static int EnumerateChipsStable(const bool *selected, bool needReset)
{
    int  waited = 0, n;
    bool warned = false;

    for (;;)
    {
        n = EnumerateChips();

        if (n > 0 && AllMappedReady(selected, needReset))
        {
            if (waited > 0)
                printf("[提示] 等待 %d ms 後 USB 列舉完成 (%d 顆)\n", waited, n);
            return n;
        }

        if (waited >= ENUM_SETTLE_MS)
            break;

        if (!warned)
        {
            printf("[提示] USB 列舉尚未完成，等待中...\n");
            warned = true;
        }

        usleep(ENUM_STEP_MS * 1000);
        waited += ENUM_STEP_MS;
    }

    if (n <= 0)
        printf("[錯誤] 等待 %d ms 後仍找不到 FT4222\n", ENUM_SETTLE_MS);
    else if (!AllMappedReady(selected, needReset))
        printf("[警告] 等待 %d ms 後仍有對照表中的埠位不完整，繼續嘗試\n", ENUM_SETTLE_MS);

    return n;
}

static void ListPanels(void)
{
    int i;

    printf("\n=== Panel 對照表 (依實體 USB 埠位) ===\n");
    for (i = 0; i < PANEL_COUNT; i++)
    {
        int c = FindChipByUsb(g_panelMap[i].usb);
        printf("  [%d] %-6s usb=%-9s ", i, g_panelMap[i].name, g_panelMap[i].usb);
        if (c < 0)
            printf("未連接\n");
        else
            printf("base=0x%08X A=0x%08X B=0x%08X [A:%s B:%s]\n",
                   (unsigned)g_chip[c].locBase,
                   (unsigned)g_chip[c].locA, (unsigned)g_chip[c].locB,
                   g_chip[c].hasA ? "OK" : "MISS",
                   g_chip[c].hasB ? "OK" : "MISS");
    }

    printf("\n--- 目前掃描到的 FT4222 ---\n");
    if (g_chipCount == 0)
        printf("  (無任何 FT4222 裝置)\n");
    for (i = 0; i < g_chipCount; i++)
    {
        int j, mapped = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (g_chip[i].usbPath[0] && strcmp(g_chip[i].usbPath, g_panelMap[j].usb) == 0)
            { mapped = 1; break; }

        printf("  usb=%-9s base=0x%08X A=%c B=%c %s\n",
               g_chip[i].usbPath[0] ? g_chip[i].usbPath : "?",
               (unsigned)g_chip[i].locBase,
               g_chip[i].hasA ? 'Y' : '-',
               g_chip[i].hasB ? 'Y' : '-',
               mapped ? "(已對應)" : "(不在對照表內)");
    }
    printf("\n");
}

/* ======================================================================
   PanelReset (使用 FT4222 Interface B GPIO)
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
        printf("[%s][錯誤] 無法開啟 GPIO 裝置 loc=0x%08X (code=%d)\n",
               panelName, (unsigned)locB, (int)ftStatus);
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

    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    usleep(RESET_HIGH_US);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 0);
    usleep(RESET_LOW_US);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1);
    usleep(RESET_WAIT_US);

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);

    struct timespec tEnd = TimeNow();
    printf("[%s] PanelReset 完成，耗時: %.3f ms\n",
           panelName, TimeDiffMs(tStart, tEnd));
    return true;
}

/* ======================================================================
   印出 I2C controller 狀態，方便除錯
====================================================================== */
static void DumpI2CStatus(FT_HANDLE ftHandle, const char *panelName, const char *tag)
{
    uint8 cs = 0;
    if (FT4222_I2CMaster_GetStatus(ftHandle, &cs) == FT4222_OK) {
        printf("    [%s][I2C狀態] %s: 0x%02X %s%s%s%s\n",
               panelName ? panelName : "I2C", tag, cs,
               (cs & 0x20) ? "(BUS_BUSY) " : "",
               (cs & 0x10) ? "(ARB_LOST) " : "",
               (cs & 0x08) ? "(NACK) "     : "",
               (cs & 0x01) ? "(BUSY) "     : "");
    }
}

/* ======================================================================
   單一暫存器寫入（用來切 page，例如 0xFE = 0x40）
====================================================================== */
static int WriteI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 value, const char *panelName)
{
    uint8  buf[2] = { addr, value };
    uint16 bytesTransferred = 0;

    FT4222_STATUS status =
        FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf)) {
        printf("[%s][錯誤] 寫入暫存器失敗: addr=0x%02X, value=0x%02X, status=%d, 已傳輸=%d/%d\n",
               panelName ? panelName : "I2C", addr, value, status, bytesTransferred, (int)sizeof(buf));
        DumpI2CStatus(ftHandle, panelName, "write");
        return -1;
    }

    usleep(2000);
    return 0;
}

/* ======================================================================
   核心：回讀 N 個 byte
   流程：[START] slave+W, regAddr, [Repeated START] slave+R, data..., [STOP]
   回傳 0 = 成功, -1 = 失敗
====================================================================== */
static int ReadI2CRegs(FT_HANDLE ftHandle, uint8 slaveAddr,
                       uint8 startAddr, uint8 *outBuf, uint16 length, const char *panelName)
{
    uint16        xfer   = 0;
    FT4222_STATUS status;
    uint8         addr   = startAddr;

    if (outBuf == NULL || length == 0) return -1;

    memset(outBuf, 0, length);

    if (g_useRepeatedStart) {
        /* 第 1 段：送出要讀的暫存器位址，不送 STOP */
        status = FT4222_I2CMaster_WriteEx(ftHandle, slaveAddr,
                                          I2C_F_START, &addr, 1, &xfer);
        if (status != FT4222_OK || xfer != 1) {
            printf("[%s][錯誤] 送出暫存器位址失敗: addr=0x%02X, status=%d, 已傳輸=%d/1\n",
                   panelName ? panelName : "I2C", startAddr, status, xfer);
            DumpI2CStatus(ftHandle, panelName, "set addr");
            return -1;
        }

        /* 第 2 段：Repeated START 後讀資料，最後送 STOP */
        xfer = 0;
        status = FT4222_I2CMaster_ReadEx(ftHandle, slaveAddr,
                                         I2C_F_REPEATED_START | I2C_F_STOP,
                                         outBuf, length, &xfer);
    } else {
        /* 相容模式：Write 完整帶 STOP，再獨立發一次 Read */
        status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, &addr, 1, &xfer);
        if (status != FT4222_OK || xfer != 1) {
            printf("[%s][錯誤] 送出暫存器位址失敗(相容模式): addr=0x%02X, status=%d\n",
                   panelName ? panelName : "I2C", startAddr, status);
            DumpI2CStatus(ftHandle, panelName, "set addr");
            return -1;
        }
        usleep(1000);

        xfer = 0;
        status = FT4222_I2CMaster_Read(ftHandle, slaveAddr, outBuf, length, &xfer);
    }

    if (status != FT4222_OK || xfer != length) {
        printf("[%s][錯誤] 回讀失敗: addr=0x%02X, status=%d, 已讀=%d/%d bytes\n",
               panelName ? panelName : "I2C", startAddr, status, xfer, length);
        DumpI2CStatus(ftHandle, panelName, "read");
        return -1;
    }

    usleep(1000);
    return 0;
}

/* 讀取單一暫存器 */
static int ReadI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 *outValue, const char *panelName)
{
    return ReadI2CRegs(ftHandle, slaveAddr, addr, outValue, 1, panelName);
}

/* ======================================================================
   切換 page 後連續 dump 一段暫存器，並排版輸出
====================================================================== */
static int DumpPageRange(FT_HANDLE ftHandle, uint8 slaveAddr,
                         uint8 page, uint8 startAddr, int count, const char *panelName)
{
    int   i;
    int   fail = 0;
    uint8 value;

    if (count <= 0) return -1;
    if (startAddr + count > 0x100) count = 0x100 - startAddr;

    printf("\n===== [%s] Page 0x%02X : 0x%02X ~ 0x%02X (共 %d bytes) =====\n",
           panelName, page, startAddr, (uint8)(startAddr + count - 1), count);

    if (WriteI2CReg(ftHandle, slaveAddr, 0xFE, page, panelName) != 0) {
        printf("[%s][錯誤] 切換 page 0x%02X 失敗，略過此區段\n", panelName, page);
        return count;
    }

    /* 逐 byte 讀取：面板 IC 多半不支援 auto-increment，逐一讀最保險 */
    for (i = 0; i < count; i++) {
        uint8 addr = (uint8)(startAddr + i);

        if (i % 8 == 0) printf("  0x%02X: ", addr);

        if (ReadI2CReg(ftHandle, slaveAddr, addr, &value, panelName) == 0) {
            printf("%02X ", value);
        } else {
            printf("-- ");
            fail++;
        }

        if (i % 8 == 7 || i == count - 1) printf("\n");
    }

    return fail;
}

/* ======================================================================
   預設回讀清單
====================================================================== */
typedef struct {
    uint8       page;
    uint8       addr;
    const char *desc;
} RegItem;

static const RegItem g_defaultList[] = {
    { 0x42, 0xA0, "dswap"                  },
    { 0x42, 0xA3, "8-bit / 10-bit"         },
    { 0x42, 0xA4, "SEL_BIST / ENG_BIST"    },
    { 0x00, 0x2D, "display on/off"         },
    { 0x40, 0x56, "掃描方向 (CRL)"         },
    { 0x40, 0x22, "H解析度 [11:8]"         },
    { 0x40, 0x23, "H解析度 [7:0]  (1036)"  },
    { 0x40, 0x24, "V解析度 [11:8]"         },
    { 0x40, 0x25, "V解析度 [7:0]  (660)"   },
    { 0x40, 0x01, "VBP"                    },
    { 0x40, 0x15, "T1A [15:8]"             },
    { 0x40, 0x16, "T1A [7:0]"              },
    { 0x49, 0x00, "MUX 設定"               },
    { 0x53, 0x20, "VGMP"                   },
    { 0x53, 0x21, "VGMP"                   },
    { 0x53, 0x22, "VGMP"                   },
    { 0x53, 0x50, "VGSP1/2"                },
    { 0x72, 0x32, "EMC_prd_times"          },
    { 0x97, 0x00, "Pattern gen enable"     },
    { 0x97, 0x01, "Pattern select"         },
};

static int ReadDefaultList(FT_HANDLE ftHandle, uint8 slaveAddr, const char *panelName)
{
    int   i;
    int   fail  = 0;
    int   total = (int)(sizeof(g_defaultList) / sizeof(g_defaultList[0]));
    uint8 lastPage = 0xFF;
    uint8 value;

    printf("\n===== [%s] 預設暫存器回讀清單 =====\n", panelName);
    printf("Page  Addr  Value  說明\n");
    printf("----  ----  -----  --------------------------------\n");

    for (i = 0; i < total; i++) {
        const RegItem *r = &g_defaultList[i];

        /* page 相同就不重複切換，加快速度 */
        if (r->page != lastPage) {
            if (WriteI2CReg(ftHandle, slaveAddr, 0xFE, r->page, panelName) != 0) {
                printf("0x%02X  0x%02X   ----  %s  (切 page 失敗)\n",
                       r->page, r->addr, r->desc);
                fail++;
                lastPage = 0xFF;
                continue;
            }
            lastPage = r->page;
        }

        if (ReadI2CReg(ftHandle, slaveAddr, r->addr, &value, panelName) == 0) {
            printf("0x%02X  0x%02X   0x%02X  %s\n", r->page, r->addr, value, r->desc);
        } else {
            printf("0x%02X  0x%02X   ----  %s  (讀取失敗)\n",
                   r->page, r->addr, r->desc);
            fail++;
        }
    }

    return fail;
}

/* ======================================================================
   單片完整回讀流程
====================================================================== */
static int ProcessReadPanel(int panelIdx, int usePage, uint8 page, uint8 addr, int count)
{
    const PanelMap *m = &g_panelMap[panelIdx];
    int chipIdx = FindChipByUsb(m->usb);

    printf("\n──────────────────────────────────────────────\n");
    printf(" [%d] %s  (usb=%s)\n", panelIdx, m->name, m->usb);
    printf("──────────────────────────────────────────────\n");

    if (chipIdx < 0) {
        printf("[%s][錯誤] usb=%s 上找不到 FT4222，跳過\n", m->name, m->usb);
        return 1;
    }

    const Chip *c = &g_chip[chipIdx];
    if (!c->hasA) {
        printf("[%s][錯誤] FT4222 Interface A (I2C Master) 缺失\n", m->name);
        return 1;
    }

    /* 1. Panel Reset (選用) */
    if (g_doReset) {
        if (c->hasB) {
            PanelReset(c->locB, m->name);
            usleep(100000);
        } else {
            printf("[%s][警告] Interface B 缺失，略過 Reset\n", m->name);
        }
    }

    /* 2. 精確開啟該晶片的 Interface A */
    FT_HANDLE ftHandle = NULL;
    FT_STATUS ftStatus = FT_OpenEx((PVOID)(uintptr_t)c->locA, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK) {
        printf("[%s][錯誤] 無法開啟 I2C 裝置 loc=0x%08X，錯誤代碼: %d\n",
               m->name, (unsigned)c->locA, (int)ftStatus);
        if (ftStatus == 3) {
            printf("[%s][排查提示] 代碼 3 (FT_DEVICE_NOT_OPENED) 常見原因：\n", m->name);
            printf("    1. 背景服務 (如 dbv.service) 正在執行並占用 FT4222 -> 請執行: sudo systemctl stop dbv.service\n");
            printf("    2. 其他殘留行程占用 -> 請執行: sudo killall -9 dbv I2C_Write SPI_Read 2>/dev/null\n");
            printf("    3. Linux 核心 ftdi_sio 模組搶占 -> 請執行: sudo rmmod ftdi_sio usbserial 2>/dev/null\n");
        }
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);
    FT4222_SetClock(ftHandle, SYS_CLK_80);

    /* 3. 初始化 I2C Master */
    FT4222_STATUS ft4222Status = FT4222_I2CMaster_Init(ftHandle, g_i2cKbps);
    if (ft4222Status != FT4222_OK) {
        printf("[%s][錯誤] I2C 初始化失敗: %d\n", m->name, ft4222Status);
        FT_Close(ftHandle);
        return 1;
    }

    FT4222_I2CMaster_Reset(ftHandle);
    usleep(10000);

    printf("[%s] Slave Address = 0x%02X, 讀取模式 = %s, I2C 速率 = %d kbps\n",
           m->name, g_slaveAddr,
           g_useRepeatedStart ? "Repeated START" : "Write+Read (相容模式)",
           g_i2cKbps);

    /* 4. 執行回讀 */
    int fail = 0;
    if (usePage) {
        fail = DumpPageRange(ftHandle, g_slaveAddr, page, addr, count, m->name);
    } else {
        fail = ReadDefaultList(ftHandle, g_slaveAddr, m->name);
    }

    /* 5. 釋放資源 */
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);

    if (fail == 0) {
        printf("[%s] 全部回讀成功。\n", m->name);
    } else {
        printf("[%s] 共有 %d 筆回讀失敗。\n", m->name, fail);
    }

    return (fail == 0) ? 0 : 1;
}

/* ======================================================================
   Usage說明
====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "用法: sudo %s [選項] [page] [addr] [count]\n"
        "\n"
        "選項:\n"
        "  --list            列出對照表與 USB 偵測結果後離開\n"
        "  --all             讀取全部 panel (預設)\n"
        "  --panel <N>       指定讀取第 N 片 (0~%d, 可重複)\n"
        "  --usb <X-Y.Z>     依實體 USB 埠位指定 (可重複，例如 1-2.1 或 1-2.3)\n"
        "  --reset           讀取前執行 PanelReset (預設關閉，保護現有設定)\n"
        "  --compat          使用 Write+Read 代替 Repeated START (部分 IC 需開啟)\n"
        "  --kbps <N>        I2C 時脈速率 (kbps, 預設 %d)\n"
        "  --slave <addr>    I2C Slave Address (預設 0x%02X)\n"
        "\n"
        "暫存器指定參數 (選填):\n"
        "  [page]            目標 Page (例如 0x40 或 64)\n"
        "  [addr]            起始暫存器位址 (例如 0x22)\n"
        "  [count]           連續讀取 byte 數 (預設 1)\n"
        "\n"
        "內建 panel 對照表：\n",
        prog, PANEL_COUNT - 1, DEFAULT_I2C_KBPS, DEFAULT_SLAVE_ADDR);

    for (i = 0; i < PANEL_COUNT; i++)
        printf("  panel%d  usb=%-9s name=%s\n",
               i, g_panelMap[i].usb, g_panelMap[i].name);

    printf("\n範例：\n"
           "  sudo %s --panel 0                 // 讀取 panel 0 預設清單\n"
           "  sudo %s --panel 1                 // 讀取 panel 1 預設清單\n"
           "  sudo %s --panel 0 0x40 0x22       // 讀取 panel 0 之 page 0x40 addr 0x22\n"
           "  sudo %s --panel 1 0x40 0x22 4     // 讀取 panel 1 之 page 0x40 addr 0x22 起 4 bytes\n"
           "  sudo %s 0x40 0x22                 // 讀取所有 panel 之 0x40 0x22\n"
           "\n離開碼為 bitmask: bit0=第0片失敗, bit1=第1片失敗 ... 0 表示全部成功\n",
           prog, prog, prog, prog, prog);
}

/* ======================================================================
   main
====================================================================== */
int main(int argc, char *argv[])
{
    struct timespec tStartMain = TimeNow();
    bool        doList         = false;
    bool        selectAll      = true;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount   = 0;
    int         result         = 0;
    int         i;

    int         usePage        = 0;
    uint8       page           = 0x00;
    uint8       addr           = 0x00;
    int         count          = 1;
    const char *posArgs[3];
    int         posArgCount    = 0;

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
        else if (strcmp(a, "--list") == 0)        doList = true;
        else if (strcmp(a, "--all") == 0)         selectAll = true;
        else if (strcmp(a, "--reset") == 0)       g_doReset = true;
        else if (strcmp(a, "--compat") == 0)      g_useRepeatedStart = 0;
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
        else if (strcmp(a, "--kbps") == 0 && i + 1 < argc)
        {
            g_i2cKbps = atoi(argv[++i]);
            if (g_i2cKbps <= 0) g_i2cKbps = DEFAULT_I2C_KBPS;
        }
        else if (strcmp(a, "--slave") == 0 && i + 1 < argc)
        {
            g_slaveAddr = (uint8)strtoul(argv[++i], NULL, 0);
        }
        else if (a[0] == '-')
        {
            printf("[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
        else
        {
            if (posArgCount < 3)
                posArgs[posArgCount++] = a;
        }
    }

    /* 解析位置參數 [page] [addr] [count] */
    if (posArgCount >= 2)
    {
        page  = (uint8)strtoul(posArgs[0], NULL, 0);
        addr  = (uint8)strtoul(posArgs[1], NULL, 0);
        count = (posArgCount >= 3) ? (int)strtol(posArgs[2], NULL, 0) : 1;
        if (count <= 0) count = 1;
        usePage = 1;
    }
    else if (posArgCount == 1)
    {
        printf("[錯誤] 暫存器讀取至少需要指定 [page] 與 [addr]，例如: %s 0x40 0x22\n\n", argv[0]);
        Usage(argv[0]);
        return 0xFF;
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
    int ft_lock_fd = ft4222_lock_acquire("I2C_Read");
    if (EnumerateChipsStable(selectAll ? NULL : selected, g_doReset) <= 0)
    {
        ft4222_lock_release(ft_lock_fd);
        return 0xFF;
    }

    if (doList)
    {
        ListPanels();
        ft4222_lock_release(ft_lock_fd);
        return 0;
    }

    ListPanels();

    /* ---------- 依序對選取的 panel 執行回讀 ---------- */
    int chosen = 0;
    for (i = 0; i < PANEL_COUNT; i++)
        if (selected[i]) chosen++;

    if (chosen == 0)
    {
        printf("[錯誤] 沒有選到任何 panel\n");
        ft4222_lock_release(ft_lock_fd);
        return 0xFF;
    }

    printf("\n=== 啟動 I2C 讀取 (%d 片 Panel) ===\n", chosen);

    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (!selected[i])
            continue;

        int rc = ProcessReadPanel(i, usePage, page, addr, count);
        if (rc != 0)
            result |= (1 << i);
    }

    printf("\n==============================================\n");
    if (result == 0)
    {
        printf("選取的 panel 讀取全部完成。\n");
    }
    else
    {
        printf("部分 panel 讀取失敗，bitmask = 0x%02X:", result);
        for (i = 0; i < PANEL_COUNT; i++)
            if (result & (1 << i))
                printf(" %s", g_panelMap[i].name);
        printf("\n");
    }

    ft4222_lock_release(ft_lock_fd);

    struct timespec tMainEnd = TimeNow();
    printf("操作完成，總執行時間: %.3f ms。\n", TimeDiffMs(tStartMain, tMainEnd));

    return result;
}