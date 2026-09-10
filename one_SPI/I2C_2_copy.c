<<<<<<< HEAD



/*


gcc -o I2C_2 I2C_2_copy.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
	
	
sudo ./I2C_2

*/




#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <time.h>

#include "ftd2xx.h"
#include "libft4222.h"



#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>      // 用於計算時間
#include "ftd2xx.h"
#include "libft4222.h"



#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
// 引入 FTDI 相關頭文件
#include "ftd2xx.h"
#include "libft4222.h"

// ----------------------------------------------------------------------
// 單一暫存器寫入 (1 byte 資料)
//   - 內部檢查 status 與 bytesTransferred，失敗會印出 addr/value
//   - 回傳 0 = 成功, -1 = 失敗
// ----------------------------------------------------------------------
static int WriteI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 value)
{
    uint8 buf[2] = { addr, value };
    uint16 bytesTransferred = 0;

    FT4222_STATUS status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf)) {
        printf("[錯誤] 寫入失敗: addr=0x%02X, value=0x%02X, status=%d, 已傳輸=%d/%d bytes\n",
               addr, value, status, bytesTransferred, (int)sizeof(buf));
        return -1;
    }

    usleep(30000); // 每筆寫入間延遲 30ms，可依面板 IC spec 調整
    return 0;
}

// ----------------------------------------------------------------------
// 單一暫存器寫入 (2 bytes 資料，例如 {2,0x51,0x0F,0xFF} 這種情況)
// ----------------------------------------------------------------------
static int WriteI2CReg2(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 value0, uint8 value1)
{
    uint8 buf[3] = { addr, value0, value1 };
    uint16 bytesTransferred = 0;

    FT4222_STATUS status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf)) {
        printf("[錯誤] 寫入失敗: addr=0x%02X, value=0x%02X 0x%02X, status=%d, 已傳輸=%d/%d bytes\n",
               addr, value0, value1, status, bytesTransferred, (int)sizeof(buf));
        return -1;
    }

    usleep(1000);
    return 0;
}

// ----------------------------------------------------------------------
// 面板初始化序列：每一筆都直接呼叫 WriteI2CReg / WriteI2CReg2
// 回傳失敗筆數 (0 = 全部成功)
// ----------------------------------------------------------------------
static int InitPanel(FT_HANDLE ftHandle, uint8 slaveAddr)
{
    int failCount = 0;

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x42) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA0, 0x03) != 0); //dswap
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA1, 0x00) != 0); //  
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA2, 0x00) != 0); //                    
      
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA3, 0x22) != 0); // 8-bit/10-bit
        
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA4, 0x00) != 0); // SEL_BIST/ENG_BIST
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x00) != 0); // Enter display off!!


    // IC WRITE
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x9B) != 0);

    // 設定OVDD/OVSS Mode
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x80, 0xA0) != 0); // OVDD/OVSS MODE; 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x81, 0x06) != 0); // [2]OVDD_VTG_EN, [1]OVSS_VTG_EN, [0]OVDD_ON_EN
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x01) != 0); // OVSS VTG
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x88, 0x00) != 0); // OVDD VTG

    // FD模式設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x94) != 0); // set FD CMD after 29

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x4F) != 0); // FD ON //APD1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD7, 0x08) != 0); // SWIRE toggle mode
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD1, 0x40) != 0); // SWIRE wait time between pulse groups
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD2, 0x03) != 0); // SWIRE start
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD3, 0x22) != 0); // SWIRE duty high/low
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x11) != 0); // SWIRE mode enable
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD0, 0x05) != 0); // SWIRE output @ display on



    // Panel setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x40) != 0); // Panel setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x56, 0x00) != 0); // 00h:正掃(CRL=0); 02h:反掃(CRL=1)
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x64, 0x14) != 0); // GPO0 output Vsync
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x65, 0x15) != 0); // GPO1 output Hsync

    // Resolution設定 1036*660
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x04) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x0C) != 0); // 40C'h=1036RGB
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x94) != 0); // 294'h=660H

    // Vporch設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0); // VBP=47=2FH
