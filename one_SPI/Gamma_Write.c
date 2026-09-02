/*
 gcc -O2 -Wall -o Gamma_Write Gamma_Write.c \
      -L. \
      -lft4222 -lftd2xx \
      -lpthread -lrt -ldl \
      -Wl,-rpath,.

 *   sudo ./Gamma_Write --list
 *   sudo ./Gamma_Write --panel 0 --csv gamma_LEFT.csv
 *   sudo ./Gamma_Write --panel 1 --csv gamma_RIGHT.csv
 *   sudo ./Gamma_Write --all                     依 panels.conf 的 gamma= 逐片燒
 *   sudo ./Gamma_Write --loc 0x1080 --csv a.csv
 *
 * 其他選項:
 *   --delay <ms>      每筆指令間隔 (預設 20)
 *   --config <path>   設定檔 (預設 /etc/cdmc/panels.conf)
 *   --dry-run         只解析 CSV 並印出,不寫 I2C
 *
 * 本程式不做 PanelReset,前提是面板已由 I2C_Write 初始化完成。
 * 離開碼:bitmask。bit0=第0片失敗 ... 0 表示全部成功。
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <ctype.h>

#include "ftd2xx.h"
#include "libft4222.h"

#define CMDDATA_LENGTH_MAX  5
#define ROW_STRIDE          (CMDDATA_LENGTH_MAX + 1)

#define PANEL_ADDR_7BIT     0x40
#define WRITE_RETRY         5
#define ABORT_AFTER_FAILS   8
#define I2C_KBPS            100

#define MAX_PANELS          8
#define MAX_GAMMA_ROWS      1024
#define DEFAULT_CONFIG      "/etc/cdmc/panels.conf"
#define DEFAULT_GAMMA_DIR   "/etc/cdmc"

#define ENUM_SETTLE_MS      4000
#define ENUM_STEP_MS         200

static int  g_cmdDelayUs = 20000;
static bool g_dryRun     = false;

/* ---------------- Panel 對照表 ---------------- */
typedef struct {
    DWORD locBase;
    DWORD locA, locB;
    bool  hasA, hasB;
    bool  present;
    char  name[32];
    char  csvPath[256];
} Panel;

static Panel g_panel[MAX_PANELS];
static int   g_panelCount = 0;

/* ======================================================================
   裝置列舉
====================================================================== */
static int FindOrAddChip(DWORD base)
{
    int i;
    for (i = 0; i < g_panelCount; i++)
        if (g_panel[i].locBase == base)
            return i;

    if (g_panelCount >= MAX_PANELS)
        return -1;

    memset(&g_panel[g_panelCount], 0, sizeof(Panel));
    g_panel[g_panelCount].locBase = base;
    return g_panelCount++;
}

static int EnumerateChips(void)
{
    DWORD n = 0, i;
    FT_STATUS st;

    g_panelCount = 0;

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
        DWORD flags = 0, type = 0, id = 0, locId = 0;
        char  serial[16] = {0};
        char  desc[64]   = {0};
        FT_HANDLE h = NULL;
        DWORD base;
        int   idx;

        if (FT_GetDeviceInfoDetail(i, &flags, &type, &id, &locId,
                                   serial, desc, &h) != FT_OK)
            continue;

        if (strstr(desc, "FT4222") == NULL)
            continue;

        base = locId & 0xFFFFFFF0u;
        idx  = FindOrAddChip(base);
        if (idx < 0)
            continue;

        if (strstr(desc, "FT4222 A") != NULL || (locId & 0xF) == 1)
        {
            g_panel[idx].locA = locId;
            g_panel[idx].hasA = true;
        }
        else if (strstr(desc, "FT4222 B") != NULL || (locId & 0xF) == 2)
        {
            g_panel[idx].locB = locId;
            g_panel[idx].hasB = true;
        }
    }

    {
        int a, b;
        for (a = 1; a < g_panelCount; a++)
        {
            Panel tmp = g_panel[a];
            for (b = a - 1; b >= 0 && g_panel[b].locBase > tmp.locBase; b--)
                g_panel[b + 1] = g_panel[b];
            g_panel[b + 1] = tmp;
        }
    }

    {
        int a;
        for (a = 0; a < g_panelCount; a++)
        {
            /* 本程式只用 A interface,不強制要求 B */
            g_panel[a].present = g_panel[a].hasA;
            if (g_panel[a].name[0] == '\0')
                snprintf(g_panel[a].name, sizeof(g_panel[a].name),
                         "PANEL%d", a);
        }
    }

    return g_panelCount;
}

