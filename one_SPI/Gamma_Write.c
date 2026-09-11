/*
gcc -O2 -Wall -o Gamma_Write Gamma_Write.c \
      -L. \
      -lft4222 -lftd2xx \
      -lpthread -lrt -ldl \
      -Wl,-rpath,.

 *   sudo ./Gamma_Write --list
 *   sudo ./Gamma_Write --all
 *   sudo ./Gamma_Write --panel 0
 *   sudo ./Gamma_Write --panel 1 --csv other.csv
 *   sudo ./Gamma_Write --usb 1-2.1
 *
 * 其他選項:
 *   --delay <ms>      每筆指令間隔 (預設 20)
 *   --dry-run         只解析 CSV 並印出,不寫 I2C
 *
 * panel 編號由下方 g_panelMap[] 的實體 USB 埠位決定,
 * 不隨 USB 列舉順序或插拔順序改變。
 *
 * 本程式不做 PanelReset,前提是面板已由 I2C_Write 初始化完成。
 * 離開碼:bitmask。bit0=第0片失敗 ... 0 表示全部成功。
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

/* ======================================================================
   【要改就改這裡】Panel 對照表
   usb  : dmesg -w / lsusb -t 顯示的實體埠位,例如 1-2.1
   name  : 顯示名稱
   csv   : 該片預設的 gamma 檔
   表格順序即 panel 編號:第 0 列 = --panel 0
====================================================================== */
typedef struct {
    const char *usb;
    const char *name;
    const char *csv;
} PanelMap;

static const PanelMap g_panelMap[] = {
    { "1-2.1", "LEFT",  "/home/auo/Desktop/CDMC/one_SPI/gamma/0524.csv" },  /* 左上 USB */
    { "1-2.3", "RIGHT", "/home/auo/Desktop/CDMC/one_SPI/gamma/0523.csv" },  /* 右上 USB */
};

#define PANEL_COUNT ((int)(sizeof(g_panelMap) / sizeof(g_panelMap[0])))

/* ---------------- 參數設定 ---------------- */
#define CMDDATA_LENGTH_MAX  5
#define ROW_STRIDE          (CMDDATA_LENGTH_MAX + 1)

#define PANEL_ADDR_7BIT     0x40
#define WRITE_RETRY         5
#define ABORT_AFTER_FAILS   8
#define I2C_KBPS            400

#define MAX_CHIPS           8
#define MAX_GAMMA_ROWS      1024

#define ENUM_SETTLE_MS      1000
#define ENUM_STEP_MS         100

static int  g_cmdDelayUs = 0;
static bool g_dryRun     = false;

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

/* 本程式只用 A interface */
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
        printf("[警告] 等待 %d ms 後仍有對照表中的埠位沒對上,繼續嘗試\n",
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
        if (c >= 0 && g_chip[c].hasA)
            printf("base=0x%08X A=0x%08X OK\n",
                   (unsigned)g_chip[c].locBase, (unsigned)g_chip[c].locA);
        else
            printf("未連接\n");
        printf("        csv=%s\n", g_panelMap[i].csv);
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

        printf("  usb=%-9s base=0x%08X A=%c %s\n",
               g_chip[i].usbPath[0] ? g_chip[i].usbPath : "?",
               (unsigned)g_chip[i].locBase,
               g_chip[i].hasA ? 'Y' : '-',
               mapped ? "" : "← 不在對照表內,不會被燒");
    }
    printf("\n");
}

/* ======================================================================
   CSV 解析
   每行:  CMD, DATA0 [, DATA1]        以逗號或空白分隔,16 進位
   或:    {len, cmd, d0 [, d1]}
   '#' 或 '//' 之後為註解。第一行若為欄位標題會自動略過。
====================================================================== */
typedef struct {
    uint8_t (*rows)[ROW_STRIDE];
    size_t   count;      /* 含結束列 */
    char     src[288];
} GammaSet;

