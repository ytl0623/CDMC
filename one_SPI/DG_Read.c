/*
 * DG_Read.c  —  FT4222 SPI Master DG.bin 讀取與驗證工具 (支援 sysfs 自動偵測單雙片與雙面板平行讀取)
 *
 * 編譯指令:
 gcc -O2 -Wall -o DG_Read DG_Read.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
 *
 * 使用範例:
 *   sudo ./DG_Read                         自動偵測單雙片：
 *                                            若雙片: 輸出 DG_LEFT.bin 與 DG_RIGHT.bin (同步更新相容 DG.bin)
 *                                            若單片: 輸出 DG.bin
 *   sudo ./DG_Read --list                  列出對照表與目前 USB 埠位偵測結果後離開
 *   sudo ./DG_Read --all                   強制讀取雙片面板
 *   sudo ./DG_Read --panel 0               只讀取第 0 片 (LEFT, 單片存為 DG.bin)
 *   sudo ./DG_Read --panel 1               只讀取第 1 片 (RIGHT, 單片存為 DG.bin)
 *   sudo ./DG_Read --usb 1-2.1             依實體 USB 埠位指定
 *   sudo ./DG_Read --out dump.bin          自訂輸出檔名或前綴
 *   sudo ./DG_Read --no-checksum           略過 Checksum 驗證
 *   sudo ./DG_Read --strict                嚴格模式 (Checksum 不符即回傳錯誤)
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
#include <stdarg.h>

#include "ftd2xx.h"
#include "libft4222.h"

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
   執行緒安全記錄輔助函式
====================================================================== */
static pthread_mutex_t g_logMutex = PTHREAD_MUTEX_INITIALIZER;

static void LogMsg(const char *name, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&g_logMutex);
    if (name && name[0])
        printf("[%s] ", name);
    vprintf(fmt, ap);
    fflush(stdout);
    pthread_mutex_unlock(&g_logMutex);
    va_end(ap);
}

/* ======================================================================
   Panel 對照表
   usb  : dmesg -w / lsusb -t 顯示的實體埠位, 例如 1-2.1
   name : 顯示名稱
   表格順序即 panel 編號: 第 0 列 = --panel 0 (LEFT), 第 1 列 = --panel 1 (RIGHT)
   ※ 請與 SPI_Read.c / DG_Write.c / I2C_Write.c 保持一致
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

/* ---------------- DG Flash 與 SPI 參數 ---------------- */
#define CMD_READ_DATA      0x03        // Single SPI 讀取指令 (0x03)
#define CMD_QUAD_READ_6B   0x6B        // 1-1-4 mode: 指令(1)+地址(3)+Dummy(1)
#define DG_FLASH_ADDR      4622080     // 起始位址 0x468800 (Page 18055 * 256)
#define DG_DATA_SIZE       4608        // 4608 Bytes (18 Pages, 3 通道 x 1024 點 x 12-bit)
#define CHUNK_SIZE         256         // 每次讀取 1 頁 (256 Bytes)

#define MAX_CHIPS          8
#define ENUM_SETTLE_MS     1000
#define ENUM_STEP_MS       100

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
        LogMsg(NULL, "[警告] 無法開啟 %s, 埠位判定將失效\n", SYSFS_USB_DIR);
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
   FT4222 晶片列舉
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
        LogMsg(NULL, "[錯誤] FT_CreateDeviceInfoList 失敗, status=%d\n", (int)st);
        return -1;
    }
    if (n == 0)
    {
        LogMsg(NULL, "[錯誤] 找不到任何 FTDI 裝置 (請確認 USB 連接, 並以 sudo 執行)\n");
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

static bool AllMappedReady(const bool *selected)
{
    int i;
    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (selected && !selected[i])
            continue;
        int c = FindChipByUsb(g_panelMap[i].usb);
        if (c < 0 || !g_chip[c].hasA)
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
                LogMsg(NULL, "[提示] 等待 %d ms 後 USB 列舉完成 (%d 顆)\n", waited, n);
            return n;
        }

        if (waited >= ENUM_SETTLE_MS)
            break;

        if (!warned)
        {
            LogMsg(NULL, "[提示] USB 列舉尚未完成, 等待中...\n");
            warned = true;
        }

        usleep(ENUM_STEP_MS * 1000);
        waited += ENUM_STEP_MS;
    }

    if (n <= 0)
        LogMsg(NULL, "[錯誤] 等待 %d ms 後仍找不到 FT4222\n", ENUM_SETTLE_MS);
    else if (selected != NULL)
        LogMsg(NULL, "[警告] 等待 %d ms 後仍有對照表中的埠位不完整, 繼續嘗試\n",
               ENUM_SETTLE_MS);
    return n;
}