static bool AllChipsHaveA(void)
{
    int i;
    if (g_panelCount == 0)
        return false;
    for (i = 0; i < g_panelCount; i++)
        if (!g_panel[i].hasA)
            return false;
    return true;
}

static int EnumerateChipsStable(void)
{
    int  waited = 0, n;
    bool warned = false;

    for (;;)
    {
        n = EnumerateChips();

        if (n > 0 && AllChipsHaveA())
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
    return n;
}

/* ======================================================================
   設定檔:panel0  loc=0x1080  name=LEFT  gamma=/etc/cdmc/gamma_LEFT.csv
====================================================================== */
static void ApplyConfig(const char *path, bool explicitPath)
{
    FILE *f = fopen(path, "r");
    char  line[512];
    Panel ordered[MAX_PANELS];
    int   count = 0;

    if (!f)
    {
        if (explicitPath)
            printf("[警告] 無法讀取設定檔 %s,改用自動列舉順序\n", path);
        return;
    }

    memset(ordered, 0, sizeof(ordered));

    while (fgets(line, sizeof(line), f))
    {
        char *p = line;
        char *locStr, *nameStr, *gStr;
        DWORD base;
        int   i;

        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '#' || *p == '\0' || *p == '\n')
            continue;

        locStr  = strstr(p, "loc=");
        nameStr = strstr(p, "name=");
        gStr    = strstr(p, "gamma=");
        if (!locStr)
            continue;

        base = (DWORD)strtoul(locStr + 4, NULL, 0) & 0xFFFFFFF0u;
        if (count >= MAX_PANELS)
            break;

        for (i = 0; i < g_panelCount; i++)
        {
            if (g_panel[i].locBase == base)
            {
                ordered[count] = g_panel[i];
                break;
            }
        }
        if (i == g_panelCount)
        {
            ordered[count].locBase = base;
            ordered[count].present = false;
        }

        if (nameStr)
        {
            char nm[32];
            if (sscanf(nameStr + 5, "%31s", nm) == 1)
                snprintf(ordered[count].name, sizeof(ordered[count].name),
                         "%s", nm);
        }
        if (ordered[count].name[0] == '\0')
            snprintf(ordered[count].name, sizeof(ordered[count].name),
                     "PANEL%d", count);

        if (gStr)
        {
            char gp[256];
            if (sscanf(gStr + 6, "%255s", gp) == 1)
                snprintf(ordered[count].csvPath,
                         sizeof(ordered[count].csvPath), "%s", gp);
        }

        count++;
    }
    fclose(f);

    if (count > 0)
    {
        memcpy(g_panel, ordered, sizeof(g_panel));
        g_panelCount = count;
        printf("[提示] 已套用設定檔 %s (%d 片)\n", path, count);
    }
}

static void ListPanels(void)
{
    int i;
    printf("\n=== FT4222 / Panel 對照 ===\n");
    if (g_panelCount == 0)
    {
        printf("(未偵測到任何 FT4222)\n");
        return;
    }
    for (i = 0; i < g_panelCount; i++)
    {
        printf("  [%d] %-8s  base=0x%08X  A=0x%08X  %-6s  csv=%s\n",
               i, g_panel[i].name, (unsigned)g_panel[i].locBase,
               (unsigned)g_panel[i].locA,
               g_panel[i].present ? "OK" : "未連接",
               g_panel[i].csvPath[0] ? g_panel[i].csvPath : "(自動尋找)");
    }
    printf("\n");
}

