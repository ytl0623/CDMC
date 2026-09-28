/*
 * I2C_Write.c  —  FT4222 I2C Master 面板初始化 / 暫存器寫入工具
 *                 (支援雙面板指定與實體 USB 埠位拓撲)
 *
gcc -O2 -Wall -o I2C_Write I2C_Write.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

 * ── 模式 1：燒錄初始化表 (原有功能) ───────────────────────────────
 *   sudo ./I2C_Write --list                 列出對照表與偵測結果
 *   sudo ./I2C_Write --all                  兩片都燒 (PBI 模式)
 *   sudo ./I2C_Write --all fd               兩片都燒 (User_Code 模式)
 *   sudo ./I2C_Write --panel 0              只燒 panel0
 *   sudo ./I2C_Write --usb 1-2.3            依實體埠位指定
 *   sudo ./I2C_Write                        無參數 = --all
 *
 * ── 模式 2：指定 page / register 直接寫入 (新增) ──────────────────
 *   sudo ./I2C_Write --panel 0 0x40 0x22 0x04
 *                                           panel0 之 page 0x40，0x22 寫入 0x04
 *   sudo ./I2C_Write --panel 1 0x40 0x22 0x04 0x0C
 *                                           自 0x22 起連續寫 2 bytes (0x22,0x23)
 *   sudo ./I2C_Write 0x97 0x00 0x01         所有 panel 之 page 0x97 addr 0x00 = 0x01
 *   sudo ./I2C_Write --panel 0 --verify 0x53 0x20 0x55
 *                                           寫完立即回讀驗證
 *
 *   位置參數格式: [page] [addr] [value] [value2] ...
 *   有帶位置參數時 = 暫存器寫入模式，不會燒錄初始化表。
 *   此模式預設「不」執行 PanelReset (避免洗掉現有設定)，需要時加 --reset。
 *
 * 其他選項:
 *   --no-reset        略過 PanelReset (表格模式預設會 Reset)
 *   --reset           強制執行 PanelReset (暫存器模式預設不 Reset)
 *   --verify          暫存器寫入後回讀驗證
 *   --compat          回讀改用 Write+Read 取代 Repeated START
 *   --kbps <N>        I2C 時脈 (kbps)，預設 400
 *   --slave <addr>    I2C Slave Address (7-bit)，預設 0x40
 *   --delay <ms>      每筆指令間隔 (預設 0)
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

typedef enum { PBI = 0, FD = 1 } Mode;

typedef struct {
    const char *usb;
    const char *name;
} PanelMap;

static const PanelMap g_panelMap[] = {
    { "1-2.1", "LEFT"  },   /* J6 上層 USB - panel 0 */
    { "1-2.3", "RIGHT" },   /* J7 上層 USB - panel 1 */
};
#define PANEL_COUNT ((int)(sizeof(g_panelMap) / sizeof(g_panelMap[0])))

/* ---------------- 參數設定 ---------------- */
#define PANEL_ADDR_7BIT     0x40                       /* 0x80 >> 1 */
#define ROW_STRIDE          (CMDDATA_LENGTH_MAX + 1)   /* 每列 6 bytes */
#define WRITE_RETRY         5
#define ABORT_AFTER_FAILS   8
#define DEFAULT_I2C_KBPS    400
#define TABLE_ROWS(t)       (sizeof(t) / sizeof((t)[0]))

#define MAX_CHIPS           8
#define MAX_WRITE_BYTES     64     /* 單次暫存器寫入最多 byte 數 */
#define PAGE_SEL_REG        0xFE   /* page 切換暫存器 */
#define REG_SETTLE_US       2000   /* 每筆暫存器寫入後的穩定時間 */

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

/* I2C Master flag (對應 libft4222.h 的 I2C_MasterFlag) */
#define I2C_F_NONE            0x80
#define I2C_F_START           0x02
#define I2C_F_REPEATED_START  0x03
#define I2C_F_STOP            0x04
#define I2C_F_START_AND_STOP  0x06

/* ---------------- 全域選項 ---------------- */
static int   g_cmdDelayUs      = 100;
static bool  g_doReset         = true;
static uint8 g_slaveAddr       = PANEL_ADDR_7BIT;
static int   g_i2cKbps         = DEFAULT_I2C_KBPS;
static bool  g_doVerify        = false;
static int   g_useRepeatedStart = 1;   /* 回讀驗證用 */

/* 暫存器寫入規格 (由位置參數 [page] [addr] [value...] 產生) */
typedef struct {
    bool  useReg;                     /* true = 直接寫暫存器 */
    uint8 page;
    uint8 addr;
    uint8 values[MAX_WRITE_BYTES];
    int   count;
} WriteSpec;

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

