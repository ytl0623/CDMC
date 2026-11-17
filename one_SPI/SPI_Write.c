/*
 * SPI_Write.c  —  FT4222 SPI Master Flash 燒錄與驗證工具 (支援雙面板平行燒錄)

gcc -O2 -Wall -o SPI_Write SPI_Write.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

 *   sudo ./SPI_Write --list                 列出對照表與偵測結果
 *   sudo ./SPI_Write                        兩片都燒 (預設使用 test.bin)
 *   sudo ./SPI_Write test.bin               兩片都燒 test.bin
 *   sudo ./SPI_Write --all test.bin         兩片都燒 test.bin
 *   sudo ./SPI_Write --panel 0 test.bin     只燒 panel0 (LEFT)
 *   sudo ./SPI_Write --panel 1 test.bin     只燒 panel1 (RIGHT)
 *   sudo ./SPI_Write --usb 1-2.1 test.bin   依實體 USB 埠位指定
 *   sudo ./SPI_Write --file0 a.bin --file1 b.bin  兩片分別指定不同檔案
 *
 * 選項：
 *   --no-verify       略過讀回驗證 (預設會以 Single SPI 讀回並比對 Checksum)
 *   --single-verify   使用 Single SPI 讀回驗證 (相容性保留，預設即為 Single SPI 驗證)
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
   ※ 請與 I2C_Write.c / Gamma_Write.c 保持一致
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

/* ---------------- Flash 與 SPI 參數 ---------------- */
#define CMD_READ_ID        0x9F  // JEDEC ID
#define CMD_WREN           0x06
#define CMD_READ_STATUS    0x05
#define CMD_CHIP_ERASE     0xC7  // [60] 或 [C7]
#define CMD_PAGE_PROG      0x02
#define CMD_READ_DATA      0x03
#define CMD_QUAD_READ_6B   0x6B  // QSPI 1-1-4 快速讀取
#define CHUNK_SIZE         32768 // 32KB 驗證讀取區塊

#define PAGE_SIZE          256
#define FLASH_TOTAL_BYTES  (8 * 1024 * 1024)  // Flash 容量 (8MB)
#define ERASED_BYTE        0x00               // 補齊預設值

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
    else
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
   SPI Flash 動作輔助函式
====================================================================== */
static bool wait_flash_ready(FT_HANDLE ftHandle, int timeout_ms)
{
    uint8_t cmd = CMD_READ_STATUS;
    uint8_t status = 0;
    uint16_t sz;
    int elapsed = 0;

    do {
        FT4222_SPIMaster_SingleWrite(ftHandle, &cmd, 1, &sz, FALSE);
        FT4222_SPIMaster_SingleRead(ftHandle, &status, 1, &sz, TRUE);
        if (!(status & 0x01)) return true;
        usleep(500);
        elapsed++;
        if (timeout_ms > 0 && elapsed > timeout_ms * 2) {
            return false;
        }
    } while (status & 0x01);

    return true;
}

