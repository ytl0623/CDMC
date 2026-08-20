/*
 * I2C_Read.c  —  FT4222 I2C Master 暫存器回讀工具
 *
 * 編譯：
 *   gcc -o I2C_Read I2C_Read.c \
        -L. \
        -lft4222 -lftd2xx \
        -lpthread -lrt -ldl \
        -Wl,-rpath,.
 *
 * 執行：
 *   sudo ./I2C_Read                  // 讀取內建的預設清單
 *   sudo ./I2C_Read 0x40 0x22        // 讀 page 0x40 的 0x22 一個 byte
 *   sudo ./I2C_Read 0x40 0x22 4      // 讀 page 0x40 從 0x22 起連續 4 bytes
 *   sudo ./I2C_Read 0x61 0x00 0x2A   // 讀 page 0x61 的 GOUT mapping 全部
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>

#include "ftd2xx.h"
#include "libft4222.h"

/* ------------------------------------------------------------------ */
/* I2C Master flag（對應 libft4222.h 的 I2C_MasterFlag）                */
/* ------------------------------------------------------------------ */
#define I2C_F_NONE            0x80
#define I2C_F_START           0x02
#define I2C_F_REPEATED_START  0x03
#define I2C_F_STOP            0x04
#define I2C_F_START_AND_STOP  0x06

/* 讀取模式：1 = Repeated START（標準做法）
 *           0 = Write(STOP) + Read(START)，部分 IC 不支援 Repeated START 時改用此模式 */
static int g_useRepeatedStart = 1;

/* 目標 IC 的 7-bit slave address（與你原程式一致） */
static uint8 g_slaveAddr = 0x40;

/* ------------------------------------------------------------------ */
/* 印出 I2C controller 狀態，方便除錯                                   */
/* ------------------------------------------------------------------ */
static void DumpI2CStatus(FT_HANDLE ftHandle, const char *tag)
{
    uint8 cs = 0;
    if (FT4222_I2CMaster_GetStatus(ftHandle, &cs) == FT4222_OK) {
        printf("    [I2C狀態] %s: 0x%02X %s%s%s%s\n", tag, cs,
               (cs & 0x20) ? "(BUS_BUSY) " : "",
               (cs & 0x10) ? "(ARB_LOST) " : "",
               (cs & 0x08) ? "(NACK) "     : "",
               (cs & 0x01) ? "(BUSY) "     : "");
    }
}

/* ------------------------------------------------------------------ */
/* 單一暫存器寫入（用來切 page，例如 0xFE = 0x40）                       */
/* ------------------------------------------------------------------ */
static int WriteI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 value)
{
    uint8  buf[2] = { addr, value };
    uint16 bytesTransferred = 0;

    FT4222_STATUS status =
        FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf)) {
        printf("[錯誤] 寫入失敗: addr=0x%02X, value=0x%02X, status=%d, 已傳輸=%d/%d\n",
               addr, value, status, bytesTransferred, (int)sizeof(buf));
        DumpI2CStatus(ftHandle, "write");
        return -1;
    }

    usleep(2000);
    return 0;
}

/* ------------------------------------------------------------------ */
/* 核心：回讀 N 個 byte
 *   流程：[START] slave+W, regAddr, [Repeated START] slave+R, data..., [STOP]
 *   回傳 0 = 成功, -1 = 失敗
 * ------------------------------------------------------------------ */
static int ReadI2CRegs(FT_HANDLE ftHandle, uint8 slaveAddr,
                       uint8 startAddr, uint8 *outBuf, uint16 length)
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
            printf("[錯誤] 送出暫存器位址失敗: addr=0x%02X, status=%d, 已傳輸=%d/1\n",
                   startAddr, status, xfer);
            DumpI2CStatus(ftHandle, "set addr");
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
            printf("[錯誤] 送出暫存器位址失敗(相容模式): addr=0x%02X, status=%d\n",
                   startAddr, status);
            DumpI2CStatus(ftHandle, "set addr");
            return -1;
        }
        usleep(1000);

        xfer = 0;
        status = FT4222_I2CMaster_Read(ftHandle, slaveAddr, outBuf, length, &xfer);
    }

    if (status != FT4222_OK || xfer != length) {
        printf("[錯誤] 回讀失敗: addr=0x%02X, status=%d, 已讀=%d/%d bytes\n",
               startAddr, status, xfer, length);
        DumpI2CStatus(ftHandle, "read");
        return -1;
    }

    usleep(1000);
    return 0;
}