/* A = I2C,B = GPIO Reset。不做 Reset 時只需要 A */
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
            printf("base=0x%08X A=0x%08X B=0x%08X [A:%s B:%s]\n",
                   (unsigned)g_chip[c].locBase,
                   (unsigned)g_chip[c].locA, (unsigned)g_chip[c].locB,
                   g_chip[c].hasA ? "OK" : "MISS",
                   g_chip[c].hasB ? "OK" : "MISS");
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
   印出 I2C controller 狀態,方便除錯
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
   單一暫存器寫入 (含重試),用於切 page 與指定暫存器寫入
   回傳 0 = 成功, -1 = 失敗
====================================================================== */
static int WriteI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr,
                       uint8 addr, uint8 value, const char *panelName)
{
    uint8         buf[2] = { addr, value };
    uint16        xfer   = 0;
    FT4222_STATUS status;
    int           retry;

    status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &xfer);
    if (status == FT4222_OK && xfer == sizeof(buf)) {
        usleep(REG_SETTLE_US);
        return 0;
    }

    for (retry = 0; retry < WRITE_RETRY; retry++) {
        /* 失敗多半是 bus 卡住,重試前先重置控制器 */
        FT4222_I2CMaster_Reset(ftHandle);
        usleep(1000);

        xfer   = 0;
        status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &xfer);
        if (status == FT4222_OK && xfer == sizeof(buf)) {
            printf("[%s][提示] addr=0x%02X 重試第 %d 次後成功\n",
                   panelName ? panelName : "I2C", addr, retry + 1);
            usleep(REG_SETTLE_US);
            return 0;
        }
    }

    printf("[%s][錯誤] 寫入暫存器失敗: addr=0x%02X, value=0x%02X, status=%d, 已傳輸=%d/%d\n",
           panelName ? panelName : "I2C", addr, value,
           status, xfer, (int)sizeof(buf));
    DumpI2CStatus(ftHandle, panelName, "write");
    return -1;
}

/* ======================================================================
   回讀 (僅供 --verify 使用)
   流程:[START] slave+W, regAddr, [Repeated START] slave+R, data..., [STOP]
====================================================================== */
static int ReadI2CRegs(FT_HANDLE ftHandle, uint8 slaveAddr,
                       uint8 startAddr, uint8 *outBuf, uint16 length,
                       const char *panelName)
{
    uint16        xfer = 0;
    FT4222_STATUS status;
    uint8         addr = startAddr;

    if (outBuf == NULL || length == 0) return -1;
    memset(outBuf, 0, length);

    if (g_useRepeatedStart) {
        status = FT4222_I2CMaster_WriteEx(ftHandle, slaveAddr,
                                          I2C_F_START, &addr, 1, &xfer);
        if (status != FT4222_OK || xfer != 1) {
            printf("[%s][錯誤] 送出暫存器位址失敗: addr=0x%02X, status=%d, 已傳輸=%d/1\n",
                   panelName ? panelName : "I2C", startAddr, status, xfer);
            DumpI2CStatus(ftHandle, panelName, "set addr");
            return -1;
        }

        xfer   = 0;
        status = FT4222_I2CMaster_ReadEx(ftHandle, slaveAddr,
                                         I2C_F_REPEATED_START | I2C_F_STOP,
                                         outBuf, length, &xfer);
    } else {
        status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, &addr, 1, &xfer);
        if (status != FT4222_OK || xfer != 1) {
            printf("[%s][錯誤] 送出暫存器位址失敗(相容模式): addr=0x%02X, status=%d\n",
                   panelName ? panelName : "I2C", startAddr, status);
            DumpI2CStatus(ftHandle, panelName, "set addr");
            return -1;
        }
        usleep(1000);

        xfer   = 0;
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

static int ReadI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr,
                      uint8 *outValue, const char *panelName)
{
    return ReadI2CRegs(ftHandle, slaveAddr, addr, outValue, 1, panelName);
}