static void ListPanels(void)
{
    int i;

    LogMsg(NULL, "\n=== Panel 對照 (依內建埠位表) ===\n");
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
                   (g_chip[c].hasA) ? "OK" : "interface A 缺失");
    }

    LogMsg(NULL, "\n--- 目前掃到的 FT4222 ---\n");
    if (g_chipCount == 0)
        LogMsg(NULL, "  (無)\n");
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
               mapped ? "" : "← 不在對照表內");
    }
    printf("\n");
}

/* ======================================================================
   檔案複製輔助函式 (用以支援相容性輸出)
====================================================================== */
static void CopyFile(const char *src, const char *dst)
{
    if (!src || !dst || strcmp(src, dst) == 0)
        return;

    FILE *in = fopen(src, "rb");
    if (!in) return;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return; }

    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
    {
        if (fwrite(buf, 1, n, out) != n)
            break;
    }

    fclose(in);
    fclose(out);
}

/* ======================================================================
   單片 DG.bin 讀取流程 (QSPI 快速讀取 4608 bytes + Checksum 比對)
   回傳 0 = 成功, 1 = 失敗
====================================================================== */
static int ProcessReadDGPanel(int panelIdx, const char *outFilename,
                              const char *compatFilename,
                              bool doChecksum, bool strictChecksum)
{
    struct timespec tPanelStart = TimeNow();
    const PanelMap *m = &g_panelMap[panelIdx];
    FT_HANDLE       ftHandle = NULL;
    FT_STATUS       ftStatus;
    FT4222_STATUS   ft4222Status;
    const Chip     *c = NULL;
    int             chipIdx;
    uint32_t        szTransferred = 0;
    uint32_t        checksum32 = 0;
    uint32_t        checksum32_RD = 0;

    LogMsg(m->name, "開始讀取 DG 資料: usb=%s (輸出: %s)\n", m->usb, outFilename);

    /* 檢查對應 FT4222 晶片 */
    chipIdx = FindChipByUsb(m->usb);
    if (chipIdx < 0)
    {
        // 容錯：若單顆且未匹配埠位，嘗試對應第 0 顆
        if (g_chipCount == 1 && panelIdx == 0)
            chipIdx = 0;
        else
        {
            LogMsg(m->name, "[錯誤] usb=%s 上找不到 FT4222\n", m->usb);
            return 1;
        }
    }

    c = &g_chip[chipIdx];
    if (!c->hasA)
    {
        LogMsg(m->name, "[錯誤] FT4222 Interface A (SPI Master) 缺失\n");
        return 1;
    }

    /* 開啟輸出檔案 */
    FILE *fp = fopen(outFilename, "wb");
    if (!fp)
    {
        LogMsg(m->name, "[錯誤] 無法建立輸出檔案: %s\n", outFilename);
        return 1;
    }

    /* 配置讀取緩衝區 */
    uint8_t *read_buf = (uint8_t *)malloc(CHUNK_SIZE);
    if (!read_buf)
    {
        LogMsg(m->name, "[錯誤] 記憶體配置失敗 (%d bytes)\n", CHUNK_SIZE);
        fclose(fp);
        return 1;
    }

    /* 開啟 FT4222 裝置 */
    ftStatus = FT_OpenEx((PVOID)(uintptr_t)c->locA, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        LogMsg(m->name, "[錯誤] 無法開啟 SPI 裝置 loc=0x%08X (code=%d)\n",
               (unsigned)c->locA, (int)ftStatus);
        free(read_buf);
        fclose(fp);
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);

    /* 初始化 Single SPI (SPI_IO_SINGLE, CLK_DIV_8) 讀取 */
    ft4222Status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_8,
                                         CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (ft4222Status != FT4222_OK)
    {
        LogMsg(m->name, "[錯誤] SPI Master 初始化失敗 (code=%d)\n", ft4222Status);
        free(read_buf);
        fclose(fp);
        FT_Close(ftHandle);
        return 1;
    }

    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);

    /* 1. 核心讀取迴圈 (以 Single SPI CMD 0x03 讀取 4608 bytes DG 資料) */
    int read_ok = 1;
    bool is_all_ff = true;
    bool is_all_zero = true;
    uint8_t read_cmd[4];

    for (uint32_t addr = 0; addr < DG_DATA_SIZE; addr += CHUNK_SIZE)
    {
        uint16 readLen = (uint16)CHUNK_SIZE;
        uint32_t flash_addr = DG_FLASH_ADDR + addr;

        read_cmd[0] = CMD_READ_DATA;
        read_cmd[1] = (uint8_t)((flash_addr >> 16) & 0xFF);
        read_cmd[2] = (uint8_t)((flash_addr >> 8) & 0xFF);
        read_cmd[3] = (uint8_t)(flash_addr & 0xFF);

        uint16 szCmd = 0;
        uint16 szRead = 0;

        ft4222Status = FT4222_SPIMaster_SingleWrite(ftHandle, read_cmd, 4, &szCmd, FALSE);
        if (ft4222Status != FT4222_OK || szCmd != 4)
        {
            LogMsg(m->name, "[錯誤] 位址 0x%06X 寫入讀取指令失敗，Code: %d\n", flash_addr, ft4222Status);
            read_ok = 0;
            break;
        }

        ft4222Status = FT4222_SPIMaster_SingleRead(ftHandle, read_buf, readLen, &szRead, TRUE);
        if (ft4222Status != FT4222_OK || szRead != readLen)
        {
            LogMsg(m->name, "[錯誤] 位址 0x%06X 讀取失敗，Code: %d\n", flash_addr, ft4222Status);
            read_ok = 0;
            break;
        }
        szTransferred = szRead;

        /* 累加資料區 Checksum 並寫入檔案，同時檢驗全 FF 與全 0 */
        for (uint32_t i = 0; i < szTransferred; i++) {
            if (read_buf[i] != 0xFF) is_all_ff = false;
            if (read_buf[i] != 0x00) is_all_zero = false;
            checksum32 += read_buf[i];
        }

        fwrite(read_buf, 1, szTransferred, fp);
    }

    /* 2. 回讀 Checksum 頁面 (位在 4608 bytes 之後的第一頁起始 4 bytes) */
    if (read_ok && doChecksum)
    {
        uint32_t chk_addr = DG_FLASH_ADDR + DG_DATA_SIZE;
        uint8_t read_chk_cmd[4] = {
            CMD_READ_DATA,
            (uint8_t)((chk_addr >> 16) & 0xFF),
            (uint8_t)((chk_addr >> 8) & 0xFF),
            (uint8_t)(chk_addr & 0xFF)
        };
        uint8_t chk_rx[4] = {0};
        uint16 szCmd = 0;
        uint16 szRead = 0;

        ft4222Status = FT4222_SPIMaster_SingleWrite(ftHandle, read_chk_cmd, 4, &szCmd, FALSE);
        if (ft4222Status == FT4222_OK && szCmd == 4)
        {
            ft4222Status = FT4222_SPIMaster_SingleRead(ftHandle, chk_rx, 4, &szRead, TRUE);
            if (ft4222Status == FT4222_OK && szRead == 4)
            {
                checksum32_RD = ((uint32_t)chk_rx[0] << 24) |
                                ((uint32_t)chk_rx[1] << 16) |
                                ((uint32_t)chk_rx[2] << 8)  |
                                ((uint32_t)chk_rx[3]);
            }
            else
            {
                LogMsg(m->name, "[警告] Checksum 頁面讀取失敗 (Code: %d)\n", ft4222Status);
            }
        }
        else
        {
            LogMsg(m->name, "[警告] Checksum 頁面寫入指令失敗 (Code: %d)\n", ft4222Status);
        }
    }

    /* 釋放 SPI 模式與連線 */
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_HIGH);
    free(read_buf);
    fclose(fp);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);

    /* 若指定了相容檔名 (例如 DG.bin)，則複製一份 */
    if (read_ok && compatFilename && compatFilename[0] != '\0')
    {
        CopyFile(outFilename, compatFilename);
        LogMsg(m->name, "已同步更新相容檔案: %s\n", compatFilename);
    }

    struct timespec tPanelEnd = TimeNow();
    double totalSec = TimeDiffSec(tPanelStart, tPanelEnd);

    bool ck_match = true;
    if (doChecksum)
    {
        ck_match = (checksum32 == checksum32_RD);
    }

    bool pass = read_ok;
    if (is_all_ff) {
        LogMsg(m->name, "[錯誤] 回讀之 DG 資料全為 0xFF (空白未燒錄或匯流排未連線)！\n");
        pass = false;
    }
    if (is_all_zero) {
        LogMsg(m->name, "[錯誤] 回讀之 DG 資料全為 0x00！\n");
        pass = false;
    }
    if (strictChecksum && !ck_match)
        pass = false;

    if (!pass) {
        unlink(outFilename);
        if (compatFilename && compatFilename[0] != '\0')
            unlink(compatFilename);
    }

    LogMsg(m->name, "---------------- 總結 ----------------\n");
    LogMsg(m->name, "輸出檔案     : %s\n", outFilename);
    LogMsg(m->name, "檔案大小     : %u Bytes\n", DG_DATA_SIZE);
    LogMsg(m->name, "讀取耗時     : %.3f 秒\n", totalSec);
    LogMsg(m->name, "平均速度     : %.2f KB/s\n", (DG_DATA_SIZE / 1024.0) / (totalSec > 0 ? totalSec : 1));
    LogMsg(m->name, "計算 Checksum: 0x%08X\n", checksum32);
    if (doChecksum)
    {
        LogMsg(m->name, "回讀 Checksum: 0x%08X (驗證: %s)\n",
               checksum32_RD, (ck_match ? "OK" : "MISMATCH"));
    }

    if (pass)
    {
        if (doChecksum && !ck_match)
            LogMsg(m->name, "讀取狀態     : [ PASS ] (提示: Checksum 不相符，但讀取傳輸成功)\n");
        else
            LogMsg(m->name, "讀取狀態     : [ PASS ]\n");
        LogMsg(m->name, "--------------------------------------\n");
        return 0;
    }
    else
    {
        const char *fail_reason = (!read_ok) ? "(SPI傳輸失敗)" : (is_all_ff ? "(全為 0xFF 空白)" : (is_all_zero ? "(全為 0x00 無效)" : "(嚴格 Checksum 不相符)"));
        LogMsg(m->name, "讀取狀態     : [ FAIL ] %s (已清除無效輸出檔)\n", fail_reason);
        LogMsg(m->name, "--------------------------------------\n");
        return 1;
    }
}

