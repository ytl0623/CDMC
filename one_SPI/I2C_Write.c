/*
 gcc -O2 -Wall -o I2C_Write I2C_Write.c \
      -L. \
      -lft4222 -lftd2xx \
      -lpthread -lrt -ldl \
      -Wl,-rpath,.

 *   sudo ./I2C_Write --list                 列出偵測到的 FT4222 與對應 panel 編號
 *   sudo ./I2C_Write --all                  兩片都燒 (PBI 模式)
 *   sudo ./I2C_Write --all fd               兩片都燒 (User_Code 模式)
 *   sudo ./I2C_Write --panel 0              只燒 PANEL0 (左上USB)
 *   sudo ./I2C_Write --panel 0 --panel 1    指定多片
 *   sudo ./I2C_Write --loc 0x1080           直接指定 chip base
 *   sudo ./I2C_Write                        無參數 = --all (相容舊行為)
 *
 * 其他選項:
 *   --no-reset        略過 PanelReset
 *   --no-gamma        略過 Gamma_Table
 *   --delay <ms>      每筆指令間隔 (預設 20)
 *   --config <path>   指定設定檔 (預設 /etc/cdmc/panels.conf)
 *
 * 離開碼:bitmask。bit0=PANEL0 失敗, bit1=PANEL1 失敗 ... 0 表示全部成功。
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

#include "RM69C00.h"

/* RM69C00.c 中的 Mode 定義在 main.h，這裡自行補上 */
typedef enum { PBI = 0, FD = 1 } Mode;

/* ---------------- 參數設定 ---------------- */
#define PANEL_ADDR_7BIT     0x40                       /* 0x80 >> 1 */
#define ROW_STRIDE          (CMDDATA_LENGTH_MAX + 1)   /* 每列 6 bytes */
#define WRITE_RETRY         5
#define I2C_KBPS            100
#define TABLE_ROWS(t)       (sizeof(t) / sizeof((t)[0]))

#define MAX_PANELS          8
#define DEFAULT_CONFIG      "/etc/cdmc/panels.conf"

/* Reset 時序。
 * LEGACY_RESET_SEQ = 1 : 保留原本 2 圈 500ms 的目視序列 (約 2 秒/片)
 * LEGACY_RESET_SEQ = 0 : 精簡版 (約 0.15 秒/片),兩片可省下約 4 秒
 */
#define LEGACY_RESET_SEQ    1
#define RESET_HIGH_US       10000
#define RESET_LOW_US        10000
#define RESET_WAIT_US       120000

#define WRITE_RETRY         5
#define ABORT_AFTER_FAILS   8

/* ---------------- 全域選項 ---------------- */
static int  g_cmdDelayUs = 20000;      /* 對應 HAL_Delay(20) */
static bool g_doReset    = true;
static bool g_doGamma    = false;

/* ---------------- Panel 對照表 ---------------- */
typedef struct {
    DWORD locBase;          /* locId & 0xFFFFFFF0 */
    DWORD locA, locB;       /* 兩個 interface 的完整 locId */
    bool  hasA, hasB;
    bool  present;
    char  name[32];
} Panel;

static Panel g_panel[MAX_PANELS];
static int   g_panelCount = 0;

/* ======================================================================
   裝置列舉:把 4 個 interface 收斂成 2 顆晶片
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
    DWORD n = 0;
    DWORD i;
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

    /* 依 locBase 由小到大排序,確保 PANEL 編號穩定 */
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

    /* 預設名稱與 present 判定 */
    {
        int a;
        for (a = 0; a < g_panelCount; a++)
        {
            g_panel[a].present = (g_panel[a].hasA && g_panel[a].hasB);
            if (g_panel[a].name[0] == '\0')
                snprintf(g_panel[a].name, sizeof(g_panel[a].name),
                         "PANEL%d", a);
        }
    }

    return g_panelCount;
}

/* ---------------- 列舉穩定化 ---------------- */
#define ENUM_SETTLE_MS      4000   /* 最多等多久 */
#define ENUM_STEP_MS         200   /* 重試間隔 */

/* 是否每一顆找到的晶片都湊齊 A + B */
static bool AllChipsComplete(void)
{
    int i;
    if (g_panelCount == 0)
        return false;
    for (i = 0; i < g_panelCount; i++)
        if (!g_panel[i].hasA || !g_panel[i].hasB)
            return false;
    return true;
}

