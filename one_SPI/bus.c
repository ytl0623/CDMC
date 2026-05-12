





/*
gcc -o my_bus bus.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
	
	
sudo ./my_bus	

*/




#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include "ftd2xx.h"
#include "libft4222.h"

// 定義一個從 Linux 物理路徑轉換為 FTDI LocId 的輔助函數
// 路徑範例: "1-1.4" (Bus 1, Port 1, Sub-port 4)
uint32_t GetLocIdFromPath(const char* targetPath, FT_DEVICE_LIST_INFO_NODE* devList, DWORD numDevs) {
    // 在 Linux D2XX 中，LocId 通常由 Bus (高位) 和 Port 路徑 (低位) 組成
    // 但最保險的方法是遍歷清單，尋找符合該物理路徑特徵的裝置
    // 注意：libftd2xx 在 Linux 上內部會處理這個轉換。
    
    // 這裡我們示範如何打印出清單讓使用者比對，
    // 在實務中，你可以讀取 /sys/bus/usb/devices/ 內容來自動匹配
    return 0; // 僅作為結構參考
}

int main() {
    FT_STATUS ftStatus;
    DWORD numDevs = 0;
    FT_DEVICE_LIST_INFO_NODE *devInfo = NULL;

    // 1. 建立裝置清單
    ftStatus = FT_CreateDeviceInfoList(&numDevs);
    if (ftStatus != FT_OK || numDevs == 0) {
        printf("未偵測到任何 FTDI 裝置或建立清單失敗。\n");
        return 1;
    }

    devInfo = (FT_DEVICE_LIST_INFO_NODE*)malloc(sizeof(FT_DEVICE_LIST_INFO_NODE) * numDevs);
    FT_GetDeviceInfoList(devInfo, &numDevs);

    printf("系統偵測到以下 FTDI 裝置路徑：\n");
    printf("------------------------------------------------------------\n");
    printf("Index | Location ID | Serial Number | Description\n");
    for (DWORD i = 0; i < numDevs; i++) {
        printf(" [%d]  | 0x%08X   | %-13s | %s\n", 
               (int)i, (unsigned int)devInfo[i].LocId, 
               devInfo[i].SerialNumber, devInfo[i].Description);
    }
    printf("------------------------------------------------------------\n");

    // --- 方法二：模擬從物理路徑鎖定 ---
    // 假設你查到插在某個孔的 LocId 永遠是 0x1041 (對應 Linux 某個 Bus-Port)
    unsigned int targetLocId = 0;
    
    printf("請輸入目標 Location ID (十六進位，例如 1041): 0x");
    if(scanf("%x", &targetLocId) != 1) return 1;

    FT_HANDLE ftHandle = NULL;
    // 使用 Location ID 開啟
    ftStatus = FT_OpenEx((PVOID)(uintptr_t)targetLocId, FT_OPEN_BY_LOCATION, &ftHandle);

    if (ftStatus == FT_OK) {
        printf("\n>>> 成功開啟裝置 0x%X\n", targetLocId);

        // 初始化 FT4222 I2C Master
        FT4222_STATUS ft4222Status = FT4222_I2CMaster_Init(ftHandle, 100);
        if (ft4222Status == FT4222_OK) {
            printf("I2C Master 初始化成功 (100kbps)\n");

            // 執行 I2C 讀寫邏輯 (同你原本的 code)
            uint8_t slaveAddr = 0x21;
            uint8_t writeData[] = {0x00, 0xAB, 0xCD};
            uint16_t bytesTransferred = 0;

            ft4222Status = FT4222_I2CMaster_Write(ftHandle, slaveAddr, writeData, sizeof(writeData), &bytesTransferred);
            if (ft4222Status == FT4222_OK) {
                printf("寫入成功: %d 封包\n", bytesTransferred);
            }

            // 讀取範例
            uint8_t readData[2] = {0};
            ft4222Status = FT4222_I2CMaster_Read(ftHandle, slaveAddr, readData, sizeof(readData), &bytesTransferred);
            if (ft4222Status == FT4222_OK) {
                printf("讀取結果: 0x%02X, 0x%02X\n", readData[0], readData[1]);
            }
        } else {
            printf("FT4222 初始化失敗: %d\n", ft4222Status);
        }

        // 關閉
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        printf("裝置已安全關閉。\n");
    } else {
        printf("開啟失敗！在 Linux 下請檢查是否具有 sudo 權限或 udev rule 設定。\n");
    }

    free(devInfo);
    return 0;
}