static void GammaFree(GammaSet *g)
{
    if (g->rows) free(g->rows);
    g->rows  = NULL;
    g->count = 0;
}

static int LoadGammaCsv(const char *path, GammaSet *g)
{
    struct timespec tLoadStart = TimeNow();
    FILE  *f;
    char   line[512];
    size_t n = 0;
    int    lineNo = 0;
    int    bad = 0;
    bool   sawEnd = false;

    memset(g, 0, sizeof(*g));

    f = fopen(path, "r");
    if (!f)
    {
        printf("[錯誤] 無法開啟 CSV: %s\n", path);
        return -1;
    }

    g->rows = calloc(MAX_GAMMA_ROWS, ROW_STRIDE);
    if (!g->rows)
    {
        fclose(f);
        printf("[錯誤] 記憶體配置失敗\n");
        return -1;
    }

    while (fgets(line, sizeof(line), f))
    {
        char         *p = line, *tok, *cmt;
        unsigned long v[4];
        int           cnt = 0;
        bool          fail = false;
        bool          braced;
        uint8_t       len, cmd, d0, d1;

        lineNo++;

        cmt = strchr(p, '#');
        if (cmt) *cmt = '\0';
        cmt = strstr(p, "//");
        if (cmt) *cmt = '\0';

        braced = (strchr(p, '{') != NULL);

        for (tok = strtok(p, " \t,;{}\r\n"); tok && cnt < 4;
             tok = strtok(NULL, " \t,;{}\r\n"))
        {
            char         *end = NULL;
            unsigned long val;

            if (tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X'))
                val = strtoul(tok + 2, &end, 16);
            else
                val = strtoul(tok, &end, 16);

            if (end == tok || *end != '\0' || val > 0xFF)
            {
                fail = true;
                break;
            }
            v[cnt++] = val;
        }

        if (fail)
        {
            if (lineNo == 1 && n == 0)      /* 第一行當標題略過 */
                continue;
            printf("[警告] %s 第 %d 行格式錯誤,已略過\n", path, lineNo);
            bad++;
            continue;
        }

        if (braced)
        {
            if (cnt < 3)
                continue;

            if (v[0] == 0xFF)               /* {0xFF,0,0} 結束符號 */
            {
                sawEnd = true;
                break;
            }

            if (v[0] != 1 && v[0] != 2)
            {
                printf("[警告] %s 第 %d 行 len=%lu 不支援,已略過\n",
                       path, lineNo, v[0]);
                bad++;
                continue;
            }
            if (cnt < (int)v[0] + 2)
            {
                printf("[警告] %s 第 %d 行 len=%lu 但只有 %d 個資料欄,已略過\n",
                       path, lineNo, v[0], cnt - 2);
                bad++;
                continue;
            }

            len = (uint8_t)v[0];
            cmd = (uint8_t)v[1];
            d0  = (uint8_t)v[2];
            d1  = (uint8_t)((len == 2) ? v[3] : 0);
        }
        else
        {
            if (cnt < 2)
                continue;

            len = (uint8_t)(cnt >= 3 ? 2 : 1);
            cmd = (uint8_t)v[0];
            d0  = (uint8_t)v[1];
            d1  = (uint8_t)((len == 2) ? v[2] : 0);
        }

        if (n >= MAX_GAMMA_ROWS - 1)
        {
            printf("[警告] %s 超過 %d 列,其餘忽略\n", path, MAX_GAMMA_ROWS - 1);
            break;
        }

        g->rows[n][0] = len;
        g->rows[n][1] = cmd;
        g->rows[n][2] = d0;
        g->rows[n][3] = d1;
        n++;
    }
    fclose(f);

    g->rows[n][0] = 0xFF;
    g->count = n + 1;
    snprintf(g->src, sizeof(g->src), "%s", path);

    if (n == 0)
    {
        printf("[錯誤] %s 內沒有有效指令\n", path);
        GammaFree(g);
        return -1;
    }

    struct timespec tLoadEnd = TimeNow();
    printf("[提示] 載入 %s:%zu 筆指令%s%s, 耗時: %.6f 秒 (%.3f ms)\n", path, n,
           sawEnd ? "(遇到結束符號)" : "",
           bad ? "(有錯誤行被略過)" : "",
           TimeDiffSec(tLoadStart, tLoadEnd), TimeDiffMs(tLoadStart, tLoadEnd));
    return 0;
}

/* ======================================================================
   I2C 寫入
====================================================================== */
static int I2C_Write1(FT_HANDLE h, uint8 addr, uint8 cmd, uint8 d0)
{
    uint8  buf[2] = { cmd, d0 };
    uint16 got = 0;
    if (FT4222_I2CMaster_Write(h, addr, buf, sizeof(buf), &got) != FT4222_OK
        || got != sizeof(buf))
        return 1;
    return 0;
}

static int I2C_Write2(FT_HANDLE h, uint8 addr, uint8 cmd, uint8 d0, uint8 d1)
{
    uint8  buf[3] = { cmd, d0, d1 };
    uint16 got = 0;
    if (FT4222_I2CMaster_Write(h, addr, buf, sizeof(buf), &got) != FT4222_OK
        || got != sizeof(buf))
        return 1;
    return 0;
}

static int SendTable(FT_HANDLE h, uint8 addr, const GammaSet *g,
                     const char *panelName)
{
    int             failCount  = 0;
    int             consecFail = 0;
    size_t          i;
    size_t          validRows  = 0;
    struct timespec tStart     = TimeNow();
    double          pureI2cSec = 0.0;

    printf("[%s] === 開始寫入 Gamma (%s) ===\n", panelName, g->src);

    for (i = 0; i < g->count; i++)
    {
        const uint8_t *row = g->rows[i];
        uint8_t len = row[0], cmd = row[1], d0 = row[2], d1 = row[3];
        int rc, retry;

        if (len == 0xFF)
            break;

        validRows++;

        if (g_dryRun)
        {
            if (len == 1)
                printf("  [dry] %02X %02X\n", cmd, d0);
            else
                printf("  [dry] %02X %02X %02X\n", cmd, d0, d1);
            continue;
        }

        struct timespec tCmd0 = TimeNow();
        rc = (len == 1) ? I2C_Write1(h, addr, cmd, d0)
                        : I2C_Write2(h, addr, cmd, d0, d1);
        struct timespec tCmd1 = TimeNow();
        pureI2cSec += TimeDiffSec(tCmd0, tCmd1);

        if (rc != 0)
        {
            for (retry = 0; retry < WRITE_RETRY; retry++)
            {
                FT4222_I2CMaster_Reset(h);
                struct timespec tRetry0 = TimeNow();
                rc = (len == 1) ? I2C_Write1(h, addr, cmd, d0)
                                : I2C_Write2(h, addr, cmd, d0, d1);
                struct timespec tRetry1 = TimeNow();
                pureI2cSec += TimeDiffSec(tRetry0, tRetry1);
                if (rc == 0)
                    break;
            }

            if (rc != 0)
            {
                failCount++;
                consecFail++;
                printf("[%s][錯誤] 第 %zu 筆失敗: cmd=0x%02X\n",
                       panelName, i, cmd);

                if (consecFail >= ABORT_AFTER_FAILS)
                {
                    printf("[%s][錯誤] 連續 %d 筆失敗,判定面板未連接或未初始化,"
                           "中止\n", panelName, consecFail);
                    failCount++;
                    break;
                }
            }
            else
            {
                consecFail = 0;
                printf("[%s][提示] 第 %zu 筆 cmd=0x%02X 重試後成功\n",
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

    if (g_dryRun)
    {
        printf("[%s] === Gamma 模擬寫入結束, 耗時: %.6f 秒 (%.3f ms) ===\n",
               panelName, totalSec, totalMs);
    }
    else
    {
        printf("[%s] === Gamma 寫入結束, 失敗 %d 筆, 耗時: %.6f 秒 (%.3f ms) [純 I2C: %.6f 秒 (%.3f ms), 平均每筆: %.3f ms] ===\n",
               panelName, failCount,
               totalSec, totalMs, pureI2cSec, pureMs, avgMs);
    }
    return failCount;
}

/* ======================================================================
   單片流程 (不做 reset)
====================================================================== */
static int ProcessPanel(int panelIdx, const char *csvOverride)
{
    struct timespec tPanelStart = TimeNow();
    const PanelMap *m = &g_panelMap[panelIdx];
    const char     *csv = csvOverride ? csvOverride : m->csv;
    FT_HANDLE       ftHandle = NULL;
    GammaSet        g;
    int             chipIdx;
    int             failCount;

    printf("\n──────────────────────────────────────────────\n");
    printf(" [%d] %s  (usb=%s)\n", panelIdx, m->name, m->usb);
    printf("──────────────────────────────────────────────\n");

    if (LoadGammaCsv(csv, &g) != 0)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] 載入 CSV 失敗 (耗時: %.6f 秒)\n",
               m->name, TimeDiffSec(tPanelStart, tPanelEnd));
        return 1;
    }

    if (g_dryRun)
    {
        failCount = SendTable(NULL, 0, &g, m->name);
        GammaFree(&g);
        struct timespec tPanelEnd = TimeNow();
        double panelSec = TimeDiffSec(tPanelStart, tPanelEnd);
        double panelMs  = TimeDiffMs(tPanelStart, tPanelEnd);
        printf("[%s] Gamma 模擬完成, 耗時: %.6f 秒 (%.3f ms)。\n",
               m->name, panelSec, panelMs);
        return failCount ? 1 : 0;
    }

    chipIdx = FindChipByUsb(m->usb);
    if (chipIdx < 0 || !g_chip[chipIdx].hasA)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] usb=%s 上找不到 FT4222,跳過 (耗時: %.6f 秒)\n",
               m->name, m->usb, TimeDiffSec(tPanelStart, tPanelEnd));
        GammaFree(&g);
        return 1;
    }

    if (FT_OpenEx((PVOID)(uintptr_t)g_chip[chipIdx].locA, FT_OPEN_BY_LOCATION,
                  &ftHandle) != FT_OK)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] 無法開啟 I2C 裝置 loc=0x%08X (耗時: %.6f 秒)\n",
               m->name, (unsigned)g_chip[chipIdx].locA, TimeDiffSec(tPanelStart, tPanelEnd));
        GammaFree(&g);
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);
    FT4222_SetClock(ftHandle, SYS_CLK_80);

    if (FT4222_I2CMaster_Init(ftHandle, I2C_KBPS) != FT4222_OK)
    {
        struct timespec tPanelEnd = TimeNow();
        printf("[%s][錯誤] I2C 初始化失敗 (耗時: %.6f 秒)\n",
               m->name, TimeDiffSec(tPanelStart, tPanelEnd));
        FT_Close(ftHandle);
        GammaFree(&g);
        return 1;
    }

    failCount = SendTable(ftHandle, PANEL_ADDR_7BIT, &g, m->name);

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    GammaFree(&g);

    struct timespec tPanelEnd = TimeNow();
    double panelSec = TimeDiffSec(tPanelStart, tPanelEnd);
    double panelMs  = TimeDiffMs(tPanelStart, tPanelEnd);

    if (failCount == 0)
        printf("[%s] Gamma 全部寫入成功, 耗時: %.6f 秒 (%.3f ms)。\n", m->name, panelSec, panelMs);
    else
        printf("[%s] 共有 %d 筆失敗, 耗時: %.6f 秒 (%.3f ms)。\n", m->name, failCount, panelSec, panelMs);

    return failCount ? 1 : 0;
}