/* ======================================================================
   pthread 雙執行緒平行處理
====================================================================== */
typedef struct {
    int         panelIdx;
    char        outFilename[512];
    char        compatFilename[512];
    bool        doChecksum;
    bool        strictChecksum;
    int         result;
} DGReadThreadArg;

static void *DGReadPanelThread(void *arg)
{
    DGReadThreadArg *p = (DGReadThreadArg *)arg;
    p->result = ProcessReadDGPanel(p->panelIdx, p->outFilename,
                                   p->compatFilename,
                                   p->doChecksum, p->strictChecksum);
    return NULL;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "用法: sudo %s [選項] [輸出檔.bin]\n"
        "\n"
        "  (無參數)          自動由 sysfs 識別 USB 埠位，單片/雙片自動切換\n"
        "                    雙片自動儲存為 DG_LEFT.bin 與 DG_RIGHT.bin (同步更新相容 DG.bin)\n"
        "                    單片自動儲存為 DG.bin\n"
        "  --list            列出對照表與目前 USB 偵測結果後離開\n"
        "  --all             強制讀取全部 panel (雙片平行讀取)\n"
        "  --panel <N>       只讀取第 N 片 (0~%d, 0=LEFT, 1=RIGHT)\n"
        "  --usb <X-Y.Z>     依實體 USB 埠位指定 (可重複)\n"
        "  --out <檔名>      指定輸出檔名或前綴 (預設: DG)\n"
        "  --no-checksum     略過 Checksum 驗證\n"
        "  --strict          嚴格模式：若 Checksum 不符則回傳失敗 (預設僅提示，讀取成功即 PASS)\n"
        "  [輸出檔.bin]      位置參數指定輸出檔\n"
        "\n"
        "內建 panel 對照表：\n",
        prog, PANEL_COUNT - 1);

    for (i = 0; i < PANEL_COUNT; i++)
        printf("  panel%d  usb=%-9s name=%s\n",
               i, g_panelMap[i].usb, g_panelMap[i].name);

    printf("\n離開碼為 bitmask: bit0=第0片失敗, bit1=第1片失敗 ... 0 表示全部成功\n");
}