//    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x2F) != 0); // VBP=47=2FH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x06, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x3C) != 0); // VFP=03
//    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x03) != 0); // VFP=03

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x0F) != 0); // Pre-DE=16H

    // Line time設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x15, 0x03) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x65) != 0); // T1A: 60Hz=23.05us / 120Hz=11.546us
  
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1F, 0x00) != 0); // PSELA=0,CLK=13.33ns


    // 解析度設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x1A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x39, 0x03) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3A, 0x32) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3B, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3F, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x40, 0x0C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x41, 0x04) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x42, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x43, 0x0C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x44, 0x04) != 0);






    // SD設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x49) != 0); // SD setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x02) != 0); // MUX3=02 Mux2=01

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x80, 0x00) != 0); // 設定哪些 SW 要開啟 EQ 功能
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x81, 0x0f) != 0); // 設定 SW Rising EQ 的時間
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x82, 0x04) != 0); // 設定 SW Rising EQ 的時間

    // SW序列
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0A, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x30) != 0);
     
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0D, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0E, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x10, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x11, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x13, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x14, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x17, 0x30) != 0);

    // SD timing
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x19, 0x40) != 0); // T1_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1A, 0x02) != 0); // TP_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1B, 0x0A) != 0); // Th_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1C, 0x0A) != 0); // Thsw_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1D, 0x19) != 0); // Tsw_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x0A) != 0); // Thsd_sd=Th_sd

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5B, 0x01) != 0); // Pre-charge To AVDD

    // SD設定 @ On/Off Frame
   // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5C, 0x02) != 0); // SD=GND at On1, SD=VGMP at On2
   // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5D, 0x22) != 0); // SD=VGMP at Off1/2

    // SD AP設定
  //  failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5E, 0x44) != 0); // AP=4

    // SD省電設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x69, 0x01) != 0); // SD save power

    // VGSP/VGMP inverse
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA7, 0x60) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7B, 0x08) != 0); // VINT1 EN=0
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7F, 0x08) != 0); // VINT2 EN=0
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x82, 0x88) != 0); // VINT3 EN=0
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x08) != 0); // VINT4 EN=0

    // GOUT映射   GOA Mapping
    // 00 keep high, 3B: keep low
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x61) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x11) != 0); // VSR_R1=Tiling5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0); // VSR_R2=Tiling4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x00) != 0); // VSR_R3=Tiling3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x00) != 0); // VSR_R2=Tiling2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x00) != 0); // VSR_R5=Tiling1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x06) != 0); // VSR_R6=CLK5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x06, 0x05) != 0); // VSR_R7=CLK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x03) != 0); // VSR_R8=CLK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x02) != 0); // VSR_R9=CLK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x09, 0x01) != 0); // VSR_R10=CLK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0A, 0x19) != 0); // VSR_R11=Scan_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x09) != 0); // VSR_R12=PWCK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0C, 0x0A) != 0); // VSR_R13=PWCK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0D, 0x0B) != 0); // VSR_R14=PWCK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0E, 0x0C) != 0); // VSR_R15=PWCK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0F, 0x0E) != 0); // VSR_R16=CLKB
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x10, 0x0D) != 0); // VSR_R17=CLKA
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x11, 0x23) != 0); // VSR_R18=EM_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x12, 0x00) != 0); // VSR_R19=VGH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x13, 0x00) != 0); // VSR_R20=VGH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x14, 0x00) != 0); // VSR_R21=VGH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x15, 0x11) != 0); // VSR_L1=Tiling5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x00) != 0); // VSR_L2=Tiling4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x17, 0x00) != 0); // VSR_L3=Tiling3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x18, 0x00) != 0); // VSR_L4=Tiling2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x19, 0x15) != 0); // VSR_L5=Tiling1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1A, 0x06) != 0); // VSR_L6=CLK5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1B, 0x05) != 0); // VSR_L7=CLK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1C, 0x03) != 0); // VSR_L8=CLK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1D, 0x02) != 0); // VSR_L9=CLK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1E, 0x01) != 0); // VSR_L10=CLK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1F, 0x19) != 0); // VSR_L11=Scan_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x09) != 0); // VSR_L12=PWCK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x21, 0x0A) != 0); // VSR_L13=PWCK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x0B) != 0); // VSR_L14=PWCK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x0C) != 0); // VSR_L15=PWCK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x0E) != 0); // VSR_L16=CLKB
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x0D) != 0); // VSR_L17=CLKA
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x26, 0x23) != 0); // VSR_L18=EM_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x27, 0x2F) != 0); // VSR_L19=Mux3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x2E) != 0); // VSR_L20=Mux2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0x2D) != 0); // VSR_L21=Mux1

    // GOA群組上电
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x61) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x07) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x91, 0x07) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0xF3) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x93, 0xF1) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x94, 0xF2) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x98, 0xF3) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x99, 0xF1) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9A, 0xF2) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x62) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x03) != 0); // VSR_WID_L[3:0] VSR_Period[3:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x06, 0x49) != 0); // VSR1_Oft2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x00) != 0); // VSR1_WID_D
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x09, 0x00) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0A, 0x3C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0D, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0E, 0x03) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x11, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x12, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x13, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x14, 0x00) != 0); // VSR2_Ofst1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x15, 0x12) != 0); // VSR_wid_L[3:0] VSR_Prid[3:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x17, 0xA4) != 0); // VSR_ofst2[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x18, 0x5C) != 0); // VSR2_WID_D[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1B, 0x2A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1C, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1D, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1E, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1F, 0x0D) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x0C) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x10) != 0); // VSR_ofst1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x26, 0x04) != 0); // VSR_wid_L[3:0] VSR3_Perd[3:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x27, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x10) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0xA4) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2A, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2B, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2C, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2D, 0x2A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2F, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x30, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x31, 0x03) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x32, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x33, 0x01) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x35, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x36, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x37, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x38, 0x0F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x39, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3A, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3B, 0x10) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3D, 0xA4) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x41, 0x20) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x42, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x44, 0x0E) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6C, 0xAC) != 0); // VST1=scan_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6D, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6E, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x70, 0x2A) != 0); // VST_ofst_1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x73, 0x00) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x75, 0x01) != 0); // VST_WID_L[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x78, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x79, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7A, 0x01) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7B, 0x49) != 0); // VST_ofst2[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7E, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7F, 0x01) != 0); // VST_WID_D[7:0]

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x85, 0x8C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x87, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x89, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8C, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8E, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x91, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x93, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x94, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x97, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x98, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9E, 0x8C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9F, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA0, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA3, 0x0B) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA6, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA9, 0x09) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAC, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAD, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAE, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAF, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB2, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB3, 0x01) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x67) != 0); // EM_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x83, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x84, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x85, 0x3C) != 0); // VSTE_Prid[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x04) != 0); // VSTE_Wid_L[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x87, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x88, 0x0F) != 0); // VSTE_ofst1[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x89, 0xA4) != 0); // VSTE_ofst2[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8A, 0xA5) != 0); // VSTE_wid_D

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x98) != 0); // GPO1 引出 Hsync
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xE0, 0x0A) != 0); // Hsync pulse width

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0xCA) != 0); // LVD
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x32) != 0); // Enable VCI/VDDI/AVDD LV detect
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x17) != 0); // Enable VGH/VGL LV detect
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xC3, 0x01) != 0); // SWIRE keep low @LVDS PHY ERR

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x9B) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x80, 0xA0) != 0); // OVDD/OVSS MODE
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x81, 0x06) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x01) != 0); // OVSS VTG
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x88, 0x00) != 0); // OVDD VTG

    // FD模式設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x94) != 0); // set FD CMD after 29

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x4F) != 0); // FD ON
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD7, 0x02) != 0); // SWIRE toggle mode
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD1, 0x00) != 0); // SWIRE wait time between pulse groups
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD2, 0x00) != 0); // SWIRE start
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD3, 0x00) != 0); // SWIRE duty high/low

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD0, 0x05) != 0); // SWIRE output @ display on
    
    // f電壓設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x9B) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x01) != 0);  // I2C_m1_en=1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x23) != 0); // I2C slave id1=0x23
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x06) != 0); // I2C vgl VTG command
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x1A) != 0); // Adjustment
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x28) != 0);  // Vgl VTG value
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x49, 0x02) != 0); // I2C vglr1 VTG command
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4D, 0x18) != 0); // Adjustment
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4E, 0x33) != 0); // VGL r1 VTG

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x67) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAC, 0x01) != 0); // VSTE_quant_dis
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAE, 0x00) != 0); // VSTE1_estv_en

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x72) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x34, 0x31) != 0); // ECKV_prd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x35, 0xFF) != 0); // ECKV_cnt_th
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB6, 0x02) != 0); // ESTV_2n_min
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB7, 0x14) != 0); // ESTV_1s_min

    // EM pulse setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x72) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x32, 0xCA) != 0); // EMC_prd_times

    // EM Vtotal
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x72) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x52, 0x02) != 0); // EMC_prd_dimm[13:8]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x53, 0xD0) != 0); // EMC_prd_dimm[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x54, 0x02) != 0); // EMC_prd_norm[13:8]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x55, 0xD0) != 0); // EMC_prd_norm[7:0]

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x67) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x83, 0xDA) != 0); // VSTE1 repeat
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8B, 0x80) != 0); // VSTE1 mode


    
    





    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x97) != 0); // PATTERN GEN setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x00) != 0); // Pattern gen Enable BIST=01/DP=00
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0); // Pattern select   BIST  Gray Level=1C
     
     
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x36, 0xFF) != 0); //Gray Level
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x37, 0xFF) != 0);  //Gray Level
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x38, 0xFF) != 0); //Gray Level
 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x4F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x11) != 0);
    
    //vgmp vgsp
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x53) != 0);
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x50, 0x00) != 0); // VGSP1/2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x51, 0x00) != 0); // VGSP1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x52, 0x00) != 0); // VGSP2
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x53, 0x00) != 0); // VGSP3/4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x54, 0x00) != 0); // VGSP3    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x55, 0x00) != 0); // VGSP4
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x56, 0x00) != 0); // VGSP5/6
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x58, 0x00) != 0); // VGSP5    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x59, 0x00) != 0); // VGSP6
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5A, 0x00) != 0); // VGSP7/8
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5B, 0x00) != 0); // VGSP7
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5C, 0x00) != 0); // VGSP8
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5D, 0X00) != 0); // VGSP9/10
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5E, 0x00) != 0); // VGSP9
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5F, 0x00) != 0); // VGSP10
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x60, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x61, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x62, 0x00) != 0); // 
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x63, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x64, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x65, 0x00) != 0); // 
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x66, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x68, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x69, 0x00) != 0); //
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6A, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6B, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6C, 0x00) != 0); //  
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6D, 0x00) != 0); //
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6E, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6F, 0x00) != 0); // 
  
         
    
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x53) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x88) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x21, 0xFF) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x26, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x27, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2A, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2B, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2D, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2F, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x30, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x40, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x41, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x42, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x43, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x44, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x45, 0x0F) != 0); // VGMP 
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x46, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x47, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x48, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x49, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4A, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4B, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4C, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4D, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4E, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x53) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x3F) != 0); //GAM_node_num
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x01) != 0); 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x18, 0xFF) != 0); //NODE24
   
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x50) != 0); 
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0);      
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x00) != 0);   
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x00) != 0);  
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8F, 0x0A) != 0);  //Node 23
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x91, 0x0A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x22) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x93, 0x0C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x94, 0x20) != 0);
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x95, 0x0f) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x96, 0xFF) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x97, 0x0F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x98, 0xFF) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x99, 0x0F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9A, 0xFF) != 0);
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x00) != 0);
    failCount += (WriteI2CReg2(ftHandle, slaveAddr, 0x51, 0x0F, 0xFF) != 0); // 2-byte 寫入
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0x00) != 0); // Enter display on
    

    return failCount;
}