/* 讀取單一暫存器（包一層方便呼叫） */
static int ReadI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 *outValue)
{
    return ReadI2CRegs(ftHandle, slaveAddr, addr, outValue, 1);
}

/* ------------------------------------------------------------------ */
/* 切換 page（0xFE）後讀取單一暫存器                                     */
/* ------------------------------------------------------------------ */
static int ReadPageReg(FT_HANDLE ftHandle, uint8 slaveAddr,
                       uint8 page, uint8 addr, uint8 *outValue)
{
    if (WriteI2CReg(ftHandle, slaveAddr, 0xFE, page) != 0) return -1;
    return ReadI2CReg(ftHandle, slaveAddr, addr, outValue);
}

/* ------------------------------------------------------------------ */
/* 切換 page 後連續 dump 一段暫存器，並排版輸出                          */
/* ------------------------------------------------------------------ */
static int DumpPageRange(FT_HANDLE ftHandle, uint8 slaveAddr,
                         uint8 page, uint8 startAddr, int count)
{
    int  i;
    int  fail = 0;
    uint8 value;

    if (count <= 0) return -1;
    if (startAddr + count > 0x100) count = 0x100 - startAddr;

    printf("\n===== Page 0x%02X : 0x%02X ~ 0x%02X (共 %d bytes) =====\n",
           page, startAddr, (uint8)(startAddr + count - 1), count);

    if (WriteI2CReg(ftHandle, slaveAddr, 0xFE, page) != 0) {
        printf("[錯誤] 切換 page 0x%02X 失敗，略過此區段\n", page);
        return count;
    }

    /* 逐 byte 讀取：面板 IC 多半不支援 auto-increment，逐一讀最保險 */
    for (i = 0; i < count; i++) {
        uint8 addr = (uint8)(startAddr + i);

        if (i % 8 == 0) printf("  0x%02X: ", addr);

        if (ReadI2CReg(ftHandle, slaveAddr, addr, &value) == 0) {
            printf("%02X ", value);
        } else {
            printf("-- ");
            fail++;
        }

        if (i % 8 == 7 || i == count - 1) printf("\n");
    }

    return fail;
}

/* ------------------------------------------------------------------ */
/* 預設回讀清單：對應你初始化程式中比較關鍵的設定                        */
/* ------------------------------------------------------------------ */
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

static int ReadDefaultList(FT_HANDLE ftHandle, uint8 slaveAddr)
{
    int  i;
    int  fail  = 0;
    int  total = (int)(sizeof(g_defaultList) / sizeof(g_defaultList[0]));
    uint8 lastPage = 0xFF;
    uint8 value;

    printf("\n===== 預設暫存器回讀清單 =====\n");
    printf("Page  Addr  Value  說明\n");
    printf("----  ----  -----  --------------------------------\n");

    for (i = 0; i < total; i++) {
        const RegItem *r = &g_defaultList[i];

        /* page 相同就不重複切換，加快速度 */
        if (r->page != lastPage) {
            if (WriteI2CReg(ftHandle, slaveAddr, 0xFE, r->page) != 0) {
                printf("0x%02X  0x%02X   ----  %s  (切 page 失敗)\n",
                       r->page, r->addr, r->desc);
                fail++;
                lastPage = 0xFF;
                continue;
            }
            lastPage = r->page;
        }

        if (ReadI2CReg(ftHandle, slaveAddr, r->addr, &value) == 0) {
            printf("0x%02X  0x%02X   0x%02X  %s\n", r->page, r->addr, value, r->desc);
        } else {
            printf("0x%02X  0x%02X   ----  %s  (讀取失敗)\n",
                   r->page, r->addr, r->desc);
            fail++;
        }
    }

    return fail;
}