/* ======================================================================
   單片完整燒錄流程
   回傳 0 = 成功, 1 = 失敗
====================================================================== */
static int ProcessWritePanel(int panelIdx, const char *binFilename, bool doVerify, bool useQspiVerify)
{
    struct timespec tPanelStart = TimeNow();
    const PanelMap *m = &g_panelMap[panelIdx];
    FT_HANDLE       ftHandle = NULL;
    FT_STATUS       ftStatus;
    FT4222_STATUS   ft4222Status;
    const Chip     *c;
    int             chipIdx;
    uint16          sz = 0;
    uint8_t         wren = CMD_WREN;
    uint32_t        write_checksum = 0;
    uint32_t        read_checksum = 0;

    LogMsg(m->name, "開始處理 usb=%s (檔案: %s)\n", m->usb, binFilename);

    /* 檢查對應 FT4222 晶片 */
    chipIdx = FindChipByUsb(m->usb);
    if (chipIdx < 0)
    {
        LogMsg(m->name, "[錯誤] usb=%s 上找不到 FT4222\n", m->usb);
        return 1;
    }

    c = &g_chip[chipIdx];
    if (!c->hasA)
    {
        LogMsg(m->name, "[錯誤] FT4222 Interface A (SPI Master) 缺失\n");
        return 1;
    }

    /* 讀取 BIN 檔案 */
    FILE *fp = fopen(binFilename, "rb");
    if (!fp)
    {
        LogMsg(m->name, "[錯誤] 無法開啟檔案: %s\n", binFilename);
        return 1;
    }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (file_size <= 0)
    {
        LogMsg(m->name, "[錯誤] 檔案為空或讀取大小失敗！\n");
        fclose(fp);
        return 1;
    }
    if (file_size > FLASH_TOTAL_BYTES)
    {
        LogMsg(m->name, "[錯誤] 檔案大小 (%ld bytes) 超過 Flash 容量 (%d bytes)！\n",
               file_size, FLASH_TOTAL_BYTES);
        fclose(fp);
        return 1;
    }

    /* 計算所需頁數 (需容納 file_size + 4 bytes checksum) */
    uint32_t total_pages = (uint32_t)((file_size + 4 + PAGE_SIZE - 1) / PAGE_SIZE);
    uint32_t total_bytes = total_pages * (uint32_t)PAGE_SIZE;

    uint8_t *file_data = (uint8_t *)calloc(total_bytes, 1);
    if (!file_data)
    {
        LogMsg(m->name, "[錯誤] 記憶體配置失敗！\n");
        fclose(fp);
        return 1;
    }

    if (fread(file_data, 1, (size_t)file_size, fp) != (size_t)file_size)
    {
        LogMsg(m->name, "[錯誤] 讀取檔案內容失敗！\n");
        free(file_data);
        fclose(fp);
        return 1;
    }
    fclose(fp);

    LogMsg(m->name, "檔案大小: %ld bytes (%.2f KB), 頁數: %u 頁 (補齊後: %u bytes)\n",
           file_size, file_size / 1024.0, total_pages, total_bytes);

    /* 開啟 FT4222 裝置 */
    ftStatus = FT_OpenEx((PVOID)(uintptr_t)c->locA, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        LogMsg(m->name, "[錯誤] 無法開啟 SPI 裝置 loc=0x%08X (code=%d)\n",
               (unsigned)c->locA, (int)ftStatus);
        free(file_data);
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);

    /* 初始化 SPI Master (Single SPI, CLK_DIV_8) */
    ft4222Status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_8,
                                         CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (ft4222Status != FT4222_OK)
    {
        LogMsg(m->name, "[錯誤] SPI Master 初始化失敗 (code=%d)\n", ft4222Status);
        free(file_data);
        FT_Close(ftHandle);
        return 1;
    }

    /* 讀取 Flash JEDEC ID */
    uint8_t id_cmd = CMD_READ_ID;
    uint8_t id_buf[3] = {0};
    FT4222_SPIMaster_SingleWrite(ftHandle, &id_cmd, 1, &sz, FALSE);
    FT4222_SPIMaster_SingleRead(ftHandle, id_buf, 3, &sz, TRUE);
    LogMsg(m->name, "Flash JEDEC ID: %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);

    FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
    uint8_t cmd_wrsr2[2] = {0x31, (uint8_t)(0x02)}; // Write Status Register 2 0x31
    FT4222_SPIMaster_SingleWrite(ftHandle, cmd_wrsr2, 2, &sz, TRUE);

    /* STEP 1: Chip Erase */
    LogMsg(m->name, "正在執行 Chip Erase (請稍候)...\n");
    struct timespec tEraseStart = TimeNow();

    FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
    uint8_t erase_cmd = CMD_CHIP_ERASE;
    FT4222_SPIMaster_SingleWrite(ftHandle, &erase_cmd, 1, &sz, TRUE);

    if (!wait_flash_ready(ftHandle, 30000))
    {
        LogMsg(m->name, "[錯誤] Chip Erase 逾時 (30 秒)\n");
        free(file_data);
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }

    struct timespec tEraseEnd = TimeNow();
    double erase_time = TimeDiffSec(tEraseStart, tEraseEnd);
    LogMsg(m->name, "Chip Erase 完成, 耗時: %.2f 秒\n", erase_time);

    /* STEP 2: Page Program */
    LogMsg(m->name, "正在燒錄資料 (%u 頁)...\n", total_pages);
    struct timespec tProgStart = TimeNow();
    int write_ok = 1;

    for (uint32_t p = 0; p < total_pages; p++)
    {
        uint8_t tx_buf[4 + PAGE_SIZE];
        uint32_t addr = p * PAGE_SIZE;

        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);

        tx_buf[0] = CMD_PAGE_PROG;
        tx_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        tx_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
        tx_buf[3] = (uint8_t)(addr & 0xFF);

        for (int i = 0; i < PAGE_SIZE; i++)
        {
            uint32_t cur = addr + i;
            uint8_t data = file_data[cur];
            tx_buf[4 + i] = data;

            if (cur < (uint32_t)file_size)
            {
                write_checksum += data;
            }
            else if (cur == (uint32_t)file_size)
            {
                data = (uint8_t)((write_checksum >> 24) & 0xFF);
                tx_buf[4 + i] = data;
            }
            else if (cur == (uint32_t)(file_size + 1))
            {
                data = (uint8_t)((write_checksum >> 16) & 0xFF);
                tx_buf[4 + i] = data;
            }
            else if (cur == (uint32_t)(file_size + 2))
            {
                data = (uint8_t)((write_checksum >> 8) & 0xFF);
                tx_buf[4 + i] = data;
            }
            else if (cur == (uint32_t)(file_size + 3))
            {
                data = (uint8_t)(write_checksum & 0xFF);
                tx_buf[4 + i] = data;
            }
        }

        ft4222Status = FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + PAGE_SIZE, &sz, TRUE);
        if (ft4222Status != FT4222_OK)
        {
            LogMsg(m->name, "[錯誤] 寫入失敗，Page %u (code=%d)\n", p, ft4222Status);
            write_ok = 0;
            break;
        }

        if (!wait_flash_ready(ftHandle, 1000))
        {
            LogMsg(m->name, "[錯誤] Page %u 程式化後等待逾時\n", p);
            write_ok = 0;
            break;
        }

        if (p % 4000 == 0 || p == total_pages - 1)
        {
            LogMsg(m->name, "燒錄進度: %3d%% [Page %u / %u]\n",
                   (int)((p + 1) * 100 / total_pages), p + 1, total_pages);
        }
    }

    struct timespec tProgEnd = TimeNow();
    double write_time = TimeDiffSec(tProgStart, tProgEnd);
    LogMsg(m->name, "燒錄完成, 耗時: %.2f 秒 (平均 %.2f KB/s)\n",
           write_time, (total_bytes / 1024.0) / (write_time > 0 ? write_time : 1));

    /* STEP 3: 讀取並驗證 (資料區支援 QSPI 快速讀取，尾端 Checksum 一律使用 Single SPI 0x03 CLK_DIV_8) */
    int total_match = 1;
    uint32_t first_mismatch = 0xFFFFFFFF;
    uint32_t tail_checksum_RD = 0;
    double read_time = 0.0;

    if (write_ok && doVerify)
    {
        if (useQspiVerify)
        {
            LogMsg(m->name, "正在以 QSPI (1-1-4 CMD 0x6B) 快速驗證資料 (%ld bytes)...\n", file_size);
            struct timespec tVerifyStart = TimeNow();

            /* 切換至 QSPI 模式 (CLK_DIV_8) */
            ft4222Status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_QUAD, CLK_DIV_8,
                                                 CLK_IDLE_LOW, CLK_LEADING, 0x01);
            if (ft4222Status != FT4222_OK)
            {
                LogMsg(m->name, "[警告] QSPI 初始化失敗 (code=%d), 降級為 Single SPI 驗證\n", ft4222Status);
                goto fallback_single_verify;
            }
            FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);

            uint8_t *rx_chunk = (uint8_t *)malloc(CHUNK_SIZE);
            if (!rx_chunk)
            {
                LogMsg(m->name, "[錯誤] QSPI 驗證緩衝區配置失敗, 降級為 Single SPI 驗證\n");
                goto fallback_single_verify;
            }

            uint32_t verify_target = (uint32_t)file_size;
            uint8_t write_buf[5];

            for (uint32_t addr = 0; addr < verify_target; addr += CHUNK_SIZE)
            {
                uint16_t readLen = (uint16_t)CHUNK_SIZE;
                if (addr + CHUNK_SIZE > verify_target)
                    readLen = (uint16_t)(verify_target - addr);

                write_buf[0] = CMD_QUAD_READ_6B;
                write_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
                write_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
                write_buf[3] = (uint8_t)(addr & 0xFF);
                write_buf[4] = 0x00; // Dummy Byte

                uint32_t transferred = 0;
                ft4222Status = FT4222_SPIMaster_MultiReadWrite(
                    ftHandle, rx_chunk, write_buf,
                    5, 0, readLen, &transferred
                );

                if (ft4222Status != FT4222_OK)
                {
                    LogMsg(m->name, "[錯誤] QSPI 讀取失敗，位址 0x%06X (code=%d)\n", addr, ft4222Status);
                    total_match = 0;
                    break;
                }

                for (uint32_t i = 0; i < transferred; i++)
                {
                    uint32_t cur = addr + i;
                    read_checksum += rx_chunk[i];
                    if (rx_chunk[i] != file_data[cur])
                    {
                        total_match = 0;
                        if (first_mismatch == 0xFFFFFFFF)
                            first_mismatch = cur;
                    }
                }

                if ((addr % (1024 * 1024)) == 0 || (addr + transferred >= verify_target))
                {
                    float progress = (float)(addr + transferred) / verify_target * 100.0f;
                    if (progress > 100.0f) progress = 100.0f;
                    LogMsg(m->name, "QSPI 驗證進度: %5.1f%% [Addr: 0x%06X]\n", progress, addr);
                }
            }

            free(rx_chunk);
            FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_HIGH);

            /* Checksum 讀取：切換為 Single SPI (CMD 0x03, CLK_DIV_8) 專責讀取尾端 4 bytes Checksum */
            FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_8,
                                  CLK_IDLE_LOW, CLK_LEADING, 0x01);
            uint32_t tail_addr = (uint32_t)file_size;
            uint8_t read_cmd[4] = {
                CMD_READ_DATA, // 0x03
                (uint8_t)((tail_addr >> 16) & 0xFF),
                (uint8_t)((tail_addr >> 8) & 0xFF),
                (uint8_t)(tail_addr & 0xFF)
            };
            uint8_t tail_buf[4] = {0};
            uint16 sz16 = 0;
            FT4222_SPIMaster_SingleWrite(ftHandle, read_cmd, 4, &sz16, FALSE);
            FT4222_SPIMaster_SingleRead(ftHandle, tail_buf, 4, &sz16, TRUE);
            if (sz16 == 4)
            {
                tail_checksum_RD = ((uint32_t)tail_buf[0] << 24) |
                                   ((uint32_t)tail_buf[1] << 16) |
                                   ((uint32_t)tail_buf[2] << 8)  |
                                   ((uint32_t)tail_buf[3]);
            }

            struct timespec tVerifyEnd = TimeNow();
            read_time = TimeDiffSec(tVerifyStart, tVerifyEnd);
            LogMsg(m->name, "QSPI 驗證讀取完成, 耗時: %.2f 秒 (平均 %.2f KB/s)\n",
                   read_time, (file_size / 1024.0) / (read_time > 0 ? read_time : 1));
        }
        else
        {
fallback_single_verify:
            LogMsg(m->name, "正在以 Single SPI 讀取並驗證資料 (%u 頁)...\n", total_pages);
            struct timespec tVerifyStart = TimeNow();

            for (uint32_t p = 0; p < total_pages; p++)
            {
                uint32_t addr = p * PAGE_SIZE;
                uint8_t read_cmd[4] = {
                    CMD_READ_DATA,
                    (uint8_t)((addr >> 16) & 0xFF),
                    (uint8_t)((addr >> 8) & 0xFF),
                    (uint8_t)(addr & 0xFF)
                };
                uint8_t rx_buf[PAGE_SIZE];

                FT4222_SPIMaster_SingleWrite(ftHandle, read_cmd, 4, &sz, FALSE);
                FT4222_SPIMaster_SingleRead(ftHandle, rx_buf, PAGE_SIZE, &sz, TRUE);

                for (int i = 0; i < PAGE_SIZE; i++)
                {
                    uint32_t cur = addr + i;
                    if (cur < (uint32_t)file_size)
                    {
                        read_checksum += rx_buf[i];
                        if (rx_buf[i] != file_data[cur])
                        {
                            total_match = 0;
                            if (first_mismatch == 0xFFFFFFFF)
                                first_mismatch = cur;
                        }
                    }
                    else if (cur == (uint32_t)file_size)
                        tail_checksum_RD |= ((uint32_t)rx_buf[i] << 24);
                    else if (cur == (uint32_t)(file_size + 1))
                        tail_checksum_RD |= ((uint32_t)rx_buf[i] << 16);
                    else if (cur == (uint32_t)(file_size + 2))
                        tail_checksum_RD |= ((uint32_t)rx_buf[i] << 8);
                    else if (cur == (uint32_t)(file_size + 3))
                        tail_checksum_RD |= (uint32_t)rx_buf[i];
                }

                if (p % 4000 == 0 || p == total_pages - 1)
                {
                    LogMsg(m->name, "驗證進度: %3d%% [Page %u / %u]\n",
                           (int)((p + 1) * 100 / total_pages), p + 1, total_pages);
                }
            }

            struct timespec tVerifyEnd = TimeNow();
            read_time = TimeDiffSec(tVerifyStart, tVerifyEnd);
            LogMsg(m->name, "Single SPI 驗證讀取完成, 耗時: %.2f 秒\n", read_time);
        }
    }

    /* 釋放資源 */
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_HIGH);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    free(file_data);

    struct timespec tPanelEnd = TimeNow();
    double totalSec = TimeDiffSec(tPanelStart, tPanelEnd);

    bool pass = write_ok && (!doVerify || (total_match && (write_checksum == read_checksum) && (tail_checksum_RD == write_checksum)));

    LogMsg(m->name, "---------------- 總結 ----------------\n");
    LogMsg(m->name, "Flash ID     : %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
    LogMsg(m->name, "寫入 Checksum: 0x%08X\n", write_checksum);
    if (doVerify)
        LogMsg(m->name, "回讀 Checksum: 0x%08X (Single SPI 0x03 尾端驗證: 0x%08X %s)\n",
               read_checksum, tail_checksum_RD,
               (tail_checksum_RD == write_checksum ? "OK" : "MISMATCH"));
    LogMsg(m->name, "擦除時間     : %.2f 秒\n", erase_time);
    LogMsg(m->name, "燒錄時間     : %.2f 秒 (%.2f KB/s)\n",
           write_time, (total_bytes / 1024.0) / (write_time > 0 ? write_time : 1));
    if (doVerify)
        LogMsg(m->name, "驗證時間     : %.2f 秒\n", read_time);
    LogMsg(m->name, "總耗時       : %.2f 秒\n", totalSec);

    if (pass)
    {
        LogMsg(m->name, "驗證結果     : [ PASS ]\n");
        LogMsg(m->name, "--------------------------------------\n");
        return 0;
    }
    else
    {
        LogMsg(m->name, "驗證結果     : [ FAIL ]");
        if (first_mismatch != 0xFFFFFFFF)
            printf(" (第一個不符位址: 0x%06X)", first_mismatch);
        printf("\n");
        LogMsg(m->name, "--------------------------------------\n");
        return 1;
    }
}