/* 重複列舉直到所有晶片完整,或逾時 */
static int EnumerateChipsStable(void)
{
    int  waited = 0;
    int  n;
    bool warned = false;

    for (;;)
    {
        n = EnumerateChips();

        if (n > 0 && AllChipsComplete())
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
        printf("[警告] 等待 %d ms 後仍有晶片 interface 不完整,繼續嘗試\n",
               ENUM_SETTLE_MS);
    return n;
}

/* ======================================================================
   選用設定檔:固定 panel 編號與名稱,避免換 USB 孔就要改程式
   格式 (# 開頭為註解):
       panel0  loc=0x1080  name=LEFT
       panel1  loc=0x1090  name=RIGHT
====================================================================== */
static void ApplyConfig(const char *path, bool explicitPath)
{
    FILE *f = fopen(path, "r");
    char  line[256];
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
        char *locStr, *nameStr;
        DWORD base;
        int   i;

        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '#' || *p == '\0' || *p == '\n')
            continue;

        locStr  = strstr(p, "loc=");
        nameStr = strstr(p, "name=");
        if (!locStr)
            continue;

        base = (DWORD)strtoul(locStr + 4, NULL, 0) & 0xFFFFFFF0u;
        if (count >= MAX_PANELS)
            break;

        /* 從列舉結果中找出這顆晶片 */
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
            /* 設定檔有寫但目前沒插 → 保留位置,標記為不存在 */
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
        printf("  [%d] %-8s  base=0x%08X  A=0x%08X  B=0x%08X  %s\n",
               i, g_panel[i].name, (unsigned)g_panel[i].locBase,
               (unsigned)g_panel[i].locA, (unsigned)g_panel[i].locB,
               g_panel[i].present ? "OK" : "不完整/未連接");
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
    int    failCount = 0;
    int    consecFail = 0;  
    size_t i;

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

        if (rc != 0)
        {
            for (retry = 0; retry < WRITE_RETRY; retry++)
            {
                /* 失敗多半是 bus 卡住,重試前先重置控制器 */
                FT4222_I2CMaster_Reset(ftHandle);

                if (len <= 1)
                    rc = I2C_RandomWrite_1_Byte(ftHandle, slaveAddr, cmd, d0);
                else
                    rc = I2C_RandomWrite_2_Byte(ftHandle, slaveAddr, cmd, d0, d1);

                if (rc == 0)
                    break;
            }

            if (rc != 0)
            {
                failCount++;
                consecFail++;                       /* ← 新增 */

                if (len <= 1)
                    printf("[%s][錯誤] 第 %zu 列寫入失敗: cmd=0x%02X, data=0x%02X\n",
                           panelName, i, cmd, d0);
                else
                    printf("[%s][錯誤] 第 %zu 列寫入失敗: cmd=0x%02X, data=0x%02X 0x%02X\n",
                           panelName, i, cmd, d0, d1);

                /* ← 新增：連續失敗過多，判定此片沒接面板，不再浪費時間 */
                if (consecFail >= ABORT_AFTER_FAILS)
                {
                    printf("[%s][錯誤] 連續 %d 列失敗，判定面板未連接，"
                           "中止此片剩餘指令\n", panelName, consecFail);
                    failCount++;
                    break;
                }
            }
            else
            {
                consecFail = 0;                     /* ← 新增 */
                printf("[%s][提示] 第 %zu 列 cmd=0x%02X 重試後成功\n",
                       panelName, i, cmd);
            }
        }

        if (rc == 0)
            consecFail = 0;

        if (g_cmdDelayUs > 0)
            usleep(g_cmdDelayUs);
    }

    printf("[%s] === %s 寫入結束,失敗 %d 筆 ===\n",
           panelName, tableName, failCount);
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
    return true;
}