/* ======================================================================
   CSV 解析
   每行:  CMD, DATA0 [, DATA1]        以逗號或空白分隔,16 進位
   '#' 之後為註解。第一行若為欄位標題會自動略過。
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

        /* 大括號、逗號、分號、空白都當分隔符 */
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
            /* {len, cmd, d0 [, d1]} */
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
            /* CMD, DATA0 [, DATA1] */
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

    printf("[提示] 載入 %s:%zu 筆指令%s%s\n", path, n,
           sawEnd ? "(遇到結束符號)" : "",
           bad ? "(有錯誤行被略過)" : "");
    return 0;
}

/* 決定這片要用哪個 CSV */
static int ResolveCsv(const Panel *p, const char *override, GammaSet *g)
{
    char path[288];

    if (override)
        return LoadGammaCsv(override, g);

    if (p->csvPath[0] != '\0')
        return LoadGammaCsv(p->csvPath, g);

    snprintf(path, sizeof(path), "%s/gamma_%s.csv", DEFAULT_GAMMA_DIR, p->name);
    if (LoadGammaCsv(path, g) == 0)
        return 0;

    snprintf(path, sizeof(path), "%s/gamma_0x%08X.csv",
             DEFAULT_GAMMA_DIR, (unsigned)p->locBase);
    return LoadGammaCsv(path, g);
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
    int    failCount  = 0;
    int    consecFail = 0;
    size_t i;

    printf("[%s] === 開始寫入 Gamma (%s) ===\n", panelName, g->src);

    for (i = 0; i < g->count; i++)
    {
        const uint8_t *row = g->rows[i];
        uint8_t len = row[0], cmd = row[1], d0 = row[2], d1 = row[3];
        int rc, retry;

        if (len == 0xFF)
            break;

        if (g_dryRun)
        {
            if (len == 1)
                printf("  [dry] %02X %02X\n", cmd, d0);
            else
                printf("  [dry] %02X %02X %02X\n", cmd, d0, d1);
            continue;
        }

        rc = (len == 1) ? I2C_Write1(h, addr, cmd, d0)
                        : I2C_Write2(h, addr, cmd, d0, d1);

        if (rc != 0)
        {
            for (retry = 0; retry < WRITE_RETRY; retry++)
            {
                FT4222_I2CMaster_Reset(h);
                rc = (len == 1) ? I2C_Write1(h, addr, cmd, d0)
                                : I2C_Write2(h, addr, cmd, d0, d1);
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

    printf("[%s] === Gamma 寫入結束,失敗 %d 筆 ===\n", panelName, failCount);
    return failCount;
}

/* ======================================================================
   單片流程 (不做 reset)
====================================================================== */
static int ProcessPanel(const Panel *p, const char *csvOverride)
{
    FT_HANDLE ftHandle = NULL;
    GammaSet  g;
    int       failCount;

    printf("\n──────────────────────────────────────────────\n");
    printf(" %s  (base=0x%08X)\n", p->name, (unsigned)p->locBase);
    printf("──────────────────────────────────────────────\n");

    if (ResolveCsv(p, csvOverride, &g) != 0)
        return 1;

    if (g_dryRun)
    {
        failCount = SendTable(NULL, 0, &g, p->name);
        GammaFree(&g);
        return failCount ? 1 : 0;
    }

    if (!p->present)
    {
        printf("[%s][錯誤] 裝置未連接,跳過\n", p->name);
        GammaFree(&g);
        return 1;
    }

    if (FT_OpenEx((PVOID)(uintptr_t)p->locA, FT_OPEN_BY_LOCATION,
                  &ftHandle) != FT_OK)
    {
        printf("[%s][錯誤] 無法開啟 I2C 裝置 loc=0x%08X\n",
               p->name, (unsigned)p->locA);
        GammaFree(&g);
        return 1;
    }

    if (FT4222_I2CMaster_Init(ftHandle, I2C_KBPS) != FT4222_OK)
    {
        printf("[%s][錯誤] I2C 初始化失敗\n", p->name);
        FT_Close(ftHandle);
        GammaFree(&g);
        return 1;
    }

    failCount = SendTable(ftHandle, PANEL_ADDR_7BIT, &g, p->name);

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    GammaFree(&g);

    if (failCount == 0)
        printf("[%s] Gamma 全部寫入成功。\n", p->name);
    else
        printf("[%s] 共有 %d 筆失敗。\n", p->name, failCount);

    return failCount ? 1 : 0;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    printf(
        "用法: sudo %s [選項]\n"
        "\n"
        "  --list            列出偵測到的 FT4222 與 panel 編號後離開\n"
        "  --all             全部 panel (依設定檔的 gamma= 或自動尋找檔名)\n"
        "  --panel <N>       指定第 N 片 (可重複)\n"
        "  --loc <0xNNNN>    直接指定 chip base (可重複)\n"
        "  --csv <path>      指定 CSV,套用到本次所有選中的 panel\n"
        "  --delay <ms>      每筆指令間隔,預設 20\n"
        "  --config <path>   設定檔路徑,預設 %s\n"
        "  --dry-run         只解析 CSV 並印出,不寫 I2C\n"
        "\n"
        "未指定 --csv 時,依序尋找:\n"
        "  設定檔的 gamma=  →  %s/gamma_<name>.csv  →  %s/gamma_0x<base>.csv\n"
        "\n"
        "離開碼為 bitmask:bit0=第0片失敗 ... 0 表示全部成功\n",
        prog, DEFAULT_CONFIG, DEFAULT_GAMMA_DIR, DEFAULT_GAMMA_DIR);
}

int main(int argc, char *argv[])
{
    bool  doList       = false;
    bool  selectAll    = true;
    bool  selected[MAX_PANELS];
    DWORD wantLoc[MAX_PANELS];
    int   wantLocCount = 0;
    const char *cfgPath = DEFAULT_CONFIG;
    const char *csvPath = NULL;
    bool  cfgExplicit  = false;
    int   result = 0, i;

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
            if (idx < 0 || idx >= MAX_PANELS)
            {
                printf("[錯誤] --panel %d 超出範圍\n", idx);
                return 0xFF;
            }
            selected[idx] = true;
            selectAll = false;
        }
        else if (strcmp(a, "--loc") == 0 && i + 1 < argc)
        {
            if (wantLocCount < MAX_PANELS)
                wantLoc[wantLocCount++] =
                    (DWORD)strtoul(argv[++i], NULL, 0) & 0xFFFFFFF0u;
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
        else if (strcmp(a, "--config") == 0 && i + 1 < argc)
        {
            cfgPath = argv[++i];
            cfgExplicit = true;
        }
        else
        {
            printf("[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    if (EnumerateChipsStable() <= 0)
        return 0xFF;

    ApplyConfig(cfgPath, cfgExplicit);

    if (doList)
    {
        ListPanels();
        return 0;
    }

    for (i = 0; i < wantLocCount; i++)
    {
        int j, hit = 0;
        for (j = 0; j < g_panelCount; j++)
        {
            if (g_panel[j].locBase == wantLoc[i])
            {
                selected[j] = true;
                hit = 1;
                break;
            }
        }
        if (!hit)
            printf("[警告] 找不到 base=0x%08X 的裝置\n", (unsigned)wantLoc[i]);
    }

    if (selectAll)
        for (i = 0; i < g_panelCount; i++)
            selected[i] = true;

    ListPanels();

    {
        int any = 0, chosen = 0;

        for (i = 0; i < g_panelCount; i++)
            if (selected[i]) chosen++;

        if (csvPath && chosen > 1)
            printf("[警告] --csv 會套用到 %d 片 panel,"
                   "各片 gamma 不同時請改用 --panel 逐片指定\n", chosen);

        for (i = 0; i < g_panelCount; i++)
        {
            if (!selected[i])
                continue;
            any = 1;
            if (ProcessPanel(&g_panel[i], csvPath) != 0)
                result |= (1 << i);
        }
        if (!any)
        {
            printf("[錯誤] 沒有選到任何 panel\n");
            return 0xFF;
        }
    }

    printf("\n==============================================\n");
    if (result == 0)
        printf("全部 Gamma 寫入成功。\n");
    else
    {
        printf("有 panel 失敗,bitmask = 0x%02X:", result);
        for (i = 0; i < g_panelCount; i++)
            if (result & (1 << i))
                printf(" %s", g_panel[i].name);
        printf("\n");
    }

    return result;
}