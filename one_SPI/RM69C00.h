/*

* RM69C00.h

*

*  Created on: 2026年6月30日  HW BIST OK

*      Author: ChienweiLai

*/

 

#ifndef SRC_RM69C00_H_

#define SRC_RM69C00_H_

#define CMDDATA_LENGTH_MAX 5

#include "stdint.h"

 

//#include "main.h"

 

const uint8_t PBI_Initial_Table[][CMDDATA_LENGTH_MAX+1] =

{

    // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xFE, 0x42) != 0);
    // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA0, 0x03) != 0); // dswap
    // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA1, 0x00) != 0); //  
    // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA2, 0x00) != 0); //                    
    // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA3, 0x22) != 0); // 8-bit/10-bit
    // failCount += (WriteI2CReg(ftHandle, slaveAddr, 0xA4, 0x00) != 0); // SEL_BIST/ENG_BIST

	{1,0xFE, 0x42},
	{1,0xA0, 0x03},
	{1,0xA1, 0x00},
	{1,0xA2, 0x00},
	{1,0xA3, 0x22},
	{1,0xA4, 0x00},


 

                {1,0xFE, 0x00},

                // {1,0x2d, 0x01}, // Enter display off
                {1,0x28, 0x00}, // Enter display off

 

//                     // IC WRITE

//                     {1,0xFE, 0x9B},

//

//                     // 設定OVDD/OVSS Mode

//                     {1,0x80, 0xA0}, // OVDD/OVSS MODE; 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2

//                     {1,0x81, 0x06}, // [2]OVDD_VTG_EN, [1]OVSS_VTG_EN, [0]OVDD_ON_EN

//                     {1,0x86, 0x01}, // OVSS VTG

//                     {1,0x88, 0x00}, // OVDD VTG

//

//                     // FD模式設定

//                     {1,0x90, 0x94}, // set FD CMD after 29 (細節指令備註)

//                     //[2:1] FD MODE(APD1); 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2

//                     //[0]   FD CMD EN;

//                     {1,0x92, 0x4F}, // FD ON //APD1

//                     {1,0xD7, 0x08}, // SWIRE toggle mode

//     //

//                     {1,0xD1, 0x40}, // SWIRE wait time between pulse groups (delay first 1 pulse)

//                     {1,0xD2, 0x03}, // SWIRE start

//                     {1,0xD3, 0x22}, // SWIRE duty high/low

//                     {1,0x00, 0x11}, // SWIRE mode enable

//                     {1,0xD0, 0x05}, // SWIRE output @ display on

//

//                     //                // POWER IC電壓設定

//                                        {1,0xFE, 0x9B},

//                                        {1,0x00, 0x01}, // I2C_m1_en=1

//                                        {1,0x01, 0x23}, // I2C slave id1=0x23

//                     //

//

//                                        {1,0x15, 0x15}, // I2C address adjustment

//                                        {1,0x16, 0x20}, // I2C VTG value

//                                        {1,0x11, 0x02}, // I2C avdd VTG command

//                                        {1,0x15, 0x07}, // I2C address adjustment

//                                        {1,0x16, 0x00}, // I2C VTG value

//                                        {1,0x11, 0x02}, // I2C avdd VTG command

//

//

////

////

////                                     {1,0x35, 0x17}, // Adjustment

////                                     {1,0x36, 0x65}, // VGH r1 VTG

////                                     {1,0x31, 0x02}, // I2C vghr1 VTG command

////

////                                     {1,0x45, 0x07}, // I2C vghr2 VTG command

////                                     {1,0x46, 0x06}, // Adjustment

////                                     {1,0x41, 0x02}, // VGH r2 VTG

////                  //

////

////                                     {1,0x55, 0x1A}, // Adjustment

////                                     {1,0x56, 0x28}, // VGL r2 VTG

////                                     {1,0x51, 0x02}, // I2C vglr2 VTG command

//

//

//                                        {1,0xD2, 0x01},

 

 

                {1,0xFE, 0x00},

                //{1,0x2d, 0x01}, // Enter display off

                {1,0x28, 0x00}, // Enter display off

                  // Panel setting

                {1,0xFE, 0x40}, // Panel setting

                {1,0x56, 0x00}, // [56]-00 //00h:正掃(CRL=0); 02h:反掃(CRL=1)

                {1,0x64, 0x14},  ///GPO0 output Vsync :GPO0 引出 Vsync

                {1,0x65, 0x15},  ///GPO1 output Hsync  :GPO1 引出 Hsync

 

 

 

                  // Resolution設定 1036*660

                  {1,0x22, 0x04},

                  {1,0x23, 0x0C}, //40C'h=1036RGB

                  {1,0x24, 0x02},

                  {1,0x25, 0x94}, //294'h=660H

 

                  // Vporch設定

                  {1,0x00, 0x00},

                  {1,0x01, 0x0d}, //VBP=13 0x0D

                  {1,0x06, 0x00},

                  {1,0x07, 0x00},

                  {1,0x08, 0x2f}, //VFP=47  0x2F

 

                  {1,0x86, 0x16}, // Pre-DE=16H

 

                  // Line time設定

                  {1,0x15, 0x03},

                  {1,0x16, 0x64},

                   //T1A=6C5'h=1733'd, 1733x13.333=23.05us(60Hz)  T1A=368'h=866'd, 868x13.333=11.546us(120Hz)  //365

                  {1,0x1F, 0x00}, //PSELA=0,CLK=13.33ns

 

 

 

                  // SD設定

              {1,0xFE, 0x49}, // SD setting

                  {1,0x00, 0x02}, // MUX3=02  Mux2=01

                  {1,0x80, 0x00},// 8049h 設定哪些 SW 要開啟 EQ 功能  --sw6 sw5 sw4 sw3 sw2 sw1 =3F

                  {1,0x81, 0x0f}, //8149h 設定 SW Rising EQ 的時間

                  {1,0x82, 0x04},//8249h 設定 SW Rising EQ 的時間

//

//               // SW序列

                  {1,0x01, 0x12},

                  {1,0x02, 0x30},

                  {1,0x04, 0x12},

                  {1,0x05, 0x30},

                  {1,0x07, 0x12},

                  {1,0x08, 0x30},

                  {1,0x0A, 0x12},

                  {1,0x0B, 0x30},

                  {1,0x0D, 0x12},

                  {1,0x0E, 0x30},

                  {1,0x10, 0x12},

                  {1,0x11, 0x30},

                  {1,0x13, 0x12},

                  {1,0x14, 0x30},

                  {1,0x16, 0x12},

                  {1,0x17, 0x30},

//

 

 

 

 

//               //*TEST*//

//               {1,0x01, 0x23},

//               {1,0x02, 0x10},

//               {1,0x04, 0x23},

//               {1,0x05, 0x10},

//               {1,0x07, 0x23},

//               {1,0x08, 0x10},

//               {1,0x0A, 0x23},

//               {1,0x0B, 0x10},

//

//

//

//               {1,0x0D, 0x12},

//               {1,0x0E, 0x30},

//               {1,0x10, 0x12},

//               {1,0x11, 0x30},

//               {1,0x13, 0x12},

//               {1,0x14, 0x30},

//               {1,0x16, 0x12},

//               {1,0x17, 0x30},

 

//               {1,0x0D, 0x23},

//               {1,0x0E, 0x10},

//               {1,0x10, 0x23},

//               {1,0x11, 0x10},

//

//               {1,0x13, 0x23},

//               {1,0x14, 0x10},

//               {1,0x16, 0x23},

//               {1,0x17, 0x10},

 

 

 

                  // SD timing

                  {1,0x19, 0x40}, // T1_sd // Delay 27.75u

                  {1,0x1A, 0x1C}, // TP_sd // pre-charge 1.5u

                  //{1,0x1A, 0x02}, // TP_sd // pre-charge 1.5u

                  {1,0x1B, 0x0A}, // Th_sd

                  {1,0x1C, 0x0A}, // Thsw_sd//non-overlap 0.5us

                  {1,0x1D, 0x19}, // Tsw_sd //width of mux 1.33us

                  {1,0x22, 0x0A}, // Thsd_sd=Th_sd

 

                  {1,0x5B, 0x02}, // Pre-charge To       AVDD

                  //5B49h=00h, Pre-charge to GND

                  //5B49h=01h, Pre-charge to AVDD

                  //5B49h=02h, Pre-charge to VGMP

                  //5B49h=03h, Pre-charge to VGSP

                // {1,0x5B, 0x01},

 

 

                  // SD設定 @ On/Off Frame

                  {1,0x5C, 0x02}, // SD=GND at On1, SD=VGMP at On2

                  {1,0x5D, 0x22}, // SD=VGMP at Off1/2

 

                  // SD AP設定

                  {1,0x5E, 0x44}, // AP=4

 

                  // SD省電設定

                  {1,0x69, 0x01}, // SD save power

 

                  //VGSP/VGMP inverse

                  {1,0xA7, 0x60},

///*VINT3    VP*/

                  {1,0xFE, 0xD7},

                  {1,0x82, 0x88},

                  {1,0x90, 0x00},

                  {1,0x91, 0x08},

                // {1,0x91, 0x6C},

                  // 解析度設定

                        { 1,0xFE, 0x1A }, // H Resolution

                        { 1,0x39, 0x03 }, // SD_COF_en=1, SD_MAPCASE=1, SD_1ST_p=1

                        { 1,0x3A, 0x32 },

                        { 1,0x3B, 0x02 }, // SD shift 562 pixel

//

//                     { 1,0x3A, 0x00 },

//                     { 1,0x3B, 0x00 }, // SD shift 562 pixel

 

//                     { 1,0x3F, 0x01 },

//                     { 1,0x40, 0x0c },

//                     { 1,0x41, 0x04 },

//                     { 1,0x42, 0x01 },

//                     { 1,0x43, 0x0c },

//                     { 1,0x44, 0x04 }, // S805 start*/

 

                // {1,0x91, 0x08}, //0.5V

                // {1,0x91, 0x08},

 

                  // GOUT映射   GOA Mapping

                  //00 keep high, 3B: keep low

                  {1,0xFE, 0x61},

 

                  {1,0x00, 0x11}, // VSR_R1=Tiling5

                  {1,0x01, 0x00}, // VSR_R2=Tiling4

                  {1,0x02, 0x00}, // VSR_R3=Tiling3

                  {1,0x03, 0x00}, // VSR_R2=Tiling2

                  {1,0x04, 0x00}, // VSR_R5=Tiling1

                  {1,0x05, 0x06}, // VSR_R6=CLK5

                  {1,0x06, 0x05}, // VSR_R7=CLK4

                  {1,0x07, 0x03}, // VSR_R8=CLK3

                  {1,0x08, 0x02}, // VSR_R9=CLK2

                  {1,0x09, 0x01}, // VSR_R10=CLK1

                  {1,0x0A, 0x19}, // VSR_R11=Scan_STV

                  {1,0x0B, 0x09}, // VSR_R12=PWCK1

                  {1,0x0C, 0x0A}, // VSR_R13=PWCK2

                  {1,0x0D, 0x0B}, // VSR_R14=PWCK3

                  {1,0x0E, 0x0C}, // VSR_R15=PWCK4

                  {1,0x0F, 0x0E}, // VSR_R16=CLKB

                  {1,0x10, 0x0D}, // VSR_R17=CLKA

                // {1,0x0F, 0}, // VSR_R16=CLKB

                        //       {1,0x10, 0}, // VSR_R17=CLKA

                  {1,0x11, 0x23}, // VSR_R18=EM_STV

                  //{1,0x11, 0x00}, // VSR_R18=EM_STV

                  {1,0x12, 0x00}, // VSR_R19=VGH

                  {1,0x13, 0x00}, // VSR_R20=VGH

                  {1,0x14, 0x00}, // VSR_R21=VGH

 

                  {1,0x15, 0x11},  // VSR_L1=Tiling5

                  {1,0x16, 0x00},  // VSR_L2=Tiling4

                  {1,0x17, 0x00},  // VSR_L3=Tiling3

                  {1,0x18, 0x00},  // VSR_L4=Tiling2

                  {1,0x19, 0x00},  // VSR_L5=Tiling1

                  {1,0x1A, 0x06},  // VSR_L6=CLK5

                  {1,0x1B, 0x05},  // VSR_L7=CLK4

                  {1,0x1C, 0x03},  // VSR_L8=CLK3 //

                  {1,0x1D, 0x02},  // VSR_L9=CLK2

                  {1,0x1E, 0x01},  // VSR_L10=CLK1

                  {1,0x1F, 0x19},  // VSR_L11=Scan_STV

                  {1,0x20, 0x09}, // VSR_L12=PWCK1

                  {1,0x21, 0x0A},  // VSR_L13=PWCK2

                  {1,0x22, 0x0B},   // VSR_L14=PWCK3

                  {1,0x23, 0x0C},  // VSR_L15=PWCK4

                  {1,0x24, 0x0E},  // VSR_L16=CLKB

                  {1,0x25, 0x0D},  // VSR_L17=CLKA

                  //{1,0x24, 0},  // VSR_L16=CLKB

                              //  {1,0x25, 0},  // VSR_L17=CLKA

                  {1,0x26, 0x23},  // VSR_L18=EM_STV

                  //{1,0x26, 0x00},  // VSR_L18=EM_STV

                  {1,0x27, 0x2F},  // VSR_L19=Mux3 2F

                {1,0x28, 0x2E},  // VSR_L20=Mux2 2E

                  {1,0x29, 0x2D},  // VSR_L21=Mux1 2D

 

                  // CLK EQ=267ns  unit 為 53.3ns*5=266.5nsec

                {1,0xFE, 0x61},

 

                  // GOA群組上电

                  {1,0x90, 0x07},

                  {1,0x91, 0x07},

                  {1,0x92, 0xF3},

                  {1,0x93, 0xF1},

                  {1,0x94, 0xF2},

                  {1,0x98, 0xF3},

                  {1,0x99, 0xF1},

                  {1,0x9A, 0xF2},

 

                // GOA設定

                ///// unit 為 53.3ns

                {1,0xFE, 0x62},

 

                /*fix 260804*/

                //VSR1 = CK1/2/3

        // S2

                {1,0x00, 0xCC},

                {1,0x01, 0x00},

                {1,0x02, 0x00},

                {1,0x03, 0x02},  //02

                {1,0x04, 0x13},  //VSR_WID_L[3:0] VSR_Period[3:0]

                //{1,0x04, 0x03},  //VSR_WID_L[3:0] VSR_Period[3:0] V 1

                {1,0x05, 0x00},

                {1,0x06, 0x48}, //VSR1_Oft2

                {1,0x07, 0x30}, //VSR1_WID_D

                //{1,0x07, 0x00}, //VSR1_WID_D V 1

                {1,0x08, 0x00},

                {1,0x09, 0x00},

 

                {1,0x0A, 0x3C},

                {1,0x0D, 0x02},  //

                {1,0x0E, 0x00},  //

 

 

                /*fix 260804*/

                //VSR2 CK4/5

        //S1

                {1,0x11, 0xCC},

                {1,0x12, 0x00},

                {1,0x13, 0x00},

                {1,0x14, 0x00},  //2 VSR2_Ofst1

                {1,0x15, 0x12},   //VSR_wid_L[3:0] VSR_Prid[3:0]

                {1,0x16, 0x00},

                {1,0x17, 0XA4},  // VSR_ofst2[7:0] //164*53.3=8.7412u

                {1,0x18, 0x5b}, //  VSR2_WID_D[7:0] //91*53.3n=4.86.......11.57u+8.7412u=20.3112

                                                        //11.57*2-20.3112=2.829u,7.71u-2.82=4.89(wid D)

                {1,0x1B, 0x30},

                {1,0x1C, 0x00},

                {1,0x1D, 0x00},

                {1,0x1E, 0x01},  //0e

                {1,0x1F, 0x00},

                {1,0x20, 0x00},

                /*fix 260805*/

                //VSR3=PWCK1/2/3/4

                {1,0x22, 0xCC},

                {1,0x23, 0x00},

                {1,0x24, 0x00},

                {1,0x25, 0x02}, //VSR_ofst1

                {1,0x26, 0x14},  //VSR_wid_L[3:0]  VSR3_Perd[3:0]

                {1,0x27, 0x00},

                {1,0x28, 0xA4},

                {1,0x29, 0xA3},

                {1,0x2A, 0x00}, //

                {1,0x2B, 0x00}, //

                {1,0x2C, 0x00}, //

                {1,0x2D, 0x2A},

                {1,0x2F, 0x00},

                {1,0x30, 0x00},

                {1,0x31, 0x01},

                {1,0x32, 0x00}, //

                {1,0x33, 0x03}, //

 

 

                //VSR4 CLKA same as CK4

                //CLKB same as CK4 p2

                // EM

                {1,0x35, 0xCC},

                {1,0x36, 0x00},

                {1,0x37, 0x00},

                {1,0x38, 0x00},

                {1,0x39, 0x12},

                {1,0x3A, 0x00},

                {1,0x3B, 0xA4},

                {1,0x3D, 0x5b},

                {1,0x41, 0xA0},

                {1,0x42, 0x00},

                {1,0x43, 0x00},

                {1,0x44, 0x01},

 

                //VSR5

                // tilling 5

                {1,0x48, 0xCC},

                {1,0x49, 0x00},

                {1,0x4A, 0x00},

                {1,0x4B, 0x01},

                {1,0x4C, 0x14},

                {1,0x4D, 0x00},

                {1,0x4E, 0xA4},

                {1,0x4F, 0xA3},

                {1,0x50, 0x00},

                {1,0x52, 0x00},

                {1,0x53, 0x00},

                {1,0x54, 0x00},

                {1,0x55, 0x00},

//             //VSR

//             // test

//             {1,0x5b, 0xCC},

//             {1,0x5c, 0x00},

//             {1,0x5d, 0x00},

//             {1,0x5e, 0x01},

//             {1,0x5f, 0x14},

//             {1,0x60, 0x00},

//             {1,0x61, 0xA4},

//             {1,0x62, 0xA3},

//             {1,0x63, 0x00},

//             {1,0x64, 0x00},

 

 

                //VST1=scan_STV

                {1,0x6C, 0x8C},

                {1,0x6D, 0x00},

                {1,0x6E, 0x00},

                {1,0x70, 0x00},  //VST_ofst_1  //0x2a

                {1,0x73, 0x00},

                {1,0x75, 0x00}, //VST_WID_L[7:0]

                {1,0x78, 0x00},

                {1,0x79, 0x00},

                {1,0x7A, 0x00},

                {1,0x7B, 0x48},   //VST_ofst2[7:0] 72*53.3ns=3.86u

                {1,0x7E, 0x00},

                {1,0x7F, 0x00},   //VST_WID_D[7:0]

 

                  // GOA相關設定

                  {1,0xFE, 0x67},  //EM_STV

                  {1,0x83, 0xC9},

                  {1,0x84, 0x00},

                  {1,0x85, 0x3C},  //VSTE_Prid[7:0]

                  {1,0x86, 0x04},  //VSTE_Wid_L[7:0] //0A

                  {1,0x87, 0x00},

                  {1,0x88, 0x03},   //VSTE_ofst1[7:0]//0C

                  {1,0x89, 0xA4},   //VSTE_ofst2[7:0]

                  {1,0x8A, 0xA5},   //VSTE_wid_D

 

 

                   // LVD設定

                   {1,0xFE, 0xCA}, // LVD

                   {1,0x00, 0x32}, // Enable VCI/VDDI/AVDD LV detect

                   {1,0x01, 0x17}, // Enable VGH/VGL LV detect

                   {1,0xC3, 0x01}, // SWIRE keep low @LVDS PHY ERR

 

 

                   // EM Dithering設定

                   // IC WRITE

                   {1,0xFE, 0x67},

                   {1,0xAC, 0x01}, // VSTE_quant_dis

                   {1,0xAE, 0x00}, // VSTE1_estv_en

 

                   {1,0xFE, 0x72},

                   {1,0x34, 0x31}, // ECKV_prd

                   {1,0x35, 0xFF}, // ECKV_cnt_th

                   {1,0xB6, 0x02}, // ESTV_2n_min

                   {1,0xB7, 0x14}, // ESTV_1s_min

 

                   // EM pulse setting

                   {1,0xFE, 0x72},

                   {1,0x32, 0xCA}, // EMC_prd_times

 

                   // EM Vtotal

                   {1,0xFE, 0x72},

                   {1,0x52, 0x02}, // EMC_prd_dimm[13:8]

                   {1,0x53, 0xD0}, // EMC_prd_dimm[7:0]

                   {1,0x54, 0x02}, // EMC_prd_norm[13:8]

                   {1,0x55, 0xD0}, // EMC_prd_norm[7:0]

 

//                {1,0xFE, 0x67},

//                {1,0x83, 0xDA}, // VSTE1 repeat

//                {1,0x8B, 0x80}, // VSTE1 mode

 

                   // ---------- BC Setting ----------

                   /*

                   {1,0xFE, 0x49},

                   {1,0xD9, 0xA0}, // KELVDD_Enable

                   {1,0xD6, 0x38},

 

                  {1,0xFE, 0x53},

                //   {1,0xD5, 0x00}, // GAM_VGSP_ofst

                //   {1,0xD6, 0x00}, // GAM_VGMP_ofst

                //   {1,0xD7, 0x09}, // GAM_VGMP_ofst[8], GAM_VG_DIM_en

 

                   // VGMP' VGSP setting

                   {1,0xFE, 0x53},

 

 

               {1,0x00, 0x17},   //GAM_node_num[5:0]

                   {1,0x01, 0x01},    //GAM_node_01[7:0]

                   {1,0x02, 0x03},    //GAM_node_02[7:0]

                   {1,0x03, 0x07},    //GAM_node_03[7:0]

                   {1,0x04, 0x09},    //GAM_node_04[7:0]

                   {1,0x05, 0x0B},   //GAM_node_05[7:0]

                   {1,0x06, 0x0F},    //GAM_node_06[7:0]

                   {1,0x07, 0x17},   //GAM_node_07[7:0]

                   {1,0x08, 0x1F},    //GAM_node_08[7:0]

                   {1,0x09, 0x2F},    //GAM_node_09[7:0]

                   {1,0x0A, 0x3F},    //GAM_node_10[7:0]

                   {1,0x0B, 0x4F},    //GAM_node_11[7:0]

                   {1,0x0C, 0x5F},    //GAM_node_12[7:0]

                   {1,0x0D, 0x6F},    //GAM_node_13[7:0]

                   {1,0x0E, 0x7F},    //GAM_node_14[7:0]

                   {1,0x0F, 0x8F},    //GAM_node_15[7:0]

                   {1,0x10, 0x9F},    //GAM_node_16[7:0]

                   {1,0x11, 0xAF},    //GAM_node_17[7:0]

                   {1,0x12, 0xCF},    //GAM_node_18[7:0]

                   {1,0x13, 0xDF},    //GAM_node_19[7:0]

                   {1,0x14, 0xEF},    //GAM_node_20[7:0]

                   {1,0x15, 0XF7},    //GAM_node_21[7:0]

                   {1,0x16, 0xFF},    //GAM_node_22[7:0]*/

 

                   {1,0xFE, 0x53},

 

                   {1,0x20, 0x88}, // VGMP1/2

                   {1,0x21, 0xA0}, // VGMP1

                   {1,0x22, 0xA0}, // VGMP2

 

 

                   {1,0x50, 0x00}, // VGSP1/2

                   {1,0x51, 0x00}, // VGSP1

                   {1,0x52, 0x00}, // VGSP2

 

        // 取消顯示

                   {1,0xFE, 0x00},

                   {2,0x51, 0x0F,0xFF},

                   {1,0x29, 0x00},
                //    {1,0x2D, 0x00} ,// Enter display on (實際為關閉顯示，不過原始指令是關閉顯示)

 

                  {1,0xFE, 0x97}, // PATTERN GEN setting

                  {1,0x00, 0x00}, // Pattern gen Enable // !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!

              {1,0x01, 0x09}, // Pattern select

 

//             //  進入Bist mode後可以透過以下流程實現可調灰階

//             //0197h=0x1C //切換pattern可調灰階的圖

//           {1,0x36, 0xFF}, //R Gray Level

//           {1,0x37, 0xFF}, //G Gray Level

//           {1,0x38, 0xFF}, //B Gray Level

//

 

 

//               E798h=0x04

//               2F00=0x80 //切換為IC內頻

//

//

//                {1,0xFE, 0x98},

//                                                {1,0xe7, 0x04},

//                {1,0xFE, 0x00},

//                                {1,0x2f, 0x80},

 

                   {1,0xFE, 0x4F},

                   {1,0x00, 0x11},

 

                   {1,0xFE, 0x50},

                   {1,0x95, 0x0F},

                   {1,0x96, 0xFF},

                   {1,0x97, 0x0F},

                   {1,0x98, 0xFF},

                   {1,0x99, 0x0F},

                   {1,0x9A, 0xFF},

                   {1,0xFE, 0x50},

                    {0xFF,0, 0},

};