/* ======================================================================
   指定 page / register 寫入 (含可選回讀驗證)
   回傳失敗筆數
====================================================================== */
static int WriteRegSpec(FT_HANDLE ftHandle, uint8 slaveAddr,
                        const WriteSpec *s, const char *panelName)
{
    struct timespec tStart = TimeNow();
    int   i;
    int   fail  = 0;
    int   count = s->count;

    if (count <= 0) return -1;
    if ((int)s->addr + count > 0x100)
        count = 0x100 - (int)s->addr;      /* 不跨越 0xFF 邊界 */

    printf("\n===== [%s] 寫入 Page 0x%02X : 0x%02X ~ 0x%02X (共 %d bytes) =====\n",
           panelName, s->page, s->addr, (uint8)(s->addr + count - 1), count);

    /* 1. 切 page */
    if (WriteI2CReg(ftHandle, slaveAddr, PAGE_SEL_REG, s->page, panelName) != 0) {
        printf("[%s][錯誤] 切換 page 0x%02X 失敗,中止此片寫入\n", panelName, s->page);
        return count;
    }

    /* 2. 逐 byte 寫入 (面板 IC 多半不支援 auto-increment,逐一寫最保險) */
    for (i = 0; i < count; i++) {
        uint8 a = (uint8)(s->addr + i);

        if (WriteI2CReg(ftHandle, slaveAddr, a, s->values[i], panelName) == 0) {
            printf("  [OK  ] 0x%02X <= 0x%02X\n", a, s->values[i]);
        } else {
            printf("  [FAIL] 0x%02X <= 0x%02X\n", a, s->values[i]);
            fail++;
        }

        if (g_cmdDelayUs > 0)
            usleep(g_cmdDelayUs);
    }

    /* 3. 回讀驗證 (選用) */
    if (g_doVerify) {
        printf("  --- 回讀驗證 (%s) ---\n",
               g_useRepeatedStart ? "Repeated START" : "Write+Read 相容模式");

        /* 重新切 page,避免寫入過程中 page 被改動 */
        if (WriteI2CReg(ftHandle, slaveAddr, PAGE_SEL_REG, s->page, panelName) != 0) {
            printf("[%s][警告] 驗證前切換 page 0x%02X 失敗,略過驗證\n",
                   panelName, s->page);
        } else {
            for (i = 0; i < count; i++) {
                uint8 a = (uint8)(s->addr + i);
                uint8 v = 0;

                if (ReadI2CReg(ftHandle, slaveAddr, a, &v, panelName) != 0) {
                    printf("  [讀失敗] 0x%02X (預期 0x%02X)\n", a, s->values[i]);
                    fail++;
                } else if (v != s->values[i]) {
                    printf("  [不符  ] 0x%02X 預期 0x%02X, 實際 0x%02X\n",
                           a, s->values[i], v);
                    fail++;
                } else {
                    printf("  [相符  ] 0x%02X = 0x%02X\n", a, v);
                }
            }
        }
    }

    {
        struct timespec tEnd = TimeNow();
        printf("[%s] === 暫存器寫入結束, 失敗 %d 筆, 耗時: %.6f 秒 (%.3f ms) ===\n",
               panelName, fail, TimeDiffSec(tStart, tEnd), TimeDiffMs(tStart, tEnd));
    }

    return fail;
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

    I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, 0xFE, 0x42);
    I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, 0xA4, 0x22);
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
    usleep(500000);
    I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, 0xFE, 0x42);
    I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, 0xA4, 0x20);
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
   單片完整流程:reset → I2C init → (初始化表 | 指定暫存器)
   回傳 0 = 成功
====================================================================== */
static int ProcessPanel(int panelIdx, Mode mode, const WriteSpec *spec)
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
    bool            useReg = (spec != NULL && spec->useReg);

    printf("\n──────────────────────────────────────────────\n");
    if (useReg)
        printf(" [%d] %s  (usb=%s)  mode=REG  page=0x%02X addr=0x%02X count=%d\n",
               panelIdx, m->name, m->usb, spec->page, spec->addr, spec->count);
    else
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
    if (!c->hasA)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] FT4222 Interface A (I2C Master) 缺失,跳過 (耗時: %.6f 秒)\n",
               m->name, TimeDiffSec(tPanelStart, tPanelEnd));
        return 1;
    }
    if (g_doReset && !c->hasB)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] 需要 Reset 但 Interface B 缺失,跳過 (耗時: %.6f 秒)\n",
               m->name, TimeDiffSec(tPanelStart, tPanelEnd));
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
        if (ftStatus == 3) {
            printf("[%s][排查提示] 代碼 3 (FT_DEVICE_NOT_OPENED) 常見原因:\n", m->name);
            printf("    1. 背景服務 (如 dbv.service) 占用 -> sudo systemctl stop dbv.service\n");
            printf("    2. 殘留行程占用 -> sudo killall -9 dbv I2C_Write I2C_Read SPI_Read 2>/dev/null\n");
            printf("    3. ftdi_sio 模組搶占 -> sudo rmmod ftdi_sio usbserial 2>/dev/null\n");
        }
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);
    FT4222_SetClock(ftHandle, SYS_CLK_80);

    ft4222Status = FT4222_I2CMaster_Init(ftHandle, g_i2cKbps);
    if (ft4222Status != FT4222_OK)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] I2C 初始化失敗: %d (耗時: %.6f 秒)\n",
               m->name, ft4222Status, TimeDiffSec(tPanelStart, tPanelEnd));
        FT_Close(ftHandle);
        return 1;
    }

    FT4222_I2CMaster_Reset(ftHandle);
    usleep(10000);

    printf("[%s] Slave Address = 0x%02X, I2C 速率 = %d kbps\n",
           m->name, g_slaveAddr, g_i2cKbps);

    /* ---------- 3. 寫入 ---------- */
    if (useReg)
    {
        rc = WriteRegSpec(ftHandle, g_slaveAddr, spec, m->name);
    }
    else
    {
        rc = InitPanel(ftHandle, g_slaveAddr, mode, m->name);
    }

    if (rc < 0)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] 寫入流程失敗 (耗時: %.6f 秒)\n",
               m->name, TimeDiffSec(tPanelStart, tPanelEnd));
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }
    failCount += rc;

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
    int              panelIdx;
    Mode             mode;
    const WriteSpec *spec;
    int              result;
} PanelThreadArg;