/* ======================================================================
   pthread 雙執行緒平行處理
====================================================================== */
typedef struct {
    int         panelIdx;
    const char *csvOverride;
    int         result;
} PanelThreadArg;

static void *GammaPanelThread(void *arg)
{
    PanelThreadArg *p = (PanelThreadArg *)arg;
    p->result = ProcessPanel(p->panelIdx, p->csvOverride);
    return NULL;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "用法: sudo %s [選項]\n"
        "\n"
        "  --list            列出對照表與偵測結果後離開\n"
        "  --all             全部 panel (預設)\n"
        "  --panel <N>       指定第 N 片 (可重複)\n"
        "  --usb <X-Y.Z>     依實體 USB 埠位指定 (可重複)\n"
        "  --csv <path>      覆寫 CSV,套用到本次所有選中的 panel\n"
        "  --delay <ms>      每筆指令間隔,預設 0 (原本為 20)\n"
        "  --dry-run         只解析 CSV 並印出,不寫 I2C\n"
        "\n"
        "內建 panel 對照表 (要改請修改原始碼 g_panelMap[] 後重新編譯):\n",
        prog);

    for (i = 0; i < PANEL_COUNT; i++)
        printf("  panel%d  usb=%-9s name=%-6s csv=%s\n",
               i, g_panelMap[i].usb, g_panelMap[i].name, g_panelMap[i].csv);

    printf("\n離開碼為 bitmask:bit0=第0片失敗 ... 0 表示全部成功\n");
}