const uint8_t User_Code[][CMDDATA_LENGTH_MAX+1] =

{

                   {1,0xFE, 0x00},

                   {2,0x51, 0x0F,0xFF},

                   {1,0x29, 0x00},

                   //{1,0x2D, 0x00} ,// Enter display on (實際為關閉顯示，不過原始指令是關閉顯示)

 

                //  {1,0xFE, 0x97}, // PATTERN GEN setting

                // {1,0x00, 0x01}, // Pattern gen Enable

             // {1,0x01, 0x00}, // Pattern select

};

uint8_t Gamma_Table[][CMDDATA_LENGTH_MAX+1] =

{

    /***RED GAMMA*****/

    {1,0x00,0x00},//R00

    {1,0x01,0x00},//R00

   {1,0x06,0x01},//R01

    {1,0x07,0x28},//R01

    {1,0x0C,0x01},//R02

    {1,0x0D,0x50},//R02

    {1,0x12,0x03},//R03

    {1,0x13,0x24},//R03

    {1,0x18,0x04},//R04

    {1,0x19,0x02},//R04

    {1,0x1E,0x04},//R05

    {1,0x1F,0x5C},//R05

    {1,0x24,0x04},//R06

    {1,0x25,0xA6},//R06

    {1,0x2A,0x05},//R07

    {1,0x2B,0x12},//R07

    {1,0x32,0x05},//R08

    {1,0x33,0x5C},//R08

    {1,0x38,0x05},//R09

    {1,0x39,0xA6},//R09

    {1,0x40,0x05},//R10

    {1,0x41,0xEA},//R10

    {1,0x46,0x06},//R11

    {1,0x47,0x60},//R11

    {1,0x4C,0x06},//R12

    {1,0x4D,0xC6},//R12

    {1,0x52,0x07},//R13

    {1,0x53,0x2A},//R13

    {1,0x59,0x07},//R14

    {1,0x5A,0x86},//R14

    {1,0x5F,0x07},//R15

    {1,0x60,0xEA},//R15

    {1,0x65,0x08},//R16

    {1,0x66,0x50},//R16

    {1,0x6B,0x08},//R17

    {1,0x6C,0xB4},//R17

    {1,0x71,0x09},//R18

    {1,0x72,0x16},//R18

    {1,0x77,0x09},//R19

    {1,0x78,0x42},//R19

    {1,0x7D,0x09},//R20

    {1,0x7E,0x74},//R20

    {1,0x83,0x09},//R21

    {1,0x84,0xAE},//R21

    {1,0x89,0x09},//R22

    {1,0x8A,0xD8},//R22

    {1,0x8F,0x0A},//R23

    {1,0x90,0x12},//R23

    {1,0x95,0x0A},//R24

    {1,0x96,0x42},//R24

 

    /***GREEN GAMMA*****/

    {1,0x02,0x00},//G00

    {1,0x03,0x00},//G00

    {1,0x08,0x02},//G01

    {1,0x09,0xAC},//G01

    {1,0x0E,0x02},//G02

    {1,0x0F,0xD2},//G02

    {1,0x14,0x03},//G03

    {1,0x15,0xBA},//G03

    {1,0x1A,0x04},//G04

    {1,0x1B,0x2E},//G04

    {1,0x20,0x04},//G05

    {1,0x21,0x72},//G05

    {1,0x26,0x04},//G06

    {1,0x27,0xBC},//G06

    {1,0x2F,0x00},//G07

    {1,0x30,0x20},//G07

    {1,0x34,0x05},//G08

    {1,0x35,0x6A},//G08

    {1,0x3A,0x05},//G09

    {1,0x3B,0xB6},//G09

    {1,0x42,0x05},//G10

    {1,0x43,0xFA},//G10

    {1,0x48,0x06},//G11

    {1,0x49,0x70},//G11

    {1,0x4E,0x06},//G12

    {1,0x4F,0xD8},//G12

    {1,0x54,0x07},//G13

    {1,0x55,0x3C},//G13

    {1,0x5B,0x07},//G14

    {1,0x5C,0x9A},//G14

    {1,0x61,0x07},//G15

    {1,0x62,0xFE},//G15

    {1,0x67,0x08},//G16

    {1,0x68,0x64},//G16

    {1,0x6D,0x08},//G17

    {1,0x6E,0xC8},//G17

    {1,0x73,0x09},//G18

    {1,0x74,0x26},//G18

    {1,0x79,0x09},//G19

    {1,0x7A,0x50},//G19

    {1,0x7F,0x09},//G20

    {1,0x80,0x82},//G20

    {1,0x85,0x09},//G21

    {1,0x86,0xBC},//G21

    {1,0x8B,0x09},//G22

    {1,0x8C,0xE8},//G22

    {1,0x91,0x0A},//G23

    {1,0x92,0x22},//G23

    {1,0x97,0x0A},//G24

    {1,0x98,0x5A},//G24

 

    /***BLUE GAMMA*****/

    {1,0x04,0x00},//B00

    {1,0x05,0x00},//B00

    {1,0x0A,0x04},//B01

    {1,0x0B,0x1A},//B01

    {1,0x10,0x04},//B02

    {1,0x11,0x3E},//B02

    {1,0x16,0x04},//B03

    {1,0x17,0xB8},//B03

    {1,0x1C,0x05},//B04

    {1,0x1D,0x06},//B04

    {1,0x22,0x05},//B05

    {1,0x23,0x40},

    {1,0x28,0x05},

    {1,0x29,0x84},

    {1,0x30,0x05},

    {1,0x31,0xF2},

    {1,0x36,0x06},

    {1,0x37,0x48},

    {1,0x3D,0x06},

    {1,0x3F,0x9E},

    {1,0x44,0x06},

    {1,0x45,0xF2},

    {1,0x4A,0x07},

    {1,0x4B,0x84},

    {1,0x50,0x08},

    {1,0x51,0x06},

    {1,0x56,0x08},

    {1,0x58,0x84},

    {1,0x5D,0x08},

    {1,0x5E,0xF2},

    {1,0x63,0x09},

    {1,0x64,0x70},

    {1,0x69,0x09},

    {1,0x6A,0xF0},

    {1,0x6F,0x0A},

    {1,0x70,0x6E},

    {1,0x75,0x0A},

    {1,0x76,0xE4},

    {1,0x7B,0x0B},

    {1,0x7C,0x1C},

    {1,0x81,0x0B},

    {1,0x82,0x5A},

    {1,0x87,0x0B},

    {1,0x88,0xA2},

    {1,0x8D,0x0B},

    {1,0x8E,0xDA},

    {1,0x93,0x0C},

    {1,0x94,0x20},

    {1,0x99,0x0C},

    {1,0x9A,0x78},

};