static void *I2CPanelThread(void *arg)
{
    PanelThreadArg *p = (PanelThreadArg *)arg;
    p->result = ProcessPanel(p->panelIdx, p->mode, p->spec);
    return NULL;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "用法: sudo %s [選項] [pbi|fd] | [page] [addr] [value ...]\n"
        "\n"
        "選項:\n"
        "  --list            列出對照表與偵測結果後離開\n"
        "  --all             操作全部 panel (預設)\n"
        "  --panel <N>       只操作第 N 片 (0~%d, 可重複)\n"
        "  --usb <X-Y.Z>     依實體 USB 埠位指定 (可重複)\n"
        "  --no-reset        略過 PanelReset\n"
        "  --reset           強制執行 PanelReset\n"
        "  --verify          暫存器寫入後回讀驗證\n"
        "  --compat          回讀驗證改用 Write+Read 取代 Repeated START\n"
        "  --kbps <N>        I2C 時脈 (kbps, 預設 %d)\n"
        "  --slave <addr>    I2C Slave Address (7-bit, 預設 0x%02X)\n"
        "  --delay <ms>      每筆指令間隔 (預設 0.1)\n"
        "  pbi | fd          初始化表格模式,預設 pbi\n"
        "\n"
        "暫存器寫入 (位置參數,至少 3 個):\n"
        "  [page]            目標 Page   (例如 0x40)，透過 0x%02X 切換\n"
        "  [addr]            起始暫存器  (例如 0x22)\n"
        "  [value ...]       要寫入的值，可給多個 (自 addr 起連續寫入，最多 %d bytes)\n"
        "  ※ 有帶位置參數時即進入暫存器寫入模式，不會燒錄初始化表，\n"
        "     且預設不執行 PanelReset (保護現有設定)，需要時請加 --reset。\n"
        "\n"
        "內建 panel 對照表 (要改請修改原始碼 g_panelMap[] 後重新編譯):\n",
        prog, PANEL_COUNT - 1, DEFAULT_I2C_KBPS, PANEL_ADDR_7BIT,
        PAGE_SEL_REG, MAX_WRITE_BYTES);

    for (i = 0; i < PANEL_COUNT; i++)
        printf("  panel%d  usb=%-9s name=%s\n",
               i, g_panelMap[i].usb, g_panelMap[i].name);

    printf("\n範例:\n"
           "  sudo %s --all                         // 兩片都燒 PBI 初始化表\n"
           "  sudo %s --panel 0 fd                  // panel0 燒 User_Code\n"
           "  sudo %s --panel 0 0x40 0x22 0x04      // panel0 page0x40 addr0x22 = 0x04\n"
           "  sudo %s --panel 1 0x40 0x22 0x04 0x0C // 自 0x22 起連續寫 2 bytes\n"
           "  sudo %s --verify 0x97 0x00 0x01       // 所有 panel 寫入後回讀驗證\n",
           prog, prog, prog, prog, prog);

    printf("\n離開碼為 bitmask:bit0=第0片失敗, bit1=第1片失敗 ... "
           "0 表示全部成功\n");
}