int main()
{
    FT_HANDLE ftHandle = NULL;
    FT_STATUS ftStatus;
    FT4222_STATUS ft4222Status;

    // TODO: 確認實際 I2C 7-bit slave address（0x23 是寫入面板 IC 暫存器的內容值，
    // 代表 Power IC 的 I2C slave id，並非 FT4222 呼叫時要用的 slave address）
    uint8 slaveAddr = 0x40;






///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////
    
   
    // 開啟 FT4222 裝置
    ftStatus = FT_OpenEx("FT4222 B", FT_OPEN_BY_DESCRIPTION, &ftHandle);
    if (FT_OK != ftStatus)
    {
        printf("無法建立裝置清單 (Error code: %d)\n", (int)ftStatus);
        return 1;
    }
    // 設定 GPIO 方向
    GPIO_Dir gpioDir[4];
    gpioDir[0] = GPIO_OUTPUT;
    gpioDir[1] = GPIO_OUTPUT;
    gpioDir[2] = GPIO_OUTPUT;
    gpioDir[3] = GPIO_OUTPUT;
    FT4222_GPIO_Init(ftHandle, gpioDir);

    // 禁用 suspend out → 啟用 GPIO2
    FT4222_SetSuspendOut(ftHandle, false);
    // 禁用 wakeup interrupt → 啟用 GPIO3
    FT4222_SetWakeUpInterrupt(ftHandle, false);

    for (int i = 0; i < 2; i++) {
        printf("迴圈 %d: Pin 15 -> HIGH, Pin 16 -> LOW\n", i + 1);
        FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1); // Pin 15 高電位
        //FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 0); // Pin 16 低電位
        usleep(500000); // 延遲 0.5 秒

        printf("迴圈 %d: Pin 15 -> LOW,  Pin 16 -> HIGH\n", i + 1);
        FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 0); // Pin 15 低電位
        //FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1); // Pin 16 高電位
        usleep(500000); // 延遲 0.5 秒
    }
    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1);
    // 結束
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
///////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////


















    // 1. 打開設備
    ftStatus = FT_Open(0, &ftHandle);
    if (ftStatus != FT_OK) {
        printf("無法打開設備，錯誤代碼: %d\n", ftStatus);
        return -1;
    }

    // 2. 初始化 I2C Master 模式 (100kbps Standard Mode)
    ft4222Status = FT4222_I2CMaster_Init(ftHandle, 100);
    if (ft4222Status != FT4222_OK) {
        printf("I2C 初始化失敗: %d\n", ft4222Status);
        FT_Close(ftHandle);
        return -1;
    }

    // 3. 依序寫入所有暫存器
    int failCount = InitPanel(ftHandle, slaveAddr);
    if (failCount == 0) {
        printf("全部指令寫入成功。\n");
    } else {
        printf("共有 %d 筆指令寫入失敗，請檢查上方錯誤訊息。\n", failCount);
    }

    // 4. 釋放資源
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    printf("操作完成，設備已關閉。\n");

    return failCount == 0 ? 0 : -1;
}
=======



