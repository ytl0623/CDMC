/*
gcc -o my_read_bin read_bin.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
	
	
sudo ./my_read_bin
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
#include <time.h>
#include "ftd2xx.h"
#include "libft4222.h"

// MX25L 系列 3-byte Address QSPI 讀取指令
#define CMD_QUAD_READ_6B  0x6B        // 1-1-4 mode: 指令(1)+地址(3)+Dummy(1)
#define FLASH_SIZE        0x1000000   // 16MB (128Mb)
#define CHUNK_SIZE        32768       // 每次讀取 32KB

int main(void) {
    FT_HANDLE ftHandle = NULL;
    uint32 szTransferred;
    FT4222_STATUS status;
    
    // 初始化變數
    uint32_t checksum32 = 0;          // 儲存 32-bit Checksum
    clock_t start_time, end_time;     // 儲存時間戳記

    if (FT_Open(0, &ftHandle) != FT_OK) {
        printf("無法開啟 FT4222 裝置\n");
        return -1;
    }

    // 1. 初始化 QSPI
    status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_QUAD, CLK_DIV_2, CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        printf("SPI 初始化失敗\n");
        FT_Close(ftHandle);
        return -1;
    }

    // 在開始大批量讀取前， CS_ACTIVE_LOW    or   CS_ACTIVE_HIGH
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);
    printf("--- 開始執行 64Mb Flash 完整讀取 (3-byte Addr) ---\n");
    printf("Chunk Size: %d bytes\n", CHUNK_SIZE);
    
    FILE *fp = fopen("flash_dump.bin", "wb");
    if (!fp) {
        printf("無法建立檔案\n");
        return -1;
    }

    uint8_t *read_buf = (uint8_t *)malloc(CHUNK_SIZE);
    if (!read_buf) {
        fclose(fp);
        return -1;
    }

    // 記錄開始時間
    start_time = clock();
    
    uint8_t write_buf[5];

    // 2. 核心讀取迴圈
    for (uint32_t addr = 0; addr < FLASH_SIZE; addr += CHUNK_SIZE) {
        
        uint16 readLen = (uint16)CHUNK_SIZE;
        if (addr + CHUNK_SIZE > FLASH_SIZE) {
            readLen = (uint16)(FLASH_SIZE - addr);
        }

         
        write_buf[0] = CMD_QUAD_READ_6B;
        write_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        write_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
        write_buf[3] = (uint8_t)(addr & 0xFF);
        write_buf[4] = 0x00; // Dummy Byte

        status = FT4222_SPIMaster_MultiReadWrite(
            ftHandle, 
            read_buf, 
            write_buf, 
            5,               // singleWriteLen
            0,               // multiWriteLen
            readLen,         // multiReadLen
            &szTransferred
        );

        if (status != FT4222_OK) {
            printf("\n[錯誤] 位址 0x%06X 讀取失敗，Code: %d\n", addr, status);
            break;
        }

        // --- 計算 Checksum ---
        for (uint32_t i = 0; i < szTransferred; i++) {
            checksum32 += read_buf[i];
        }

        fwrite(read_buf, 1, szTransferred, fp);

        // 每 512KB 更新一次進度
        if ((addr % 0x80000) == 0) {
            float progress = (float)addr / FLASH_SIZE * 100.0f;
            printf("\r讀取中: %.1f%% [Addr: 0x%06X]", progress, addr);
            fflush(stdout);
        }
    }

    // 記錄結束時間並計算總耗時
    end_time = clock();
    double total_time = (double)(end_time - start_time) / CLOCKS_PER_SEC;

    printf("\n\n--- 執行結果 ---");
    printf("\n讀取狀態: 100.0%% [完成]");
    printf("\n檔案大小: %d Bytes", FLASH_SIZE);
    printf("\n總耗時  : %.3f 秒", total_time);
    printf("\n平均速度: %.2f KB/s", (FLASH_SIZE / 1024.0) / total_time);
    printf("\nChecksum: 0x%08X", checksum32);
    printf("\n----------------\n");

    free(read_buf);
    fclose(fp);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    
    return 0;
}