int main(int argc, char *argv[])
{
    struct timespec tStartMain = TimeNow();
    Mode        mode      = FD;
    bool        doList    = false;
    bool        selectAll = true;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount = 0;
    int         result = 0;
    int         i;
    int         resetOpt = -1;          /* -1=依模式自動, 0=關, 1=開 */

    WriteSpec   spec;
    const char *posArgs[MAX_WRITE_BYTES + 2];
    int         posArgCount = 0;

    memset(selected, 0, sizeof(selected));
    memset(&spec, 0, sizeof(spec));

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
        else if (strcmp(a, "--no-reset") == 0)  resetOpt = 0;
        else if (strcmp(a, "--reset") == 0)     resetOpt = 1;
        else if (strcmp(a, "--verify") == 0)    g_doVerify = true;
        else if (strcmp(a, "--compat") == 0)    g_useRepeatedStart = 0;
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
        else if (strcmp(a, "--kbps") == 0 && i + 1 < argc)
        {
            g_i2cKbps = atoi(argv[++i]);
            if (g_i2cKbps <= 0) g_i2cKbps = DEFAULT_I2C_KBPS;
        }
        else if (strcmp(a, "--slave") == 0 && i + 1 < argc)
        {
            g_slaveAddr = (uint8)strtoul(argv[++i], NULL, 0);
        }
        else if (strcasecmp(a, "fd") == 0)      mode = FD;
        else if (strcasecmp(a, "pbi") == 0)     mode = PBI;
        else if (a[0] == '-')
        {
            printf("[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
        else
        {
            if (posArgCount < (int)(sizeof(posArgs) / sizeof(posArgs[0])))
                posArgs[posArgCount++] = a;
            else
            {
                printf("[錯誤] 位置參數過多 (最多 %d 個 value)\n", MAX_WRITE_BYTES);
                return 0xFF;
            }
        }
    }

    /* ---------- 解析位置參數 [page] [addr] [value ...] ---------- */
    if (posArgCount >= 3)
    {
        spec.page  = (uint8)strtoul(posArgs[0], NULL, 0);
        spec.addr  = (uint8)strtoul(posArgs[1], NULL, 0);
        spec.count = posArgCount - 2;
        if (spec.count > MAX_WRITE_BYTES) spec.count = MAX_WRITE_BYTES;

        for (i = 0; i < spec.count; i++)
            spec.values[i] = (uint8)strtoul(posArgs[i + 2], NULL, 0);

        if ((int)spec.addr + spec.count > 0x100)
        {
            printf("[警告] addr 0x%02X + %d bytes 超過 0xFF,自動縮減為 %d bytes\n",
                   spec.addr, spec.count, 0x100 - (int)spec.addr);
            spec.count = 0x100 - (int)spec.addr;
        }

        spec.useReg = true;
    }
    else if (posArgCount > 0)
    {
        printf("[錯誤] 暫存器寫入至少需要 [page] [addr] [value],"
               "例如: %s 0x40 0x22 0x04\n\n", argv[0]);
        Usage(argv[0]);
        return 0xFF;
    }

    if (!spec.useReg && g_doVerify)
        printf("[提示] --verify 只在暫存器寫入模式有效,本次忽略\n");

    /* ---------- 決定是否 Reset ---------- */
    /* 表格模式預設 Reset;暫存器模式預設不 Reset,避免洗掉現有設定 */
    g_doReset = (resetOpt >= 0) ? (resetOpt == 1) : (!spec.useReg);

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
    if (EnumerateChipsStable(selectAll ? NULL : selected, g_doReset) <= 0)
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
        if (spec.useReg)
            printf("\n=== 啟動平行暫存器寫入 (%d 片 panel 同時執行, page=0x%02X addr=0x%02X count=%d) ===\n",
                   chosen, spec.page, spec.addr, spec.count);
        else
            printf("\n=== 啟動平行燒錄 (%d 片 panel 同時執行) ===\n", chosen);

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (!selected[i])
                continue;

            threadArgs[i].panelIdx = i;
            threadArgs[i].mode     = mode;
            threadArgs[i].spec     = spec.useReg ? &spec : NULL;
            threadArgs[i].result   = 0;

            if (pthread_create(&threads[i], NULL, I2CPanelThread, &threadArgs[i]) != 0)
            {
                printf("[%s][警告] 無法建立 pthread 執行緒,改為直接執行\n", g_panelMap[i].name);
                threadArgs[i].result = ProcessPanel(i, mode, threadArgs[i].spec);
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
        printf("\n=== 平行寫入完成, 總耗時: %.6f 秒 (%.3f ms) ===\n",
               TimeDiffSec(tBurnStart, tBurnEnd), TimeDiffMs(tBurnStart, tBurnEnd));
    }

    printf("\n==============================================\n");
    if (result == 0)
        printf("全部 panel %s成功。\n", spec.useReg ? "暫存器寫入" : "初始化");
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