/*


gcc -o I2C_2 I2C_2_copy.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
	
	
sudo ./I2C_2

*/




#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <time.h>

#include "ftd2xx.h"
#include "libft4222.h"



#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>      // 用於計算時間
#include "ftd2xx.h"
#include "libft4222.h"



#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
// 引入 FTDI 相關頭文件
#include "ftd2xx.h"
#include "libft4222.h"

// ----------------------------------------------------------------------
// 單一暫存器寫入 (1 byte 資料)
//   - 內部檢查 status 與 bytesTransferred，失敗會印出 addr/value
//   - 回傳 0 = 成功, -1 = 失敗
// ----------------------------------------------------------------------
static int WriteI2CReg(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 value)
{
    uint8 buf[2] = { addr, value };
    uint16 bytesTransferred = 0;

    FT4222_STATUS status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf)) {
        printf("[錯誤] 寫入失敗: addr=0x%02X, value=0x%02X, status=%d, 已傳輸=%d/%d bytes\n",
               addr, value, status, bytesTransferred, (int)sizeof(buf));
        return -1;
    }

    usleep(30000); // 每筆寫入間延遲 30ms，可依面板 IC spec 調整
    return 0;
}

// ----------------------------------------------------------------------
// 單一暫存器寫入 (2 bytes 資料，例如 {2,0x51,0x0F,0xFF} 這種情況)
// ----------------------------------------------------------------------
static int WriteI2CReg2(FT_HANDLE ftHandle, uint8 slaveAddr, uint8 addr, uint8 value0, uint8 value1)
{
    uint8 buf[3] = { addr, value0, value1 };
    uint16 bytesTransferred = 0;

    FT4222_STATUS status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, buf, sizeof(buf), &bytesTransferred);

    if (status != FT4222_OK || bytesTransferred != sizeof(buf)) {
        printf("[錯誤] 寫入失敗: addr=0x%02X, value=0x%02X 0x%02X, status=%d, 已傳輸=%d/%d bytes\n",
               addr, value0, value1, status, bytesTransferred, (int)sizeof(buf));
        return -1;
    }

    usleep(1000);
    return 0;
}