//uint8_t Gamma_Table[][CMDDATA_LENGTH_MAX+1] =

//{

//             /***RED GAMMA*****/

//             {1,0x00,0x00},

//             {1,0x01,0x00},

//             {1,0x06,0x01},

//             {1,0x07,0x28},

//             {1,0x0C,0x01},

//             {1,0x0D,0x50},

//             /***GREEN GAMMA*****/

//             {1,0x02,0x00},

//             {1,0x03,0x00},

//             {1,0x08,0x02},

//             {1,0x09,0xAC},

//             {1,0x0E,0x02},

//             {1,0x0F,0xD2},

//             /***BLUE GAMMA*****/

//             {1,0x04,0x00},

//             {1,0x05,0x00},

//             {1,0x0A,0x04},

//             {1,0x0B,0x1A},

//             {1,0x10,0x04},

//             {1,0x11,0x3E},

//

//             /*R,R,G,G,B,B*/

//             {1,0x12,0x03},

//             {1,0x13,0x24},

//             {1,0x14,0x03},

//             {1,0x15,0xBA},

//             {1,0x16,0x04},

//             {1,0x17,0xB8},

//             {1,0x18,0x04},

//             {1,0x19,0x02},

//             {1,0x1A,0x04},

//             {1,0x1B,0x2E},