int main(int argc, char *argv[])
{
    struct timespec tStartMain = TimeNow();
    bool        doList            = false;
    bool        selectAllGiven    = false;
    bool        selectPanelGiven  = false;
    bool        selectUsbGiven    = false;
    bool        doChecksum        = true;
    bool        strictChecksum    = false;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount      = 0;
    const char *customOut         = NULL;
    int         result            = 0;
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
        else if (strcmp(a, "--list") == 0)        doList = true;
        else if (strcmp(a, "--all") == 0)         selectAllGiven = true;
        else if (strcmp(a, "--no-checksum") == 0) doChecksum = false;
        else if (strcmp(a, "--strict") == 0)      strictChecksum = true;
        else if (strcmp(a, "--panel") == 0 && i + 1 < argc)
        {
            int idx = atoi(argv[++i]);
            if (idx < 0 || idx >= PANEL_COUNT)
            {
                LogMsg(NULL, "[錯誤] --panel %d 超出範圍 (0~%d)\n",
                       idx, PANEL_COUNT - 1);
                return 0xFF;
            }
            selected[idx] = true;
            selectPanelGiven = true;
        }
        else if (strcmp(a, "--usb") == 0 && i + 1 < argc)
        {
            if (wantUsbCount < PANEL_COUNT)
                wantUsb[wantUsbCount++] = argv[++i];
            else
                i++;
            selectUsbGiven = true;
        }
        else if (strcmp(a, "--out") == 0 && i + 1 < argc)
        {
            customOut = argv[++i];
        }
        else if (a[0] != '-')
        {
            customOut = a;
        }
        else
        {
            LogMsg(NULL, "[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    /* ---------- --usb 換算成 index ---------- */
    for (i = 0; i < wantUsbCount; i++)
    {
        int j, hit = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (strcmp(g_panelMap[j].usb, wantUsb[i]) == 0)
            { selected[j] = true; hit = 1; break; }
        if (!hit)
            LogMsg(NULL, "[警告] usb=%s 不在內建對照表內\n", wantUsb[i]);
    }

    if (selectAllGiven)
    {
        for (i = 0; i < PANEL_COUNT; i++)
            selected[i] = true;
    }

    /* ---------- 列舉裝置 (初始掃描) ---------- */
    bool hasExplicitSelection = (selectAllGiven || selectPanelGiven || selectUsbGiven);
    if (EnumerateChipsStable(hasExplicitSelection ? selected : NULL) <= 0)
        return 0xFF;

    if (doList)
    {
        ListPanels();
        return 0;
    }

    /* ---------- 利用 sysfs 自動識別實體 USB 埠位 判斷單雙片 ---------- */
    if (!hasExplicitSelection)
    {
        bool hasP0 = false;
        bool hasP1 = false;
        int c0 = FindChipByUsb(g_panelMap[0].usb);
        if (c0 >= 0 && g_chip[c0].hasA) hasP0 = true;
        int c1 = FindChipByUsb(g_panelMap[1].usb);
        if (c1 >= 0 && g_chip[c1].hasA) hasP1 = true;

        if (hasP0 && hasP1)
        {
            LogMsg(NULL, "[自動偵測] 偵測到雙片面板 (1-2.1 LEFT 與 1-2.3 RIGHT 同時在線) -> 啟動雙片平行讀取模式\n");
            selected[0] = true;
            selected[1] = true;
        }
        else if (hasP0)
        {
            LogMsg(NULL, "[自動偵測] 偵測到單片面板 (僅 1-2.1 LEFT 在線) -> 啟動單片讀取模式 (panel 0)\n");
            selected[0] = true;
        }
        else if (hasP1)
        {
            LogMsg(NULL, "[自動偵測] 偵測到單片面板 (僅 1-2.3 RIGHT 在線) -> 啟動單片讀取模式 (panel 1)\n");
            selected[1] = true;
        }
        else
        {
            if (g_chipCount > 0)
            {
                LogMsg(NULL, "[提示] 未在預設埠位 (1-2.1 / 1-2.3) 偵測到面板，但偵測到 %d 顆 FT4222，預設嘗試讀取第 0 顆\n", g_chipCount);
                selected[0] = true;
            }
            else
            {
                LogMsg(NULL, "[錯誤] 未偵測到任何可用之 FT4222 裝置！\n");
                return 0xFF;
            }
        }
    }

    ListPanels();

    /* ---------- 計算選取數量與分配檔名 ---------- */
    int chosen = 0;
    for (i = 0; i < PANEL_COUNT; i++)
        if (selected[i]) chosen++;

    if (chosen == 0)
    {
        LogMsg(NULL, "[錯誤] 沒有選到任何 panel\n");
        return 0xFF;
    }

    char outNames[PANEL_COUNT][512];
    char compatNames[PANEL_COUNT][512];
    for (i = 0; i < PANEL_COUNT; i++)
    {
        outNames[i][0] = '\0';
        compatNames[i][0] = '\0';
    }

    const char *basePrefix = customOut ? customOut : "DG";
    char baseStem[256];
    char baseExt[64] = ".bin";
    const char *dot = strrchr(basePrefix, '.');
    if (dot && dot != basePrefix)
    {
        size_t stemLen = (size_t)(dot - basePrefix);
        if (stemLen >= sizeof(baseStem)) stemLen = sizeof(baseStem) - 1;
        strncpy(baseStem, basePrefix, stemLen);
        baseStem[stemLen] = '\0';
        snprintf(baseExt, sizeof(baseExt), "%s", dot);
    }
    else
    {
        snprintf(baseStem, sizeof(baseStem), "%s", basePrefix);
    }

    if (chosen == 1)
    {
        // 單片模式：命名為 DG.bin (若有 --out 則使用自訂檔名)
        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (selected[i])
            {
                if (customOut)
                {
                    snprintf(outNames[i], sizeof(outNames[i]), "%s", customOut);
                }
                else
                {
                    snprintf(outNames[i], sizeof(outNames[i]), "DG.bin");
                }
                compatNames[i][0] = '\0';
            }
        }
    }
    else
    {
        // 雙片模式：分別儲存為 DG_LEFT.bin 與 DG_RIGHT.bin
        for (i = 0; i < PANEL_COUNT; i++)
        {
            snprintf(outNames[i], sizeof(outNames[i]), "%s_%s%s",
                     baseStem, g_panelMap[i].name, baseExt);
        }
        // panel 0 (LEFT) 同時維持 DG.bin 的向下相容性
        if (!customOut || strcmp(customOut, "DG.bin") == 0)
        {
            snprintf(compatNames[0], sizeof(compatNames[0]), "DG.bin");
        }
    }

    /* ---------- pthread 多執行緒平行執行 ---------- */
    {
        pthread_t threads[PANEL_COUNT];
        DGReadThreadArg threadArgs[PANEL_COUNT];
        bool threadStarted[PANEL_COUNT];
        memset(threadStarted, 0, sizeof(threadStarted));

        struct timespec tReadStart = TimeNow();
        LogMsg(NULL, "\n=== 啟動 DG 回讀 (%d 片 Flash 同時執行) ===\n", chosen);

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (!selected[i])
                continue;

            threadArgs[i].panelIdx = i;
            snprintf(threadArgs[i].outFilename, sizeof(threadArgs[i].outFilename),
                     "%s", outNames[i]);
            snprintf(threadArgs[i].compatFilename, sizeof(threadArgs[i].compatFilename),
                     "%s", compatNames[i]);
            threadArgs[i].doChecksum     = doChecksum;
            threadArgs[i].strictChecksum = strictChecksum;
            threadArgs[i].result         = 0;

            if (pthread_create(&threads[i], NULL, DGReadPanelThread, &threadArgs[i]) != 0)
            {
                LogMsg(g_panelMap[i].name, "[警告] 無法建立 pthread 執行緒, 改為直接執行\n");
                threadArgs[i].result = ProcessReadDGPanel(i, threadArgs[i].outFilename,
                                                         threadArgs[i].compatFilename,
                                                         doChecksum, strictChecksum);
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

        struct timespec tReadEnd = TimeNow();
        LogMsg(NULL, "\n=== 平行讀取完成, 總耗時: %.6f 秒 (%.3f ms) ===\n",
               TimeDiffSec(tReadStart, tReadEnd), TimeDiffMs(tReadStart, tReadEnd));
    }

    LogMsg(NULL, "\n==============================================\n");
    if (result == 0)
    {
        LogMsg(NULL, "全部選取之 panel DG 回讀與 Checksum 驗證成功。\n");
    }
    else
    {
        LogMsg(NULL, "有 panel 讀取或驗證失敗, bitmask = 0x%02X:", result);
        for (i = 0; i < PANEL_COUNT; i++)
            if (result & (1 << i))
                printf(" %s", g_panelMap[i].name);
        printf("\n");
    }

    struct timespec tMainEnd = TimeNow();
    LogMsg(NULL, "操作完成, 設備已關閉, 程式總執行時間: %.6f 秒 (%.3f ms)。\n",
           TimeDiffSec(tStartMain, tMainEnd), TimeDiffMs(tStartMain, tMainEnd));

    return result;
}