/* ======================================================================
   單片完整流程:reset → I2C init → gamma
   回傳 0 = 成功
====================================================================== */
static int ProcessPanel(const Panel *p, Mode mode)
{
    FT_HANDLE     ftHandle = NULL;
    FT_STATUS     ftStatus;
    FT4222_STATUS ft4222Status;
    int           failCount = 0;
    int           rc;

    printf("\n──────────────────────────────────────────────\n");
    printf(" %s  (base=0x%08X)  mode=%s\n",
           p->name, (unsigned)p->locBase, (mode == FD) ? "User_Code" : "PBI");
    printf("──────────────────────────────────────────────\n");

    if (!p->present)
    {
        printf("[%s][錯誤] 裝置未連接或 interface 不完整,跳過\n", p->name);
        return 1;
    }

    /* ---------- 1. Reset ---------- */
    if (g_doReset)
    {
        if (!PanelReset(p->locB, p->name))
            return 1;
    }
    else
    {
        printf("[%s] 略過 Reset\n", p->name);
    }

    /* ---------- 2. 開啟 I2C Master ---------- */
    ftStatus = FT_OpenEx((PVOID)(uintptr_t)p->locA, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        printf("[%s][錯誤] 無法開啟 I2C 裝置 loc=0x%08X (code=%d)\n",
               p->name, (unsigned)p->locA, (int)ftStatus);
        return 1;
    }

    ft4222Status = FT4222_I2CMaster_Init(ftHandle, I2C_KBPS);
    if (ft4222Status != FT4222_OK)
    {
        printf("[%s][錯誤] I2C 初始化失敗: %d\n", p->name, ft4222Status);
        FT_Close(ftHandle);
        return 1;
    }

    /* ---------- 3. 讀表送指令 ---------- */
    rc = InitPanel(ftHandle, PANEL_ADDR_7BIT, mode, p->name);
    if (rc < 0)
    {
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }
    failCount += rc;

    if (g_doGamma)
        failCount += SendGammaTable(ftHandle, PANEL_ADDR_7BIT, p->name);

    /* ---------- 4. 釋放資源 ---------- */
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);

    if (failCount == 0)
        printf("[%s] 全部指令寫入成功。\n", p->name);
    else
        printf("[%s] 共有 %d 筆指令寫入失敗。\n", p->name, failCount);

    return (failCount == 0) ? 0 : 1;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    printf(
        "用法: sudo %s [選項] [pbi|fd]\n"
        "\n"
        "  --list            列出偵測到的 FT4222 與 panel 編號後離開\n"
        "  --all             燒錄全部 panel (預設)\n"
        "  --panel <N>       只燒錄第 N 片 (可重複指定)\n"
        "  --loc <0xNNNN>    直接指定 chip base (可重複指定)\n"
        "  --no-reset        略過 PanelReset\n"
        "  --no-gamma        略過 Gamma_Table\n"
        "  --delay <ms>      每筆指令間隔,預設 20\n"
        "  --config <path>   設定檔路徑,預設 %s\n"
        "  pbi | fd          初始化表格模式,預設 pbi\n"
        "\n"
        "離開碼為 bitmask:bit0=第0片失敗, bit1=第1片失敗 ... 0 表示全部成功\n",
        prog, DEFAULT_CONFIG);
}

int main(int argc, char *argv[])
{
    Mode mode          = PBI;
    bool doList        = false;
    bool selectAll     = true;
    bool selected[MAX_PANELS];
    DWORD wantLoc[MAX_PANELS];
    int   wantLocCount = 0;
    const char *cfgPath = DEFAULT_CONFIG;
    bool  cfgExplicit  = false;
    int   result       = 0;
    int   i;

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
        else if (strcmp(a, "--list") == 0)
        {
            doList = true;
        }
        else if (strcmp(a, "--all") == 0)
        {
            selectAll = true;
        }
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
        else if (strcmp(a, "--no-reset") == 0)
        {
            g_doReset = false;
        }
        else if (strcmp(a, "--no-gamma") == 0)
        {
            g_doGamma = false;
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
        else if (strcasecmp(a, "fd") == 0)
        {
            mode = FD;
        }
        else if (strcasecmp(a, "pbi") == 0)
        {
            mode = PBI;
        }
        else
        {
            printf("[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    /* ---------- 列舉裝置 ---------- */
    if (EnumerateChipsStable() <= 0)
        return 0xFF;

    ApplyConfig(cfgPath, cfgExplicit);

    if (doList)
    {
        ListPanels();
        return 0;
    }

    /* ---------- 把 --loc 換算成 index ---------- */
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

    /* ---------- 逐片序列執行 ---------- */
    {
        int any = 0;
        for (i = 0; i < g_panelCount; i++)
        {
            if (!selected[i])
                continue;
            any = 1;
            if (ProcessPanel(&g_panel[i], mode) != 0)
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
        printf("全部 panel 初始化成功。\n");
    else
    {
        printf("有 panel 失敗,bitmask = 0x%02X:", result);
        for (i = 0; i < g_panelCount; i++)
            if (result & (1 << i))
                printf(" %s", g_panel[i].name);
        printf("\n");
    }
    printf("操作完成,設備已關閉。\n");

    return result;
}