// ----------------------------------------------------------------------
// 面板初始化序列：每一筆都直接呼叫 WriteI2CReg / WriteI2CReg2
// 回傳失敗筆數 (0 = 全部成功)
// ----------------------------------------------------------------------
static int InitPanel(FT_HANDLE ftHandle, uint8 slaveAddr)
{
    int failCount = 0;

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x42) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA0, 0x03) != 0); //dswap
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA1, 0x00) != 0); //  
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA2, 0x00) != 0); //                    
      
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA3, 0x22) != 0); // 8-bit/10-bit
        
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA4, 0x00) != 0); // SEL_BIST/ENG_BIST
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x00) != 0); // Enter display off!!


    // IC WRITE
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x9B) != 0);

    // 設定OVDD/OVSS Mode
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x80, 0xA0) != 0); // OVDD/OVSS MODE; 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x81, 0x06) != 0); // [2]OVDD_VTG_EN, [1]OVSS_VTG_EN, [0]OVDD_ON_EN
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x01) != 0); // OVSS VTG
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x88, 0x00) != 0); // OVDD VTG

    // FD模式設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x94) != 0); // set FD CMD after 29

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x4F) != 0); // FD ON //APD1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD7, 0x08) != 0); // SWIRE toggle mode
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD1, 0x40) != 0); // SWIRE wait time between pulse groups
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD2, 0x03) != 0); // SWIRE start
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD3, 0x22) != 0); // SWIRE duty high/low
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x11) != 0); // SWIRE mode enable
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD0, 0x05) != 0); // SWIRE output @ display on



    // Panel setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x40) != 0); // Panel setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x56, 0x00) != 0); // 00h:正掃(CRL=0); 02h:反掃(CRL=1)
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x64, 0x14) != 0); // GPO0 output Vsync
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x65, 0x15) != 0); // GPO1 output Hsync

    // Resolution設定 1036*660
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x04) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x0C) != 0); // 40C'h=1036RGB
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x94) != 0); // 294'h=660H

    // Vporch設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0); // VBP=47=2FH