//             {1,0x1C,0x05},

//             {1,0x1D,0x06},

//             {1,0x1E,0x04},

//             {1,0x1F,0x5C},

//             {1,0x20,0x04},

//             {1,0x21,0x72},

//             {1,0x22,0x05},

//             {1,0x23,0x40},

//             {1,0x24,0x04},

//             {1,0x25,0xA6},

//             {1,0x26,0x04},

//             {1,0x27,0xBC},

//             {1,0x28,0x05},

//             {1,0x29,0x84},

//             {1,0x2A,0x05},

//             {1,0x2B,0x12},

//             {1,0x2E,0x00},

//             {1,0x2F,0x20},

//             {1,0x30,0x05},

//             {1,0x31,0xF2},

//             {1,0x32,0x05},

//             {1,0x33,0x5C},

//             {1,0x34,0x05},

//             {1,0x35,0x6A},

//             {1,0x36,0x06},

//             {1,0x37,0x48},

//             {1,0x38,0x05},

//             {1,0x39,0xA6},

//             {1,0x3A,0x05},

//             {1,0x3B,0xB6},

//

//             {1,0x3D,0x06},

//

//             {1,0x3F,0x9E},

//             {1,0x40,0x05},

//             {1,0x41,0xEA},

//             {1,0x42,0x05},

//             {1,0x43,0xFA},

//             {1,0x44,0x06},

//             {1,0x45,0xF2},

//             {1,0x46,0x06},

//             {1,0x47,0x60},

//             {1,0x48,0x06},

//             {1,0x49,0x70},

//             {1,0x4A,0x07},

//             {1,0x4B,0x84},

//             {1,0x4C,0x06},

//             {1,0x4D,0xC6},

//             {1,0x4E,0x06},

//             {1,0x4F,0xD8},

//             {1,0x50,0x08},

//             {1,0x51,0x06},

//             {1,0x52,0x07},

//             {1,0x53,0x2A},

//             {1,0x54,0x07},

//             {1,0x55,0x3C},

//             {1,0x56,0x08},

//

//             {1,0x58,0x84},

//             {1,0x59,0x07},

//             {1,0x5A,0x86},

//             {1,0x5B,0x07},

//             {1,0x5C,0x9A},

//             {1,0x5D,0x08},

//             {1,0x5E,0xF2},

//             {1,0x5F,0x07},

//             {1,0x60,0xEA},

//             {1,0x61,0x07},

//             {1,0x62,0xFE},

//             {1,0x63,0x09},

//             {1,0x64,0x70},

//             {1,0x65,0x08},

//             {1,0x66,0x50},

//             {1,0x67,0x08},

//             {1,0x68,0x64},

//             {1,0x69,0x09},

//             {1,0x6A,0xF0},

//             {1,0x6B,0x08},

//             {1,0x6C,0xB4},

//             {1,0x6D,0x08},

//             {1,0x6E,0xC8},

//             {1,0x6F,0x0A},

//             {1,0x70,0x6E},

//             {1,0x71,0x09},

//             {1,0x72,0x16},

//             {1,0x73,0x09},

//             {1,0x74,0x26},

//             {1,0x75,0x0A},

//             {1,0x76,0xE4},

//             {1,0x77,0x09},

//             {1,0x78,0x42},

//             {1,0x79,0x09},

//             {1,0x7A,0x50},

//             {1,0x7B,0x0B},

//             {1,0x7C,0x1C},

//             {1,0x7D,0x09},

//             {1,0x7E,0x74},

//             {1,0x7F,0x09},

//             {1,0x80,0x82},

//             {1,0x81,0x0B},

//             {1,0x82,0x5A},

//             {1,0x83,0x09},

//             {1,0x84,0xAE},

//             {1,0x85,0x09},

//             {1,0x86,0xBC},

//             {1,0x87,0x0B},

//             {1,0x88,0xA2},

//             {1,0x89,0x09},

//             {1,0x8A,0xD8},

//             {1,0x8B,0x09},

//             {1,0x8C,0xE8},

//             {1,0x8D,0x0B},

//             {1,0x8E,0xDA},

//             {1,0x8F,0x0A},

//             {1,0x90,0x12},

//             {1,0x91,0x0A},

//             {1,0x92,0x22},

//             {1,0x93,0x0C},

//             {1,0x94,0x20},

//             {1,0x95,0x0A},

//             {1,0x96,0x42},

//             {1,0x97,0x0A},

//             {1,0x98,0x5A},

//             {1,0x99,0x0C},

//             {1,0x9A,0x78},

//};

 

const uint8_t PBI_old_Initial_Table[][CMDDATA_LENGTH_MAX+1] =

