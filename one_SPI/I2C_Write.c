/*
gcc -o I2C_Write I2C_Write.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

sudo ./I2C_Write          // PBI
sudo ./I2C_Write fd       // User_Code
*/

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>

#include "ftd2xx.h"
#include "libft4222.h"

#include "RM69C00.h"

/* RM69C00.c 中的 Mode 定義在 main.h，這裡自行補上 */
typedef enum { PBI = 0, FD = 1 } Mode;

/* ---------------- 參數設定 ---------------- */
/* RM69C00.c 用的 0x80 是 8-bit 位址；FT4222 要 7-bit → 0x80 >> 1 = 0x40 */
#define PANEL_ADDR_7BIT     0x40
#define ROW_STRIDE          (CMDDATA_LENGTH_MAX + 1)   /* 每列 6 bytes */
#define WRITE_RETRY         5                          /* 與 RM69C00.c 相同 */
#define CMD_DELAY_US        20000                      /* 對應 HAL_Delay(20) */
#define TABLE_ROWS(t)       (sizeof(t) / sizeof((t)[0]))

/* ----------------------------------------------------------------------
   1 byte 資料寫入：對應 I2C_RandomWrite_1_Byte()
   回傳 0 = 成功, 1 = 失敗
---------------------------------------------------------------------- */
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

/* ----------------------------------------------------------------------
   2 bytes 資料寫入：對應 I2C_RandomWrite_2_Byte()
   例如 {2, 0x51, 0x0F, 0xFF}
---------------------------------------------------------------------- */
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

/* ----------------------------------------------------------------------
   讀表送指令：對應 RM6DC00_Initial_Code()
   table  : PBI_Initial_Table 或 User_Code
   rows   : 陣列列數（防止表格漏放 {0xFF,0,0} 時衝出邊界）
   回傳：仍然失敗（重試後）的筆數
---------------------------------------------------------------------- */
static int SendInitTable(FT_HANDLE ftHandle, uint8 slaveAddr,
                         const uint8_t (*table)[ROW_STRIDE], size_t rows,
                         const char *tableName)
{
    int failCount = 0;
    size_t i;

    printf("=== 開始寫入 %s (%zu 列) ===\n", tableName, rows);

    for (i = 0; i < rows; i++)
    {
        const uint8_t *row  = table[i];
        uint8_t        len  = row[0];
        uint8_t        cmd  = row[1];
        uint8_t        d0   = row[2];
        uint8_t        d1   = row[3];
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
            printf("[警告] 第 %zu 列 len=%u 不支援，已跳過\n", i, len);
            continue;
        }

        /* 失敗重試（與 RM69C00.c 相同，最多再試 5 次） */
        if (rc != 0)
        {
            for (retry = 0; retry < WRITE_RETRY; retry++)
            {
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
                if (len <= 1)
                    printf("[錯誤] 第 %zu 列寫入失敗: cmd=0x%02X, data=0x%02X\n",
                           i, cmd, d0);
                else
                    printf("[錯誤] 第 %zu 列寫入失敗: cmd=0x%02X, data=0x%02X 0x%02X\n",
                           i, cmd, d0, d1);
            }
            else
            {
                printf("[提示] 第 %zu 列 cmd=0x%02X 重試後成功\n", i, cmd);
            }
        }

        usleep(CMD_DELAY_US);            /* 每筆間隔，對應 HAL_Delay(20) */
    }

    printf("=== %s 寫入結束，失敗 %d 筆 ===\n", tableName, failCount);
    return failCount;
}

/* ----------------------------------------------------------------------
   依模式選表：對應 RM6DC00_Initial_Code() 的 switch(m)
---------------------------------------------------------------------- */
static int InitPanel(FT_HANDLE ftHandle, uint8 slaveAddr, Mode m)
{
    switch (m)
    {
    case PBI:
        return SendInitTable(ftHandle, slaveAddr,
                             PBI_Initial_Table, TABLE_ROWS(PBI_Initial_Table),
                             "PBI_Initial_Table");
    case FD:
        return SendInitTable(ftHandle, slaveAddr,
                             User_Code, TABLE_ROWS(User_Code),
                             "User_Code");
    default:
        printf("[錯誤] 未知模式\n");
        return -1;
    }
}

/* （選用）Gamma 表也可以用同一支函式送出 */
static int SendGammaTable(FT_HANDLE ftHandle, uint8 slaveAddr)
{
    return SendInitTable(ftHandle, slaveAddr,
                         (const uint8_t (*)[ROW_STRIDE])Gamma_Table,
                         TABLE_ROWS(Gamma_Table), "Gamma_Table");
}

/* ---------------------------------------------------------------------- */
static void PanelReset(FT_HANDLE ftHandle)
{
    GPIO_Dir gpioDir[4];
    int i;

    gpioDir[0] = GPIO_OUTPUT;
    gpioDir[1] = GPIO_OUTPUT;
    gpioDir[2] = GPIO_OUTPUT;
    gpioDir[3] = GPIO_OUTPUT;
    FT4222_GPIO_Init(ftHandle, gpioDir);

    FT4222_SetSuspendOut(ftHandle, false);       /* 啟用 GPIO2 */
    FT4222_SetWakeUpInterrupt(ftHandle, false);  /* 啟用 GPIO3 */

    for (i = 0; i < 2; i++)
    {
        printf("迴圈 %d: Pin 15 -> HIGH\n", i + 1);
        FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
        usleep(500000);

        printf("迴圈 %d: Pin 15 -> LOW\n", i + 1);
        FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 0);
        usleep(500000);
    }

    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1);
    usleep(120000);                              /* Reset 後等待 120ms */
}

int main(int argc, char *argv[])
{
    FT_HANDLE     ftHandle = NULL;
    FT_STATUS     ftStatus;
    FT4222_STATUS ft4222Status;
    uint8         slaveAddr = PANEL_ADDR_7BIT;
    Mode          mode = PBI;
    int           failCount;

    if (argc > 1 && (strcmp(argv[1], "fd") == 0 || strcmp(argv[1], "FD") == 0))
        mode = FD;

    /* ---------- 1. Reset（使用 FT4222 B 的 GPIO） ---------- */
    ftStatus = FT_OpenEx("FT4222 B", FT_OPEN_BY_DESCRIPTION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        printf("無法開啟 GPIO 裝置 (Error code: %d)\n", (int)ftStatus);
        return 1;
    }
    PanelReset(ftHandle);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    ftHandle = NULL;

    /* ---------- 2. 開啟 I2C Master ---------- */
    ftStatus = FT_Open(0, &ftHandle);
    if (ftStatus != FT_OK)
    {
        printf("無法打開設備，錯誤代碼: %d\n", (int)ftStatus);
        return -1;
    }

    ft4222Status = FT4222_I2CMaster_Init(ftHandle, 100);   /* 100 kbps */
    if (ft4222Status != FT4222_OK)
    {
        printf("I2C 初始化失敗: %d\n", ft4222Status);
        FT_Close(ftHandle);
        return -1;
    }

    /* ---------- 3. 讀表送指令 ---------- */
    failCount = InitPanel(ftHandle, slaveAddr, mode);

    /* 需要時再打開：
       failCount += SendGammaTable(ftHandle, slaveAddr);
    */

    if (failCount == 0)
        printf("全部指令寫入成功。\n");
    else
        printf("共有 %d 筆指令寫入失敗，請檢查上方錯誤訊息。\n", failCount);

    /* ---------- 4. 釋放資源 ---------- */
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    printf("操作完成，設備已關閉。\n");

    return (failCount == 0) ? 0 : -1;
}