//    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x2F) != 0); // VBP=47=2FH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x06, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x3C) != 0); // VFP=03
//    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x03) != 0); // VFP=03

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x0F) != 0); // Pre-DE=16H

    // Line time設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x15, 0x03) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x65) != 0); // T1A: 60Hz=23.05us / 120Hz=11.546us
  
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1F, 0x00) != 0); // PSELA=0,CLK=13.33ns


    // 解析度設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x1A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x39, 0x03) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3A, 0x32) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3B, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3F, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x40, 0x0C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x41, 0x04) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x42, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x43, 0x0C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x44, 0x04) != 0);






    // SD設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x49) != 0); // SD setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x02) != 0); // MUX3=02 Mux2=01

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x80, 0x00) != 0); // 設定哪些 SW 要開啟 EQ 功能
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x81, 0x0f) != 0); // 設定 SW Rising EQ 的時間
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x82, 0x04) != 0); // 設定 SW Rising EQ 的時間

    // SW序列
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0A, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x30) != 0);
     
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0D, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0E, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x10, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x11, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x13, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x14, 0x30) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x17, 0x30) != 0);

    // SD timing
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x19, 0x40) != 0); // T1_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1A, 0x02) != 0); // TP_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1B, 0x0A) != 0); // Th_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1C, 0x0A) != 0); // Thsw_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1D, 0x19) != 0); // Tsw_sd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x0A) != 0); // Thsd_sd=Th_sd

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5B, 0x01) != 0); // Pre-charge To AVDD

    // SD設定 @ On/Off Frame
   // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5C, 0x02) != 0); // SD=GND at On1, SD=VGMP at On2
   // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5D, 0x22) != 0); // SD=VGMP at Off1/2

    // SD AP設定
  //  failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5E, 0x44) != 0); // AP=4

    // SD省電設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x69, 0x01) != 0); // SD save power

    // VGSP/VGMP inverse
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA7, 0x60) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7B, 0x08) != 0); // VINT1 EN=0
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7F, 0x08) != 0); // VINT2 EN=0
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x82, 0x88) != 0); // VINT3 EN=0
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x08) != 0); // VINT4 EN=0

    // GOUT映射   GOA Mapping
    // 00 keep high, 3B: keep low
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x61) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x11) != 0); // VSR_R1=Tiling5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0); // VSR_R2=Tiling4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x00) != 0); // VSR_R3=Tiling3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x00) != 0); // VSR_R2=Tiling2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x00) != 0); // VSR_R5=Tiling1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x06) != 0); // VSR_R6=CLK5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x06, 0x05) != 0); // VSR_R7=CLK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x03) != 0); // VSR_R8=CLK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x02) != 0); // VSR_R9=CLK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x09, 0x01) != 0); // VSR_R10=CLK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0A, 0x19) != 0); // VSR_R11=Scan_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x09) != 0); // VSR_R12=PWCK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0C, 0x0A) != 0); // VSR_R13=PWCK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0D, 0x0B) != 0); // VSR_R14=PWCK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0E, 0x0C) != 0); // VSR_R15=PWCK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0F, 0x0E) != 0); // VSR_R16=CLKB
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x10, 0x0D) != 0); // VSR_R17=CLKA
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x11, 0x23) != 0); // VSR_R18=EM_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x12, 0x00) != 0); // VSR_R19=VGH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x13, 0x00) != 0); // VSR_R20=VGH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x14, 0x00) != 0); // VSR_R21=VGH
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x15, 0x11) != 0); // VSR_L1=Tiling5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x00) != 0); // VSR_L2=Tiling4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x17, 0x00) != 0); // VSR_L3=Tiling3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x18, 0x00) != 0); // VSR_L4=Tiling2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x19, 0x15) != 0); // VSR_L5=Tiling1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1A, 0x06) != 0); // VSR_L6=CLK5
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1B, 0x05) != 0); // VSR_L7=CLK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1C, 0x03) != 0); // VSR_L8=CLK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1D, 0x02) != 0); // VSR_L9=CLK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1E, 0x01) != 0); // VSR_L10=CLK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1F, 0x19) != 0); // VSR_L11=Scan_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x09) != 0); // VSR_L12=PWCK1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x21, 0x0A) != 0); // VSR_L13=PWCK2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x0B) != 0); // VSR_L14=PWCK3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x0C) != 0); // VSR_L15=PWCK4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x0E) != 0); // VSR_L16=CLKB
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x0D) != 0); // VSR_L17=CLKA
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x26, 0x23) != 0); // VSR_L18=EM_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x27, 0x2F) != 0); // VSR_L19=Mux3
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x2E) != 0); // VSR_L20=Mux2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0x2D) != 0); // VSR_L21=Mux1

    // GOA群組上电
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x61) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x07) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x91, 0x07) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0xF3) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x93, 0xF1) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x94, 0xF2) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x98, 0xF3) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x99, 0xF1) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9A, 0xF2) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x62) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x03) != 0); // VSR_WID_L[3:0] VSR_Period[3:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x06, 0x49) != 0); // VSR1_Oft2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x07, 0x00) != 0); // VSR1_WID_D
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x08, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x09, 0x00) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0A, 0x3C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0B, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0D, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x0E, 0x03) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x11, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x12, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x13, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x14, 0x00) != 0); // VSR2_Ofst1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x15, 0x12) != 0); // VSR_wid_L[3:0] VSR_Prid[3:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x16, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x17, 0xA4) != 0); // VSR_ofst2[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x18, 0x5C) != 0); // VSR2_WID_D[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1B, 0x2A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1C, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1D, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1E, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x1F, 0x0D) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x0C) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x10) != 0); // VSR_ofst1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x26, 0x04) != 0); // VSR_wid_L[3:0] VSR3_Perd[3:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x27, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x10) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0xA4) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2A, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2B, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2C, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2D, 0x2A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2F, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x30, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x31, 0x03) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x32, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x33, 0x01) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x35, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x36, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x37, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x38, 0x0F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x39, 0x02) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3A, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3B, 0x10) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x3D, 0xA4) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x41, 0x20) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x42, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x44, 0x0E) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6C, 0xAC) != 0); // VST1=scan_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6D, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6E, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x70, 0x2A) != 0); // VST_ofst_1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x73, 0x00) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x75, 0x01) != 0); // VST_WID_L[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x78, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x79, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7A, 0x01) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7B, 0x49) != 0); // VST_ofst2[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7E, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x7F, 0x01) != 0); // VST_WID_D[7:0]

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x85, 0x8C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x87, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x89, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8C, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8E, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x91, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x93, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x94, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x97, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x98, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9E, 0x8C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9F, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA0, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA3, 0x0B) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA6, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA9, 0x09) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAC, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAD, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAE, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAF, 0x01) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB2, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB3, 0x01) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x67) != 0); // EM_STV
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x83, 0xCC) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x84, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x85, 0x3C) != 0); // VSTE_Prid[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x04) != 0); // VSTE_Wid_L[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x87, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x88, 0x0F) != 0); // VSTE_ofst1[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x89, 0xA4) != 0); // VSTE_ofst2[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8A, 0xA5) != 0); // VSTE_wid_D

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x98) != 0); // GPO1 引出 Hsync
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xE0, 0x0A) != 0); // Hsync pulse width

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0xCA) != 0); // LVD
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x32) != 0); // Enable VCI/VDDI/AVDD LV detect
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x17) != 0); // Enable VGH/VGL LV detect
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xC3, 0x01) != 0); // SWIRE keep low @LVDS PHY ERR

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x9B) != 0);

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x80, 0xA0) != 0); // OVDD/OVSS MODE
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x81, 0x06) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x86, 0x01) != 0); // OVSS VTG
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x88, 0x00) != 0); // OVDD VTG

    // FD模式設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x94) != 0); // set FD CMD after 29

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x4F) != 0); // FD ON
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD7, 0x02) != 0); // SWIRE toggle mode
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD1, 0x00) != 0); // SWIRE wait time between pulse groups
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD2, 0x00) != 0); // SWIRE start
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD3, 0x00) != 0); // SWIRE duty high/low

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xD0, 0x05) != 0); // SWIRE output @ display on
    
    // f電壓設定
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x9B) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x01) != 0);  // I2C_m1_en=1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x23) != 0); // I2C slave id1=0x23
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x06) != 0); // I2C vgl VTG command
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x1A) != 0); // Adjustment
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x28) != 0);  // Vgl VTG value
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x49, 0x02) != 0); // I2C vglr1 VTG command
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4D, 0x18) != 0); // Adjustment
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4E, 0x33) != 0); // VGL r1 VTG

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x67) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAC, 0x01) != 0); // VSTE_quant_dis
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xAE, 0x00) != 0); // VSTE1_estv_en

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x72) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x34, 0x31) != 0); // ECKV_prd
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x35, 0xFF) != 0); // ECKV_cnt_th
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB6, 0x02) != 0); // ESTV_2n_min
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xB7, 0x14) != 0); // ESTV_1s_min

    // EM pulse setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x72) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x32, 0xCA) != 0); // EMC_prd_times

    // EM Vtotal
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x72) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x52, 0x02) != 0); // EMC_prd_dimm[13:8]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x53, 0xD0) != 0); // EMC_prd_dimm[7:0]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x54, 0x02) != 0); // EMC_prd_norm[13:8]
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x55, 0xD0) != 0); // EMC_prd_norm[7:0]

    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x67) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x83, 0xDA) != 0); // VSTE1 repeat
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8B, 0x80) != 0); // VSTE1 mode


    
    





    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x97) != 0); // PATTERN GEN setting
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x00) != 0); // Pattern gen Enable BIST=01/DP=00
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0); // Pattern select   BIST  Gray Level=1C
     
     
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x36, 0xFF) != 0); //Gray Level
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x37, 0xFF) != 0);  //Gray Level
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x38, 0xFF) != 0); //Gray Level
 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x4F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x11) != 0);
    
    //vgmp vgsp
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x53) != 0);
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x50, 0x00) != 0); // VGSP1/2
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x51, 0x00) != 0); // VGSP1
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x52, 0x00) != 0); // VGSP2
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x53, 0x00) != 0); // VGSP3/4
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x54, 0x00) != 0); // VGSP3    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x55, 0x00) != 0); // VGSP4
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x56, 0x00) != 0); // VGSP5/6
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x58, 0x00) != 0); // VGSP5    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x59, 0x00) != 0); // VGSP6
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5A, 0x00) != 0); // VGSP7/8
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5B, 0x00) != 0); // VGSP7
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5C, 0x00) != 0); // VGSP8
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5D, 0X00) != 0); // VGSP9/10
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5E, 0x00) != 0); // VGSP9
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x5F, 0x00) != 0); // VGSP10
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x60, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x61, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x62, 0x00) != 0); // 
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x63, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x64, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x65, 0x00) != 0); // 
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x66, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x68, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x69, 0x00) != 0); //
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6A, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6B, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6C, 0x00) != 0); //  
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6D, 0x00) != 0); //
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6E, 0x00) != 0); // 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x6F, 0x00) != 0); // 
  
         
    
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x53) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x20, 0x88) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x21, 0xFF) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x22, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x23, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x24, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x25, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x26, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x27, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x28, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2A, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2B, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2D, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x2F, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x30, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x40, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x41, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x42, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x43, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x44, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x45, 0x0F) != 0); // VGMP 
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x46, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x47, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x48, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x49, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4A, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4B, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4C, 0x00) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4D, 0x0F) != 0); // VGMP
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x4E, 0x0F) != 0); // VGMP
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x53) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x3F) != 0); //GAM_node_num
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x01) != 0); 
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x18, 0xFF) != 0); //NODE24
   
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x50) != 0); 
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x00, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x01, 0x00) != 0);      
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x02, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x03, 0x00) != 0);   
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x04, 0x00) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x05, 0x00) != 0);  
    
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x8F, 0x0A) != 0);  //Node 23
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x90, 0x12) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x91, 0x0A) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x92, 0x22) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x93, 0x0C) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x94, 0x20) != 0);
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x95, 0x0f) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x96, 0xFF) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x97, 0x0F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x98, 0xFF) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x99, 0x0F) != 0);
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x9A, 0xFF) != 0);
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x00) != 0);
    failCount += (WriteI2CReg2(ftHandle, slaveAddr, 0x51, 0x0F, 0xFF) != 0); // 2-byte 寫入
    
    failCount += (WriteI2CReg(ftHandle, slaveAddr, 0x29, 0x00) != 0); // Enter display on
    

    return failCount;
}