{

                {1,0xFE, 0x00},

              {1,0x29, 0x01}, // Enter display off

 

 

                // IC WRITE

                {1,0xFE, 0x9B},

 

                // 設定OVDD/OVSS Mode

                {1,0x80, 0xA0}, // OVDD/OVSS MODE; 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2

                {1,0x81, 0x06}, // [2]OVDD_VTG_EN, [1]OVSS_VTG_EN, [0]OVDD_ON_EN

                {1,0x86, 0x01}, // OVSS VTG

                {1,0x88, 0x00}, // OVDD VTG

 

                // FD模式設定

                {1,0x90, 0x94}, // set FD CMD after 29 (細節指令備註)

                //[2:1] FD MODE(APD1); 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2

                //[0]   FD CMD EN;

                {1,0x92, 0x4F}, // FD ON //APD1

                {1,0xD7, 0x08}, // SWIRE toggle mode

//

                {1,0xD1, 0x40}, // SWIRE wait time between pulse groups (delay first 1 pulse)

                {1,0xD2, 0x03}, // SWIRE start

                {1,0xD3, 0x22}, // SWIRE duty high/low

                {1,0x00, 0x11}, // SWIRE mode enable

                {1,0xD0, 0x05}, // SWIRE output @ display on

 

                // POWER IC電壓設定

        //     {1,0xFE, 0x9B},

        //     {1,0x00, 0x01}, // I2C_m1_en=1

        //     {1,0x01, 0x23}, // I2C slave id1=0x23

//

 

                //                // POWER IC電壓設定

                                   {1,0xFE, 0x9B},

                                   {1,0x00, 0x01}, // I2C_m1_en=1

                                   {1,0x01, 0x23}, // I2C slave id1=0x23

                //

//

                                   {1,0x15, 0x15}, // I2C address adjustment

                                   {1,0x16, 0x24}, // I2C VTG value

                                   {1,0x11, 0x02}, // I2C avdd VTG command

                //

 

                                  // {1,0x24, 0x1A}, // Adjustment

                                //   {1,0x25, 0x28}, // Vgl VTG value

                                //  {1,0x20, 0x06}, // I2C vgl VTG command

                //

 

                                   {1,0x35, 0x17}, // Adjustment

                                   {1,0x36, 0x65}, // VGH r1 VTG

                                   {1,0x31, 0x02}, // I2C vghr1 VTG command

                //

                                   {1,0x45, 0x17}, // I2C vghr2 VTG command

                                   {1,0x46, 0x65}, // Adjustment

                                   {1,0x41, 0x02}, // VGH r2 VTG

                //

 

//                                {1,0x4D, 0x18}, // Adjustment

//                                {1,0x4E, 0x33}, // VGL r1 VTG

//                                {1,0x49, 0x02}, // I2C vglr1 VTG command

                //

                //                {1,0x51, 0x02}, // I2C vglr2 VTG command

                                   {1,0x55, 0x1A}, // Adjustment

                                   {1,0x56, 0x28}, // VGL r2 VTG

                                   {1,0x51, 0x02}, // I2C vglr2 VTG command

 

 

 

 

 

        //     {1,0x15, 0x15}, // I2C address adjustment

        //     {1,0x16, 0x20}, // I2C VTG value

        //     {1,0x11, 0x02}, // I2C avdd VTG command

//

        //                                {1,0x20, 0x06}, // I2C vgl VTG command

        //                                {1,0x24, 0x16}, // Adjustment

        //                                {1,0x25, 0x50}, // Vgl VTG value

        //

        //                                {1,0x31, 0x02}, // I2C vghr1 VTG command

        //                                {1,0x35, 0x17}, // Adjustment

        //                                {1,0x36, 0x78}, // VGH r1 VTG

        //

        //                                {1,0x41, 0x02}, // I2C vghr2 VTG command

        //                                {1,0x45, 0x18}, // Adjustment

        //                                {1,0x46, 0x3D}, // VGH r2 VTG

        //

        //                                {1,0x49, 0x02}, // I2C vglr1 VTG command

        //                                {1,0x4D, 0x19}, // Adjustment

        //                                {1,0x4E, 0x46}, // VGL r1 VTG

        //

        //                                {1,0x51, 0x02}, // I2C vglr2 VTG command

        //                                {1,0x55, 0x1A}, // Adjustment

        //                                {1,0x56, 0x46}, // VGL r2 VTG

 

                   // 輸出電源用暫存 (pwr_sft_start)

                   {1,0xD2, 0x01},

                // 進入DISPLAY OFF設定

//               {1,0xFE, 0x00},

//               {1,0x29, 0x01}, // Enter display off*/

 

 

                  // Panel setting

                {1,0xFE, 0x40}, // Panel setting

                {1,0x56, 0x00}, // [56]-00 //00h:正掃(CRL=0); 02h:反掃(CRL=1)

                {1,0x64, 0x14},  ///GPO0 output Vsync :GPO0 引出 Vsync

                {1,0x65, 0x15},  ///GPO1 output Hsync  :GPO1 引出 Hsync

 

                  // Resolution設定 1036*660

                  {1,0x22, 0x04},

                  {1,0x23, 0x0C}, //40C'h=1036RGB

                  {1,0x24, 0x02},

                  {1,0x25, 0x94}, //294'h=660H

 

                  // Resolution設定 480*480

                //  {1,0x22, 0x01},

                //  {1,0x23, 0xE0}, //

                //  {1,0x24, 0x01},

                //  {1,0x25, 0xE0}, //

                                          // 解析度設定

 

                { 1,0xFE, 0x1A }, // H Resolution

                { 1,0x39, 0x03 }, // SD_COF_en=1, SD_MAPCASE=1, SD_1ST_p=1

                { 1,0x3A, 0x32 },

                { 1,0x3B, 0x02 }, // SD shift 562 pixel

                { 1,0x3F, 0x01 },

                { 1,0x40, 0x0c },

                { 1,0x41, 0x04 },

                { 1,0x42, 0x01 },

                { 1,0x43, 0x0c },

                { 1,0x44, 0x04 }, // S805 start*/

                  // Vporch設定

                  {1,0x00, 0x00},

                  {1,0x01, 0x00}, //VBP=60H

                  {1,0x06, 0x00},

                  {1,0x07, 0x00},

                  {1,0x08, 0x3C}, //VFP=60H

 

                  {1,0x86, 0x0F}, // Pre-DE=16H

 

                  // Line time設定

                  {1,0x15, 0x03},

                  {1,0x16, 0x65},

                   //T1A=6C5'h=1733'd, 1733x13.333=23.05us(60Hz)  T1A=362'h=866'd, 866x13.333=11.546us(120Hz)  //365

                  {1,0x1F, 0x00}, //PSELA=0,CLK=13.33ns

 

//               // Switch SD

//               {1,0xFE, 0x3B},

//               {1,0x20, 0x80},

//               {1,0x21, 0x33},

//               {1,0x22, 0x11},

//               {1,0x23, 0x44},

//               {1,0x24, 0x22},

//               {1,0x25, 0x55},

 

                  // SD設定

 

              {1,0xFE, 0x49}, // SD setting

                  {1,0x00, 0x02}, // MUX3=02  Mux2=01

 

                  {1,0x80, 0x00},// 8049h 設定哪些 SW 要開啟 EQ 功能  --sw6 sw5 sw4 sw3 sw2 sw1 =3F

                  {1,0x81, 0x0f}, //8149h 設定 SW Rising EQ 的時間

                  {1,0x82, 0x04},//8249h 設定 SW Rising EQ 的時間

 

 

 

                  // SW序列

                  {1,0x01, 0x12},

                  {1,0x02, 0x30},

                  {1,0x04, 0x12},

                  {1,0x05, 0x30},

                  {1,0x07, 0x12},

                  {1,0x08, 0x30},

                  {1,0x0A, 0x12},

                  {1,0x0B, 0x30},

                  {1,0x0D, 0x12},

                  {1,0x0E, 0x30},

                  {1,0x10, 0x12},

                  {1,0x11, 0x30},

                  {1,0x13, 0x12},

                  {1,0x14, 0x30},

                  {1,0x16, 0x12},

                  {1,0x17, 0x30},

 

                  // SD timing

                  {1,0x19, 0x40}, // T1_sd

                  {1,0x1A, 0x1C}, // TP_sd

                  {1,0x1B, 0x0A}, // Th_sd

                  {1,0x1C, 0x0A}, // Thsw_sd

                  {1,0x1D, 0x19}, // Tsw_sd

                  {1,0x22, 0x0A}, // Thsd_sd=Th_sd

 

                  {1,0x5B, 0x01}, // Pre-charge To       AVDD

                  //5B49h=00h, Pre-charge to GND

                  //5B49h=01h, Pre-charge to AVDD

                  //5B49h=02h, Pre-charge to VGMP

                  //5B49h=03h, Pre-charge to VGSP

                // {1,0x5B, 0x01},

 

                  // SD設定 @ On/Off Frame

                  {1,0x5C, 0x02}, // SD=GND at On1, SD=VGMP at On2

                  {1,0x5D, 0x22}, // SD=VGMP at Off1/2

 

                  // SD AP設定

                  {1,0x5E, 0x44}, // AP=4

 

                  // SD省電設定

                  {1,0x69, 0x01}, // SD save power

 

                  //VGSP/VGMP inverse

                  {1,0xA7, 0x60},

 

                  // SW EQ功能

        //       {1,0x80, 0x03}, // Enable SW1/SW2 EQ function

        //       {1,0x81, 0x05}, // EQ=267ns

        //       {1,0x82, 0x05}, // EQ=267ns

 

                  // 解析度設定

//               {1,0xFE, 0x1A}, // H Resolution

//               {1,0x3A, 0x18},

//               {1,0x3B, 0x02}, // SD shift 536 pixel

 

                  // SD偏移

                // {1,0x39, 0x07}, // SD_COF_en=1, SD_MAPCASE=1, SD_1ST_p=1

                //  {1,0x42, 0xE2},

                //  {1,0x44, 0x14}, // S805 start

                //  {1,0x3F, 0x25},

                //  {1,0x41, 0x34},

 

                  // 電源設定

                //  {1,0xFE, 0xD7}, // Power setting

                //  {1,0x31, 0x13}, // ON1=1frame, ON2=3frame

                //  {1,0x32, 0x11}, // OFF1=1frame, OFF2=1frame

 

                  // VINT設定 (均設為0，代表關閉)

                  {1,0x7B, 0x08}, // VINT1 EN=0

                  {1,0x7F, 0x08}, // VINT2 EN=0

                  {1,0x82, 0x88}, // VINT3 EN=0

                  {1,0x86, 0x08}, // VINT4 EN=0

 

                // {1,0x91, 0x08}, //0.5V

                // {1,0x91, 0x08},

 

                  // GOUT映射   GOA Mapping

                  //00 keep high, 3B: keep low

                  {1,0xFE, 0x61},

 

                  {1,0x00, 0x00}, // VSR_R1=Tiling5

                  {1,0x01, 0x00}, // VSR_R2=Tiling4

                  {1,0x02, 0x00}, // VSR_R3=Tiling3

                  {1,0x03, 0x00}, // VSR_R2=Tiling2

                  {1,0x04, 0x00}, // VSR_R5=Tiling1

                  {1,0x05, 0x06}, // VSR_R6=CLK5

                  {1,0x06, 0x05}, // VSR_R7=CLK4

                  {1,0x07, 0x03}, // VSR_R8=CLK3

                  {1,0x08, 0x02}, // VSR_R9=CLK2

                  {1,0x09, 0x01}, // VSR_R10=CLK1

                  {1,0x0A, 0x19}, // VSR_R11=Scan_STV

                  {1,0x0B, 0x09}, // VSR_R12=PWCK1

                  {1,0x0C, 0x0A}, // VSR_R13=PWCK2

                  {1,0x0D, 0x0B}, // VSR_R14=PWCK3

                  {1,0x0E, 0x0C}, // VSR_R15=PWCK4

                  {1,0x0F, 0x0E}, // VSR_R16=CLKB

                  {1,0x10, 0x0D}, // VSR_R17=CLKA

                  {1,0x11, 0x23}, // VSR_R18=EM_STV

                  {1,0x12, 0x00}, // VSR_R19=VGH

                  {1,0x13, 0x00}, // VSR_R20=VGH

                  {1,0x14, 0x00}, // VSR_R21=VGH

 

                  {1,0x15, 0x00},  // VSR_L1=Tiling5

                  {1,0x16, 0x00},  // VSR_L2=Tiling4

                  {1,0x17, 0x00},  // VSR_L3=Tiling3

                  {1,0x18, 0x00},  // VSR_L4=Tiling2

                  {1,0x19, 0x00},  // VSR_L5=Tiling1

                  {1,0x1A, 0x06},  // VSR_L6=CLK5

                  {1,0x1B, 0x05},  // VSR_L7=CLK4

                  {1,0x1C, 0x03},  // VSR_L8=CLK3 //

                  {1,0x1D, 0x02},  // VSR_L9=CLK2

                  {1,0x1E, 0x01},  // VSR_L10=CLK1

                  {1,0x1F, 0x19},  // VSR_L11=Scan_STV

                  {1,0x20, 0x09}, // VSR_L12=PWCK1

                  {1,0x21, 0x0A},  // VSR_L13=PWCK2

                  {1,0x22, 0x0B},   // VSR_L14=PWCK3

                  {1,0x23, 0x0C},  // VSR_L15=PWCK4

                  {1,0x24, 0x14},  // VSR_L16=CLKB

                  {1,0x25, 0x13},  // VSR_L17=CLKA

                  {1,0x26, 0x23},  // VSR_L18=EM_STV

                  {1,0x27, 0x2F},  // VSR_L19=Mux3 2F

                  {1,0x28, 0x2E},  // VSR_L20=Mux2 2E

                  {1,0x29, 0x2D},  // VSR_L21=Mux1 2D

 

                  // CLK EQ=267ns  unit 為 53.3ns*5=266.5nsec

                {1,0xFE, 0x61},

                /* // {1,0x2A, 0x05},

                // {1,0x2B, 0x05},

                // {1,0x2D, 0x05},

                // {1,0x2F, 0x05},

                // {1,0x30, 0x05},

                // {1,0x31, 0x05},

                  {1,0x32, 0x05},

                  {1,0x33, 0x05},

                  {1,0x34, 0x05},

                  {1,0x35, 0x05},

                  {1,0x36, 0x05},

                  {1,0x37, 0x05},

*/

 

                  // GOA群組上电

                  {1,0x90, 0x07},

                  {1,0x91, 0x07},

                  {1,0x92, 0xF3},

                  {1,0x93, 0xF1},

                  {1,0x94, 0xF2},

                  {1,0x98, 0xF3},

                  {1,0x99, 0xF1},

                  {1,0x9A, 0xF2},

 

                  // GOA設定

 

                  {1,0xFE, 0x62},

 

                  //VSR1 = CK1/2/3

 

                   {1,0x00, 0xCC},

                   {1,0x01, 0x00},

                   {1,0x02, 0x00},

                   {1,0x03, 0x02},  //02

                   {1,0x04, 0x03},  //VSR_WID_L[3:0] VSR_Period[3:0]

                   {1,0x05, 0x00},

                   {1,0x06, 0x49}, //VSR1_Oft2

                   {1,0x07, 0x00}, //VSR1_WID_D

                   {1,0x08, 0x00},

                   {1,0x09, 0x00},

 

                   {1,0x0A, 0x3C},

                   {1,0x0B, 0x00},

                   {1,0x0D, 0x02},  //

                   {1,0x0E, 0x03},  //

 

                  //VSR2 CK4/5

 

                  {1,0x11, 0xCC},

                  {1,0x12, 0x00},

                  {1,0x13, 0x00},

                  {1,0x14, 0x00},  //11  VSR2_Ofst1

                  {1,0x15, 0x12},   //VSR_wid_L[3:0] VSR_Prid[3:0]

                  {1,0x16, 0x00},

                  {1,0x17, 0XA4},  //FF  VSR_ofst2[7:0]9B

                  {1,0x18, 0x5C}, //A4   VSR2_WID_D[7:0] //55

                  {1,0x1B, 0x2A},

                  {1,0x1C, 0x00},

                  {1,0x1D, 0x00},

                  {1,0x1E, 0x01},  //0e

                  {1,0x1F, 0x0D},

                  {1,0x20, 0x0C},

 

         ////VSR3=PWCK1/2/3/4

                  {1,0x22, 0xCC},

                  {1,0x23, 0x00},

                  {1,0x24, 0x00},

                  {1,0x25, 0x10}, //VSR_ofst1

                  {1,0x26, 0x04},  //VSR_wid_L[3:0]  VSR3_Perd[3:0]

                  {1,0x27, 0x01},

                  {1,0x28, 0x10},

                  {1,0x29, 0xA4},

                  {1,0x2A, 0x00}, //

                {1,0x2B, 0x00}, //

                {1,0x2C, 0x00}, //

                  {1,0x2D, 0x2A},

                  {1,0x2F, 0x00},

                  {1,0x30, 0x00},

                  {1,0x31, 0x03},

                {1,0x32, 0x02}, //

                {1,0x33, 0x01}, //

 

 

                //VSR4

                {1,0x35, 0xCC},

                  {1,0x36, 0x00},

                  {1,0x37, 0x00},

                  {1,0x38, 0x0F},

                  {1,0x39, 0x02},

                  {1,0x3A, 0x01},

                  {1,0x3B, 0x10},

                  {1,0x3D, 0xA4},

                  {1,0x41, 0x20},

                  {1,0x42, 0x00},

                  {1,0x44, 0x0E},

 

                /*  //VSR5

                   {1,0x48, 0xDC},

                   {1,0x49, 0x00},

                   {1,0x4A, 0x00},

                   {1,0x4B, 0x02},

                   {1,0x4C, 0x2F},

                   {1,0x4D, 0x00},

                   {1,0x4E, 0x00},

                   {1,0x4F, 0x00},

                   {1,0x50, 0x00},

                   {1,0x52, 0x00},

                   {1,0x53, 0x3C},

                   {1,0x54, 0x00},

                   {1,0x55, 0x02},

*/

 

 

 

                  //VST1=scan_STV

                  {1,0x6C, 0xAC},

                  {1,0x6D, 0x00},

                  {1,0x6E, 0x00},

                  {1,0x70, 0x2A},  //VST_ofst_1  //03x=23

                  {1,0x73, 0x00},

                  //{1,0x75, 0x02},

                  {1,0x75, 0x01}, //VST_WID_L[7:0]

                  {1,0x78, 0x00},

                  {1,0x79, 0x00},

                  {1,0x7A, 0x01},

                //  {1,0x7B, 0x01},

                  {1,0x7B, 0x49},   //VST_ofst2[7:0]

                  {1,0x7E, 0x00},

                  {1,0x7F, 0x01},   //VST_WID_D[7:0]

 

                  {1,0x85, 0x8C},

                  {1,0x86, 0x00},

                  {1,0x87, 0x00},

                  {1,0x89, 0x00},

                  {1,0x8C, 0x00},

                  {1,0x8E, 0x01},

                  {1,0x91, 0x00},

                  {1,0x92, 0x00},

                  {1,0x93, 0x00},

                  {1,0x94, 0x01},

                  {1,0x97, 0x00},

                  {1,0x98, 0x01},

                  {1,0x9E, 0x8C},

                  {1,0x9F, 0x00},

                  {1,0xA0, 0x00},

                  {1,0xA3, 0x0B},

                  {1,0xA6, 0x00},

                  {1,0xA9, 0x09},

                  {1,0xAC, 0x00},

                  {1,0xAD, 0x00},

                  {1,0xAE, 0x00},

                  {1,0xAF, 0x01},

                  {1,0xB2, 0x00},

                  {1,0xB3, 0x01},

 

 

         //VSR6~VSR8

//               {1,0xFE, 0x63},

//

//               {1,0x60, 0x00},

//               {1,0x61, 0x00},

//               {1,0x62, 0x00},

//               {1,0x63, 0x00},

//               {1,0x64, 0x00},

//               {1,0x65, 0x00},

//               {1,0x66, 0x00},

//               {1,0x67, 0x00},

 

 

 

 

                  // GOA相關設定

                  {1,0xFE, 0x67},  //EM_STV

                  {1,0x83, 0xCC},

                  {1,0x84, 0x00},

                  {1,0x85, 0x3C},  //VSTE_Prid[7:0]

                  {1,0x86, 0x04},  //VSTE_Wid_L[7:0] //0A

                  {1,0x87, 0x00},

                  {1,0x88, 0x0F},   //VSTE_ofst1[7:0]//0C

                  {1,0x89, 0xA4},   //VSTE_ofst2[7:0]

                  {1,0x8A, 0xA5},   //VSTE_wid_D

 

                // {1,0xFE, 0x97}, // PATTERN GEN setting

                //   {1,0x00, 0x00}, // Pattern gen disable

 

                   {1,0xFE, 0x98},     //GPO1 引出 Hsync

                   {1,0xE0, 0x0A},     //Hysnc pulse width

 

                   // LVD設定

                   {1,0xFE, 0xCA}, // LVD

                   {1,0x00, 0x32}, // Enable VCI/VDDI/AVDD LV detect

                   {1,0x01, 0x17}, // Enable VGH/VGL LV detect

                   {1,0xC3, 0x01}, // SWIRE keep low @LVDS PHY ERR

 

                   // SWIRE pulse out by SWIRE1 pin

                   // --------SWIRE Mode--------

//                // IC WRITE

                   {1,0xFE, 0x9B},

 

                   // 設定OVDD/OVSS Mode

                   {1,0x80, 0xA0}, // OVDD/OVSS MODE; 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2

                   {1,0x81, 0x06}, // [2]OVDD_VTG_EN, [1]OVSS_VTG_EN, [0]OVDD_ON_EN

                   {1,0x86, 0x01}, // OVSS VTG

                   {1,0x88, 0x00}, // OVDD VTG

 

                   // FD模式設定

                   {1,0x90, 0x94}, // set FD CMD after 29 (細節指令備註)

                    //[2:1] FD MODE(APD1); 0:I2C M1 ; 1:I2C M2 ; 2:SWIRE ; 3:SWIRE2

                        //[0]   FD CMD EN;

                   {1,0x92, 0x4F}, // FD ON //APD1

                   {1,0xD7, 0x02}, // SWIRE toggle mode  10

                   {1,0xD1, 0x00}, // SWIRE wait time between pulse groups (delay first 1 pulse)

                   {1,0xD2, 0x00}, // SWIRE start  03

                   {1,0xD3, 0X00}, // SWIRE duty high/low

                   //{1,0x00, 0x11}, // SWIRE mode enable

                   {1,0xD0, 0x05}, // SWIRE output @ display on

 

           //

                  // {1,0xFE, 0x47},

                  // {1,0x85, 0x3C},

                //  {1,0x86, 0x01},

//

//                // POWER IC電壓設定

                   {1,0xFE, 0x9B},

                   {1,0x00, 0x01}, // I2C_m1_en=1

                   {1,0x01, 0x23}, // I2C slave id1=0x23

//

                //   {1,0x11, 0x02}, // I2C avdd VTG command

                //   {1,0x15, 0x19}, // I2C address adjustment

                //   {1,0x16, 0x28}, // I2C VTG value

//

                   {1,0x20, 0x06}, // I2C vgl VTG command

                   {1,0x24, 0x1A}, // Adjustment

                   {1,0x25, 0x28}, // Vgl VTG value

//

//                {1,0x31, 0x02}, // I2C vghr1 VTG command

//                {1,0x35, 0x17}, // Adjustment

//                {1,0x36, 0x64}, // VGH r1 VTG

//

//                {1,0x41, 0x02}, // I2C vghr2 VTG command

//                {1,0x45, 0x18}, // Adjustment

//                {1,0x46, 0x3D}, // VGH r2 VTG

//

                   {1,0x49, 0x02}, // I2C vglr1 VTG command

                   {1,0x4D, 0x18}, // Adjustment

                   {1,0x4E, 0x33}, // VGL r1 VTG

//

//                {1,0x51, 0x02}, // I2C vglr2 VTG command

//                {1,0x55, 0x1A}, // Adjustment

//                {1,0x56, 0x46}, // VGL r2 VTG

//

////             {1,0xD7,0x04},//always up

////             {1,0x0E,0x40},

////             {1,0xB0,0x3F},

////             {1,0xB5,0x15},

////             {1,0xB6,0x16},

////             {1,0xB7,0x17},

////             {1,0xB8,0x18},

////             {1,0xB9,0x19},

////             {1,0xBA,0x1A},

//                // 輸出電源用暫存 (pwr_sft_start)

//                {1,0xD2, 0x01},

 

                   // EM Dithering設定

                   // IC WRITE

                   {1,0xFE, 0x67},

                   {1,0xAC, 0x01}, // VSTE_quant_dis

                   {1,0xAE, 0x00}, // VSTE1_estv_en

 

                   {1,0xFE, 0x72},

                   {1,0x34, 0x31}, // ECKV_prd

                   {1,0x35, 0xFF}, // ECKV_cnt_th

                   {1,0xB6, 0x02}, // ESTV_2n_min

                   {1,0xB7, 0x14}, // ESTV_1s_min

 

                   // EM pulse setting

                   {1,0xFE, 0x72},

                   {1,0x32, 0xCA}, // EMC_prd_times

 

                   // EM Vtotal

                   {1,0xFE, 0x72},

                   {1,0x52, 0x02}, // EMC_prd_dimm[13:8]

                   {1,0x53, 0xD0}, // EMC_prd_dimm[7:0]

                   {1,0x54, 0x02}, // EMC_prd_norm[13:8]

                   {1,0x55, 0xD0}, // EMC_prd_norm[7:0]

 

                   {1,0xFE, 0x67},

                   {1,0x83, 0xDA}, // VSTE1 repeat

                   {1,0x8B, 0x80}, // VSTE1 mode

 

                   // ---------- BC Setting ----------

                   /*

                   {1,0xFE, 0x49},

                   {1,0xD9, 0xA0}, // KELVDD_Enable

                   {1,0xD6, 0x38},

 

                  {1,0xFE, 0x53},

                //   {1,0xD5, 0x00}, // GAM_VGSP_ofst

                //   {1,0xD6, 0x00}, // GAM_VGMP_ofst

                //   {1,0xD7, 0x09}, // GAM_VGMP_ofst[8], GAM_VG_DIM_en

 

                   // VGMP' VGSP setting

                   {1,0xFE, 0x53},

 

 

               {1,0x00, 0x17},   //GAM_node_num[5:0]

                   {1,0x01, 0x01},    //GAM_node_01[7:0]

                   {1,0x02, 0x03},    //GAM_node_02[7:0]

                   {1,0x03, 0x07},    //GAM_node_03[7:0]

                   {1,0x04, 0x09},    //GAM_node_04[7:0]

                   {1,0x05, 0x0B},   //GAM_node_05[7:0]

                   {1,0x06, 0x0F},    //GAM_node_06[7:0]

                   {1,0x07, 0x17},   //GAM_node_07[7:0]

                   {1,0x08, 0x1F},    //GAM_node_08[7:0]

                   {1,0x09, 0x2F},    //GAM_node_09[7:0]

                   {1,0x0A, 0x3F},    //GAM_node_10[7:0]

                   {1,0x0B, 0x4F},    //GAM_node_11[7:0]

                   {1,0x0C, 0x5F},    //GAM_node_12[7:0]

                   {1,0x0D, 0x6F},    //GAM_node_13[7:0]

                   {1,0x0E, 0x7F},    //GAM_node_14[7:0]

                   {1,0x0F, 0x8F},    //GAM_node_15[7:0]

                   {1,0x10, 0x9F},    //GAM_node_16[7:0]

                   {1,0x11, 0xAF},    //GAM_node_17[7:0]

                   {1,0x12, 0xCF},    //GAM_node_18[7:0]

                   {1,0x13, 0xDF},    //GAM_node_19[7:0]

                   {1,0x14, 0xEF},    //GAM_node_20[7:0]

                   {1,0x15, 0XF7},    //GAM_node_21[7:0]

                   {1,0x16, 0xFF},    //GAM_node_22[7:0]

 

 

                   {1,0x20, 0x88}, // VGMP1/2

                   {1,0x21, 0xA0}, // VGMP1

                   {1,0x22, 0xA0}, // VGMP2

                   {1,0x23, 0x88}, // VGMP3/4

                   {1,0x24, 0xA0}, // VGMP3

                   {1,0x25, 0xA0}, // VGMP4

                   {1,0x26, 0x88}, // VGMP5/6

                   {1,0x27, 0xA0}, // VGMP5

                   {1,0x28, 0xA0}, // VGMP6

                   {1,0x29, 0x88}, // VGMP7/8

                   {1,0x2A, 0xA0}, // VGMP7

                   {1,0x2B, 0xA0}, // VGMP8

                   {1,0x2D, 0x88}, // VGMP9/10

                   {1,0x2F, 0xA0}, // VGMP9

                   {1,0x30, 0xA0}, // VGMP10

 

                   {1,0x40, 0x88}, // GAM_VGMP1_hdr_TR[9:8],GAM_VGMP2_hdr_TR[9:8]

                   {1,0x41, 0xA0}, // GAM_VGMP1_hdr_TR[7:0]

                   {1,0x42, 0xA0}, // GAM_VGMP2_hdr_TR[7:0]

                   {1,0x43, 0x88}, // GAM_VGMP3_hdr_TR[9:8],GAM_VGMP4_hdr_TR[9:8]

                   {1,0x44, 0xA0}, // GAM_VGMP3_hdr_TR[7:0]

                   {1,0x45, 0xA0}, // GAM_VGMP4_hdr_TR[7:0]

                   {1,0x46, 0x88}, // GAM_VGMP5_hdr_TR[9:8],GAM_VGMP6_hdr_TR[9:8]

                   {1,0x47, 0xA0}, // GAM_VGMP5_hdr_TR[7:0]

                   {1,0x48, 0xA0}, // GAM_VGMP6_hdr_TR[7:0]

                   {1,0x49, 0x88}, // GAM_VGMP7_hdr_TR[9:8],GAM_VGMP8_hdr_TR[9:8]

                   {1,0x4A, 0xA0}, // GAM_VGMP7_hdr_TR[7:0]

                   {1,0x4B, 0xA0}, // GAM_VGMP8_hdr_TR[7:0]

                   {1,0x4C, 0x88}, // GAM_VGMP9_hdr_TR[9:8],GAM_VGMP10_hdr_TR[9:8]

                   {1,0x4D, 0xA0}, // GAM_VGMP9_hdr_TR[7:0]

                   {1,0x4E, 0xA0}, // GAM_VGMP10_hdr_TR[7:0]

 

                   {1,0x50, 0x00}, // VGSP1/2

                   {1,0x51, 0x9F}, // VGSP1

                   {1,0x52, 0x9F}, // VGSP2

                   {1,0x53, 0x00}, // VGSP3/4

                   {1,0x54, 0x9F}, // VGSP3

                   {1,0x55, 0x9F}, // VGSP4

                   {1,0x56, 0x00}, // VGSP5/6

                   {1,0x58, 0x9F}, // VGSP5

                   {1,0x59, 0x9F}, // VGSP6

                   {1,0x5A, 0x00}, // VGSP7/8

                   {1,0x5B, 0x9F}, // VGSP7

                   {1,0x5C, 0x9F}, // VGSP8

                   {1,0x5D, 0x00}, // VGSP9/10

                   {1,0x5E, 0x9F}, // VGSP9

                   {1,0x5F, 0x9F}, // VGSP10

*/

                   {1,0xFE, 0x53},

                   {1,0x50, 0x00}, // VGSP1/2

                   {1,0x51, 0x00}, // VGSP1

                   {1,0x52, 0x00}, // VGSP2

                   {1,0x53, 0x00}, // VGSP3/4

                   {1,0x54, 0x00}, // VGSP3

                   {1,0x55, 0x00}, // VGSP4

                   {1,0x56, 0x00}, // VGSP5/6

                   {1,0x58, 0x00}, // VGSP5

                   {1,0x59, 0x00}, // VGSP6

                   {1,0x5A, 0x00}, // VGSP7/8

                   {1,0x5B, 0x00}, // VGSP7

                   {1,0x5C, 0x00}, // VGSP8

                   {1,0x5D, 0x00}, // VGSP9/10

                   {1,0x5E, 0x00}, // VGSP9

                   {1,0x5F, 0x00}, // VGSP10

          /*

                   {1,0x60, 0x00}, // GAM_VGSP1_hdr_TR[9:8],GAM_VGSP2_hdr_TR[9:8]

                   {1,0x61, 0x9F}, // GAM_VGSP1_hdr_TR[7:0]

                   {1,0x62, 0x9F}, // GAM_VGSP2_hdr_TR[7:0]

                   {1,0x63, 0x00}, // GAM_VGSP3_hdr_TR[9:8],GAM_VGSP4_hdr_TR[9:8]

                   {1,0x64, 0x9F}, // GAM_VGSP3_hdr_TR[7:0]

                   {1,0x65, 0x9F}, // GAM_VGSP4_hdr_TR[7:0]

                   {1,0x66, 0x00}, // GAM_VGSP5_hdr_TR[9:8],GAM_VGSP6_hdr_TR[9:8]

                   {1,0x68, 0x9F}, // GAM_VGSP5_hdr_TR[7:0]

                   {1,0x69, 0x9F}, // GAM_VGSP6_hdr_TR[7:0]

                   {1,0x6A, 0x00}, // GAM_VGSP7_hdr_TR[9:8],GAM_VGSP8_hdr_TR[9:8]

                   {1,0x6B, 0x9F}, // GAM_VGSP7_hdr_TR[7:0]

                   {1,0x6C, 0x9F}, // GAM_VGSP8_hdr_TR[7:0]

                   {1,0x6D, 0x00}, // GAM_VGSP9_hdr_TR[9:8],GAM_VGSP10_hdr_TR[9:8]

                   {1,0x6E, 0x9F}, // GAM_VGSP9_hdr_TR[7:0]

                   {1,0x6F, 0x9F}, // GAM_VGSP10_hdr_TR[7:0]

 

 

                   // VGMP_KELVDD 设置

                   {1,0x80, 0x44}, // VGMP_KELVDD1/2

                   {1,0x81, 0x00}, // VGMP_KELVDD1

                   {1,0x82, 0x00}, // VGMP_KELVDD2

                   {1,0x83, 0x44}, // VGMP_KELVDD3/4

                   {1,0x84, 0x00}, // VGMP_KELVDD3

                   {1,0x85, 0x00}, // VGMP_KELVDD4

                   {1,0x86, 0x44}, // VGMP_KELVDD5/6

                   {1,0x87, 0x00}, // VGMP_KELVDD5

                   {1,0x88, 0x00}, // VGMP_KELVDD6

                   {1,0x89, 0x44}, // VGMP_KELVDD7/8

                   {1,0x8A, 0x00}, // VGMP_KELVDD7

                   {1,0x8B, 0x00}, // VGMP_KELVDD8

                   {1,0x8C, 0x44}, // VGMP_KELVDD9/10

                   {1,0x8D, 0x00}, // VGMP_KELVDD9

                   {1,0x8E, 0x00}, // VGMP_KELVDD10

 

                   // GAM_KELVDD_等多組

                   {1,0x90, 0x44}, // GAM_KELVDD1_OS1/2

                   {1,0x91, 0x00},

                   {1,0x92, 0x00},

                   {1,0x93, 0x44},

                   {1,0x94, 0x00},

                   {1,0x95, 0x00},

                   {1,0x96, 0x44},

                   {1,0x97, 0x00},

                   {1,0x98, 0x00},

                   {1,0x99, 0x44},

                   {1,0x9A, 0x00},

                   {1,0x9B, 0x00},

                   {1,0x9C, 0x44},

                   {1,0x9D, 0x00},

                   {1,0x9E, 0x00},

 

                   // HFR 0 設定

                   {1,0xFE, 0x72},

                   {1,0x96, 0x98}, // 1 region=18

                   {1,0x33, 0x03}, // [1]-BC_Vres_idle_en, [0]-BC_Vres_SW

 

                   {1,0xFE, 0xD0},  //DBV_SEL 51BUS_Width=8bit~11bit

                   {1,0x5C, 0x04}, // [2]~[0]-DBV_SEL[2:0]

 

                   {1,0xFE, 0x72},

                   {1,0x4B, 0x00}, // EMC_wid_Base

                   {1,0x5C, 0x00}, // TB4_EMC_wid_Base

                   {1,0x6C, 0x00}, // TB5_EMC_wid_Base

                   {1,0x8B, 0x80}, // HDR_TB=1, HDR_TB=0

 

                   {1,0xFE, 0x76},

                   // 5100 points

                   {1,0x00, 0x02}, // BC_T1

                   {1,0x01, 0x00},

                   {1,0x02, 0x3C}, // BC_T2

                   {1,0x03, 0x03},

                   {1,0x04, 0xA0}, // BC_T3

                   {1,0x05, 0x07},

                   {1,0x06, 0xB8}, // BC_T4

                   {1,0x07, 0x0C},

                   {1,0x08, 0xBA}, // BC_T5

                   {1,0x09, 0x0C},

                   {1,0x0A, 0xAA}, // BC_T6

                   {1,0x0B, 0x10},

                   {1,0x0C, 0x34}, // BC_T7

                   {1,0x0D, 0x15},

                   {1,0x0E, 0xAA}, // BC_T8

                   {1,0x0F, 0x1A},

                   {1,0x10, 0xFF}, // BC_T9

                   {1,0x11, 0x1F},

                   {1,0x12, 0xFF}, // BC_TF

                   {1,0x13, 0x1F},

 

                   // BC Gamma點

                   {1,0x14, 0xFF}, // BCgt_hfr0_T8~T1_en

                   {1,0x15, 0x00}, // BCgt_hfr0_T9_en

 

                   {1,0x16, 0x01}, // BCgt_hfr0_T0

                   {1,0x17, 0x01}, // BCgt_hfr0_T1

                   {1,0x18, 0x02}, // BCgt_hfr0_T2

                   {1,0x19, 0x03}, // BCgt_hfr0_T3

                   {1,0x1A, 0x04}, // BCgt_hfr0_T4

                   {1,0x1B, 0x05}, // BCgt_hfr0_T5

                   {1,0x1C, 0x06}, // BCgt_hfr0_T6

                   {1,0x1D, 0x07}, // BCgt_hfr0_T7

                   {1,0x1E, 0x08}, // BCgt_hfr0_T8

                   {1,0x1F, 0x09}, // BCgt_hfr0_T9

                   {1,0x20, 0x0A}, // BCgt_hfr0_TF

 

                   // Source ratio__BCd

                   {1,0x21, 0x01}, // BCd_TB3_T8~T1_en

                   {1,0x22, 0x00}, // BCd_TB3_T9_en

                   {1,0x23, 0x00}, // BCd_T0

                   {1,0x24, 0xFF}, // BCd_T1

                   {1,0x25, 0xF0}, // BCd_T1[11:8], T0[11:8]

                   {1,0x26, 0xFF}, // BCd_T2

                   {1,0x27, 0xFF}, // BCd_T3

                   {1,0x28, 0xFF}, // BCd_T3[11:8], T2[11:8]

                   {1,0x29, 0xFF}, // BCd_T4

                   {1,0x2A, 0xFF}, // BCd_T5

                   {1,0x2B, 0xFF}, // BCd_T5[11:8], T4[11:8]

                   {1,0x2D, 0xFF}, // BCd_T6

                   {1,0x2F, 0xFF}, // BCd_T7

                   {1,0x30, 0xFF}, // BCd_T7[11:8], T6[11:8]

                   {1,0x31, 0xFF}, // BCd_T8

                   {1,0x32, 0xFF}, // BCd_T9

                   {1,0x33, 0xFF}, // BCd_T9[11:8], T8[11:8]

                   {1,0x34, 0xFF}, // BCd_TF

                   {1,0x35, 0x0F}, // BCd_TF[11:8]

 

                   // EM ratio__BCpw

                   {1,0x36, 0xFF}, // BCpw_TB3_T8~T1_en

                   {1,0x38, 0x00}, // BCpw_TB3_T9_en

                   {1,0x39, 0x33}, // BCpw_T0

                   {1,0x3A, 0x33}, // BCpw_T1

                   {1,0x3B, 0x33}, // BCpw_T1[11:8]

                   {1,0x3D, 0x66}, // BCpw_T2

                   {1,0x3F, 0xEB}, // BCpw_T3

                   {1,0x40, 0x96}, // BCpw_T3[11:8]

                   {1,0x41, 0x70}, // BCpw_T4

                   {1,0x42, 0x8E}, // BCpw_T5

                   {1,0x43, 0xFD}, // BCpw_T5[11:8]

                   {1,0x44, 0x8E}, // BCpw_T6

                   {1,0x45, 0x8E}, // BCpw_T7

                   {1,0x46, 0xFF}, // BCpw_T7[11:8]

                   {1,0x47, 0x8E}, // BCpw_T8

                   {1,0x48, 0x8E}, // BCpw_T9

                   {1,0x49, 0xFF}, // BCpw_T9[11:8]

                   {1,0x4A, 0x8E}, // BCpw_TF

                   {1,0x4B, 0x0F}, // BCpw_TF[11:8]

 

                   // BC GT HFR1 & 2

                   {1,0x80, 0x06}, // [3:2] BC_gt_HFR1[1:0], [1:0] BC_gt_HFR2[1:0]

 

                   // HFR1 Gamma

                   {1,0xFE, 0x74},

                   {1,0x00, 0xFF},

                   {1,0x01, 0x00},

                   {1,0x02, 0x0B},

                   {1,0x03, 0x0B},

                   {1,0x04, 0x0C},

                   {1,0x05, 0x0D},

                   {1,0x06, 0x0E},

                   {1,0x07, 0x0F},

                   {1,0x08, 0x10},

                   {1,0x09, 0x11},

                   {1,0x0A, 0x12},

                   {1,0x0B, 0x13},

                   {1,0x0C, 0x14},

 

                   // HFR2 Gamma

                   {1,0xFE, 0x71},

                   {1,0x00, 0xFF},

                   {1,0x01, 0x00},

                   {1,0x02, 0x15},

                   {1,0x03, 0x15},

                   {1,0x04, 0x16},

                   {1,0x05, 0x17},

                   {1,0x06, 0x18},

                   {1,0x07, 0x19},

                   {1,0x08, 0x1A},

                   {1,0x09, 0x1B},

                   {1,0x0A, 0x1C},

                   {1,0x0B, 0x1D},

                   {1,0x0C, 0x1E},

 

                   // HDR 0設定

                   {1,0xFE, 0x79},

                   // 5100 點

                   {1,0x00, 0x02}, // BC_HDR_T1

                   {1,0x01, 0x00},

                   {1,0x02, 0x3C},

                   {1,0x03, 0x03},

                   {1,0x04, 0xA0},

                   {1,0x05, 0x07},

                   {1,0x06, 0xB8},

                   {1,0x07, 0x0C},

                   {1,0x08, 0xBA},

                   {1,0x09, 0x0C},

                   {1,0x0A, 0xAA},

                   {1,0x0B, 0x10},

                   {1,0x0C, 0x34},

                   {1,0x0D, 0x15},

                   {1,0x0E, 0xAA},

                   {1,0x0F, 0x1A},

                   {1,0x10, 0xFF},

                   {1,0x11, 0x1F},

                   {1,0x12, 0xFF},

                   {1,0x13, 0x1F},

 

                   // BC Gamma點

                   {1,0x14, 0xFF}, // BCgt_HDR_hfr0_T8~T1_en

                   {1,0x15, 0x00}, // BCgt_HDR_hfr0_T9_en

 

                   {1,0x16, 0x1F}, // BCgt_HDR_hfr0_T0

                   {1,0x17, 0x1F}, // BCgt_HDR_hfr0_T1

                   {1,0x18, 0x20}, // BCgt_HDR_hfr0_T2

                   {1,0x19, 0x21}, // BCgt_HDR_hfr0_T3

                   {1,0x1A, 0x22}, // BCgt_HDR_hfr0_T4

                   {1,0x1B, 0x23}, // BCgt_HDR_hfr0_T5

                   {1,0x1C, 0x24}, // BCgt_HDR_hfr0_T6

                   {1,0x1D, 0x25}, // BCgt_HDR_hfr0_T7

                   {1,0x1E, 0x26}, // BCgt_HDR_hfr0_T8

                   {1,0x1F, 0x27}, // BCgt_HDR_hfr0_T9

                   {1,0x20, 0x28},  // BCgt_HDR_hfr0_TF*/

 

 

        // 取消顯示

                   {1,0xFE, 0x00},

                   {2,0x51, 0x0F,0xFF},

 

                  {1,0x29, 0x00} ,// Enter display on (實際為關閉顯示，不過原始指令是關閉顯示)

 

                  //Pin Function Software control

                  {1,0xFE, 0x42},

                // {1,0xA0, 0x03},

                // {1,0xA1, 0x12},

                // {1,0xA2, 0x00},

                // {1,0xA3, 0x00},

                  {1,0xA4, 0x00}, //SEL_BIST***ENG_BIST***  00

 

 

 

                  {1,0xFE, 0x97}, // PATTERN GEN setting

                  {1,0x00, 0x00}, // Pattern gen Enable

              {1,0x01, 0x09}, // Pattern select

                // {1,0x02, 0x01},  //01

                // {1,0x03, 0x00},

                // {1,0x04, 0x01},

                //  {1,0x04, 0x01},

 

                //  {1,0x10, 0x00}, //Auto pattern

                //  {1,0x11, 0x01}, //Auto pattern

                //  {1,0x12, 0x02}, // Auto pattern

                //  {1,0x13, 0x03},

                //  {1,0x14, 0x04},

                //  {1,0x15, 0x05},

                //  {1,0x16, 0x06},

                //  {1,0x17, 0x07},

                //  {1,0x18, 0x08},

                //  {1,0x19, 0x09},

                //  {1,0x1A, 0x0A}, //1F

                //  {1,0x1B, 0x0B},

                //  {1,0x1C, 0x0C},

                //  {1,0x1D, 0x0D},

                //  {1,0x1F, 0x0F},

 

 

 

                //  進入Bist mode後可以透過以下流程實現可調灰階

                //0197h=0x1C //切換pattern可調灰階的圖

            //  {1,0x36, 0xFF}, //R Gray Level

            //  {1,0x37, 0xFF}, //G Gray Level

           //   {1,0x38, 0xFF}, //B Gray Level

 

 

 

                   {1,0xFE, 0x4F},

                   {1,0x00, 0x11},

 

                   {1,0xFE, 0x50},

                   {1,0x95, 0x00},

                   {1,0x96, 0x00},

                   {1,0x97, 0x00},

                   {1,0x98, 0x00},

                   {1,0x99, 0x0F},

                   {1,0x9A, 0xFF},

                //  {1,0xFE, 0x00},

                    {0xFF,0, 0},

};

 

#endif /* SRC_RM69C00_H_ */