int main(int argc, char *argv[])
{
    struct timespec tStartMain = TimeNow();
    bool        doList    = false;
    bool        selectAll = true;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount = 0;
    const char *csvPath = NULL;
    int         result = 0, i;

    memset(selected, 0, sizeof(selected));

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
        else if (strcmp(a, "--dry-run") == 0)   g_dryRun = true;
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
        else if (strcmp(a, "--csv") == 0 && i + 1 < argc)
        {
            csvPath = argv[++i];
        }
        else if (strcmp(a, "--delay") == 0 && i + 1 < argc)
        {
            g_cmdDelayUs = atoi(argv[++i]) * 1000;
            if (g_cmdDelayUs < 0) g_cmdDelayUs = 0;
        }
        else
        {
            printf("[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    /* 先換算 --usb 與 --all 的選取結果,以便針對選中的面板進行列舉等待 */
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

    if (EnumerateChipsStable(selectAll ? NULL : selected) <= 0 && !g_dryRun)
        return 0xFF;

    if (doList)
    {
        ListPanels();
        return 0;
    }

    ListPanels();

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

        if (csvPath && chosen > 1)
            printf("[警告] --csv 會套用到 %d 片 panel,"
                   "各片 gamma 不同時請改用 --panel 逐片指定\n", chosen);

        struct timespec tBurnStart = TimeNow();
        printf("\n=== 啟動平行燒錄 (%d 片 panel 同時執行) ===\n", chosen);

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (!selected[i])
                continue;

            threadArgs[i].panelIdx    = i;
            threadArgs[i].csvOverride = csvPath;
            threadArgs[i].result      = 0;

            if (pthread_create(&threads[i], NULL, GammaPanelThread, &threadArgs[i]) != 0)
            {
                printf("[%s][警告] 無法建立 pthread 執行緒,改為直接執行\n", g_panelMap[i].name);
                threadArgs[i].result = ProcessPanel(i, csvPath);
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
        printf("全部 Gamma 寫入成功。\n");
    else
    {
        printf("有 panel 失敗,bitmask = 0x%02X:", result);
        for (i = 0; i < PANEL_COUNT; i++)
            if (result & (1 << i))
                printf(" %s", g_panelMap[i].name);
        printf("\n");
    }

    struct timespec tMainEnd = TimeNow();
    printf("操作完成, 程式總執行時間: %.6f 秒 (%.3f ms)。\n",
           TimeDiffSec(tStartMain, tMainEnd), TimeDiffMs(tStartMain, tMainEnd));

    return result;
}