/* ======================================================================
   pthread 雙執行緒平行處理
====================================================================== */
typedef struct {
    int         panelIdx;
    char        binFilename[512];
    bool        doVerify;
    bool        useQspiVerify;
    int         result;
} WriteThreadArg;

static void *SPIWritePanelThread(void *arg)
{
    WriteThreadArg *p = (WriteThreadArg *)arg;
    p->result = ProcessWritePanel(p->panelIdx, p->binFilename, p->doVerify, p->useQspiVerify);
    return NULL;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "用法: sudo %s [選項] [檔案.bin]\n"
        "\n"
        "  --list            列出對照表與偵測結果後離開\n"
        "  --all             燒錄全部 panel (預設)\n"
        "  --panel <N>       只燒錄第 N 片 (0~%d, 可重複)\n"
        "  --usb <X-Y.Z>     依實體 USB 埠位指定 (可重複)\n"
        "  --no-verify       略過讀回驗證 (預設開啟驗證)\n"
        "  --single-verify   使用 Single SPI 全程驗證 (預設為 QSPI 資料快速驗證 + Single SPI 尾端校驗碼驗證)\n"
        "  --file0 <檔名>    指定 panel0 (LEFT) 的 bin 檔\n"
        "  --file1 <檔名>    指定 panel1 (RIGHT) 的 bin 檔\n"
        "  [檔案.bin]        輸入檔案 (若無指定則預設為 test.bin)\n"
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
    bool        doList        = false;
    bool        selectAll     = true;
    bool        doVerify      = true;
    bool        useQspiVerify = true;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount = 0;
    char        panelFile[PANEL_COUNT][512];
    const char *defaultFile = NULL;
    int         result = 0;
    int         i;

    memset(selected, 0, sizeof(selected));
    for (i = 0; i < PANEL_COUNT; i++)
        panelFile[i][0] = '\0';

    /* ---------- 解析參數 ---------- */
    for (i = 1; i < argc; i++)
    {
        const char *a = argv[i];

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)
        {
            Usage(argv[0]);
            return 0;
        }
        else if (strcmp(a, "--list") == 0)          doList = true;
        else if (strcmp(a, "--all") == 0)           selectAll = true;
        else if (strcmp(a, "--no-verify") == 0)     doVerify = false;
        else if (strcmp(a, "--single-verify") == 0) useQspiVerify = false;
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
        else if (strcmp(a, "--file0") == 0 && i + 1 < argc)
        {
            snprintf(panelFile[0], sizeof(panelFile[0]), "%s", argv[++i]);
        }
        else if (strcmp(a, "--file1") == 0 && i + 1 < argc)
        {
            snprintf(panelFile[1], sizeof(panelFile[1]), "%s", argv[++i]);
        }
        else if (a[0] != '-')
        {
            defaultFile = a;
        }
        else
        {
            LogMsg(NULL, "[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    /* 若無指定個別檔名，則採用位置參數或預設 test.bin */
    if (!defaultFile)
        defaultFile = "test.bin";

    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (panelFile[i][0] == '\0')
            snprintf(panelFile[i], sizeof(panelFile[i]), "%s", defaultFile);
    }

    /* ---------- --usb 與 --all 換算成 index ---------- */
    for (i = 0; i < wantUsbCount; i++)
    {
        int j, hit = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (strcmp(g_panelMap[j].usb, wantUsb[i]) == 0)
            { selected[j] = true; hit = 1; break; }
        if (!hit)
            LogMsg(NULL, "[警告] usb=%s 不在內建對照表內\n", wantUsb[i]);
    }

    if (selectAll)
        for (i = 0; i < PANEL_COUNT; i++)
            selected[i] = true;

    /* ---------- 列舉裝置 ---------- */
    int ft_lock_fd = ft4222_lock_acquire("SPI_Write");
    if (EnumerateChipsStable(selectAll ? NULL : selected) <= 0)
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

    /* ---------- pthread 多執行緒平行執行 ---------- */
    {
        int chosen = 0;
        pthread_t threads[PANEL_COUNT];
        WriteThreadArg threadArgs[PANEL_COUNT];
        bool threadStarted[PANEL_COUNT];
        memset(threadStarted, 0, sizeof(threadStarted));

        for (i = 0; i < PANEL_COUNT; i++)
            if (selected[i]) chosen++;

        if (chosen == 0)
        {
            LogMsg(NULL, "[錯誤] 沒有選到任何 panel\n");
            ft4222_lock_release(ft_lock_fd);
            return 0xFF;
        }

        struct timespec tBurnStart = TimeNow();
        LogMsg(NULL, "\n=== 啟動平行燒錄 (%d 片 Flash 同時執行) ===\n", chosen);

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (!selected[i])
                continue;

            threadArgs[i].panelIdx      = i;
            snprintf(threadArgs[i].binFilename, sizeof(threadArgs[i].binFilename),
                     "%s", panelFile[i]);
            threadArgs[i].doVerify      = doVerify;
            threadArgs[i].useQspiVerify = useQspiVerify;
            threadArgs[i].result        = 0;

            if (pthread_create(&threads[i], NULL, SPIWritePanelThread, &threadArgs[i]) != 0)
            {
                LogMsg(g_panelMap[i].name, "[警告] 無法建立 pthread 執行緒, 改為直接執行\n");
                threadArgs[i].result = ProcessWritePanel(i, threadArgs[i].binFilename, doVerify, useQspiVerify);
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
        LogMsg(NULL, "\n=== 平行燒錄完成, 總耗時: %.6f 秒 (%.3f ms) ===\n",
               TimeDiffSec(tBurnStart, tBurnEnd), TimeDiffMs(tBurnStart, tBurnEnd));
    }

    LogMsg(NULL, "\n==============================================\n");
    if (result == 0)
    {
        LogMsg(NULL, "全部 panel 燒錄與驗證成功。\n");
    }
    else
    {
        LogMsg(NULL, "有 panel 燒錄失敗, bitmask = 0x%02X:", result);
        for (i = 0; i < PANEL_COUNT; i++)
            if (result & (1 << i))
                printf(" %s", g_panelMap[i].name);
        printf("\n");
    }

    ft4222_lock_release(ft_lock_fd);

    struct timespec tMainEnd = TimeNow();
    LogMsg(NULL, "操作完成, 設備已關閉, 程式總執行時間: %.6f 秒 (%.3f ms)。\n",
           TimeDiffSec(tStartMain, tMainEnd), TimeDiffMs(tStartMain, tMainEnd));

    return result;
}