/* ------------------------------------------------------------------ */
/* 可選：重現原程式的 GPIO Reset 動作（預設關閉，需要時改成 1）          */
/* ------------------------------------------------------------------ */
#define DO_GPIO_RESET 0

#if DO_GPIO_RESET
static void DoGpioReset(void)
{
    FT_HANDLE h = NULL;
    GPIO_Dir  dir[4] = { GPIO_OUTPUT, GPIO_OUTPUT, GPIO_OUTPUT, GPIO_OUTPUT };
    int i;

    if (FT_OpenEx("FT4222 B", FT_OPEN_BY_DESCRIPTION, &h) != FT_OK) {
        printf("[警告] 無法開啟 FT4222 B，略過 GPIO Reset\n");
        return;
    }

    FT4222_GPIO_Init(h, dir);
    FT4222_SetSuspendOut(h, false);
    FT4222_SetWakeUpInterrupt(h, false);

    for (i = 0; i < 2; i++) {
        FT4222_GPIO_Write(h, GPIO_PORT2, 1);
        usleep(500000);
        FT4222_GPIO_Write(h, GPIO_PORT2, 0);
        usleep(500000);
    }
    FT4222_GPIO_Write(h, GPIO_PORT2, 1);
    FT4222_GPIO_Write(h, GPIO_PORT3, 1);

    FT4222_UnInitialize(h);
    FT_Close(h);
}
#endif

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */
int main(int argc, char *argv[])
{
    FT_HANDLE     ftHandle = NULL;
    FT_STATUS     ftStatus;
    FT4222_STATUS ft4222Status;
    int           fail = 0;

    int   usePage  = 0;      /* 是否由命令列指定 page/addr */
    uint8 page     = 0x00;
    uint8 addr     = 0x00;
    int   count    = 1;

    if (argc >= 3) {
        page    = (uint8)strtol(argv[1], NULL, 0);
        addr    = (uint8)strtol(argv[2], NULL, 0);
        count   = (argc >= 4) ? (int)strtol(argv[3], NULL, 0) : 1;
        usePage = 1;
        if (count <= 0) count = 1;
    }

#if DO_GPIO_RESET
    DoGpioReset();
    usleep(100000);
#endif

    /* 1. 開啟裝置 */
    ftStatus = FT_Open(0, &ftHandle);
    if (ftStatus != FT_OK) {
        printf("無法打開設備，錯誤代碼: %d\n", (int)ftStatus);
        return -1;
    }

    /* 2. 初始化 I2C Master（100kbps Standard Mode，與寫入端一致） */
    ft4222Status = FT4222_I2CMaster_Init(ftHandle, 100);
    if (ft4222Status != FT4222_OK) {
        printf("I2C 初始化失敗: %d\n", ft4222Status);
        FT_Close(ftHandle);
        return -1;
    }

    /* 清乾淨 I2C 狀態機，避免上一次程式異常結束造成 bus 卡住 */
    FT4222_I2CMaster_Reset(ftHandle);
    usleep(10000);

    printf("Slave Address = 0x%02X, 讀取模式 = %s\n",
           g_slaveAddr, g_useRepeatedStart ? "Repeated START" : "Write+Read (相容模式)");

    /* 3. 執行回讀 */
    if (usePage) {
        fail = DumpPageRange(ftHandle, g_slaveAddr, page, addr, count);
    } else {
        fail = ReadDefaultList(ftHandle, g_slaveAddr);
    }

    if (fail == 0) {
        printf("\n全部回讀成功。\n");
    } else {
        printf("\n共有 %d 筆回讀失敗，請檢查上方錯誤訊息。\n", fail);
    }

    /* 4. 釋放資源 */
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    printf("操作完成，設備已關閉。\n");

    return (fail == 0) ? 0 : -1;
}