int main()
{
    FT_HANDLE ftHandle = NULL;
    FT_STATUS ftStatus;
    FT4222_STATUS ft4222Status;

    // TODO: 確認實際 I2C 7-bit slave address（0x23 是寫入面板 IC 暫存器的內容值，
    // 代表 Power IC 的 I2C slave id，並非 FT4222 呼叫時要用的 slave address）
    uint8 slaveAddr = 0x40;






///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////
    
   
    // 開啟 FT4222 裝置
    ftStatus = FT_OpenEx("FT4222 B", FT_OPEN_BY_DESCRIPTION, &ftHandle);
    if (FT_OK != ftStatus)
    {
        printf("無法建立裝置清單 (Error code: %d)\n", (int)ftStatus);
        return 1;
    }
    // 設定 GPIO 方向
    GPIO_Dir gpioDir[4];
    gpioDir[0] = GPIO_OUTPUT;
    gpioDir[1] = GPIO_OUTPUT;
    gpioDir[2] = GPIO_OUTPUT;
    gpioDir[3] = GPIO_OUTPUT;
    FT4222_GPIO_Init(ftHandle, gpioDir);

    // 禁用 suspend out → 啟用 GPIO2
    FT4222_SetSuspendOut(ftHandle, false);
    // 禁用 wakeup interrupt → 啟用 GPIO3
    FT4222_SetWakeUpInterrupt(ftHandle, false);

    for (int i = 0; i < 2; i++) {
        printf("迴圈 %d: Pin 15 -> HIGH, Pin 16 -> LOW\n", i + 1);
        FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1); // Pin 15 高電位
        //FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 0); // Pin 16 低電位
        usleep(500000); // 延遲 0.5 秒

        printf("迴圈 %d: Pin 15 -> LOW,  Pin 16 -> HIGH\n", i + 1);
        FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 0); // Pin 15 低電位
        //FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1); // Pin 16 高電位
        usleep(500000); // 延遲 0.5 秒
    }
    FT4222_GPIO_Write(ftHandle, GPIO_PORT2, 1);
    FT4222_GPIO_Write(ftHandle, GPIO_PORT3, 1);
    // 結束
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
///////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////


















    // 1. 打開設備
    ftStatus = FT_Open(0, &ftHandle);
    if (ftStatus != FT_OK) {
        printf("無法打開設備，錯誤代碼: %d\n", ftStatus);
        return -1;
    }

    // 2. 初始化 I2C Master 模式 (100kbps Standard Mode)
    ft4222Status = FT4222_I2CMaster_Init(ftHandle, 100);
    if (ft4222Status != FT4222_OK) {
        printf("I2C 初始化失敗: %d\n", ft4222Status);
        FT_Close(ftHandle);
        return -1;
    }

    // 3. 依序寫入所有暫存器
    int failCount = InitPanel(ftHandle, slaveAddr);
    if (failCount == 0) {
        printf("全部指令寫入成功。\n");
    } else {
        printf("共有 %d 筆指令寫入失敗，請檢查上方錯誤訊息。\n", failCount);
    }

    // 4. 釋放資源
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    printf("操作完成，設備已關閉。\n");

    return failCount == 0 ? 0 : -1;
}
>>>>>>> USA
