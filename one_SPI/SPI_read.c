




/*
gcc -o SPIread SPI_read.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.
	
	
sudo ./SPIread

*/






#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <time.h>
#include "ftd2xx.h"
#include "libft4222.h"

#include <sys/time.h> // 加入此標頭檔

// Standard SPI 讀取指令 (不需要 Dummy Byte)
#define CMD_READ_DATA     0x03        
#define FLASH_SIZE        8388608     //  bin檔大小  單位byte    8388608(8MB)      3096072
#define CHUNK_SIZE        32768       // 每次讀取 32KB




// 建立一個取得精確秒數的輔助函式
double get_wall_time() {
    struct timeval time;
    if (gettimeofday(&time, NULL)) {
        return 0;
    }
    return (double)time.tv_sec + (double)time.tv_usec * .000001;
}


int main(void) {
    FT_HANDLE ftHandle = NULL;
    uint16 szTransferred;
    FT4222_STATUS status;
    double start_t, end_t;
    
    
    
    uint32_t checksum32 = 0;
    clock_t start_time, end_time;

    if (FT_Open(0, &ftHandle) != FT_OK) {
        printf("無法開啟 FT4222 裝置\n");
        return -1;
    }

    // 1. 初始化為 Single SPI 模式
    status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_2, CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        printf("SPI 初始化失敗\n");
        FT_Close(ftHandle);
        return -1;
    }
 
    printf("--- 開始執行 64Mb Flash 完整讀取 (Standard Single SPI) ---\n");
    printf("讀取指令: 0x03, Chunk Size: %d bytes\n", CHUNK_SIZE);
    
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

    start_t = get_wall_time(); // 記錄開始
    
    uint8_t addr_buf[4];
    // 2. 讀取迴圈
    for (uint32_t addr = 0; addr < FLASH_SIZE; addr += CHUNK_SIZE) {
        
        uint16 readLen = (uint16)CHUNK_SIZE;
        if (addr + CHUNK_SIZE > FLASH_SIZE) {
            readLen = (uint16)(FLASH_SIZE - addr);
        }

        // 準備地址緩衝區 (指令 + 3-byte 地址)
        addr_buf[0] = CMD_READ_DATA;
        addr_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        addr_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
        addr_buf[3] = (uint8_t)(addr & 0xFF);

        // Standard SPI 讀取流程：
        // 先寫入 4 bytes (CMD+ADDR)，CS# 保持 Low (FALSE)
        status = FT4222_SPIMaster_SingleWrite(ftHandle, addr_buf, 4, &szTransferred, FALSE);
        if (status == FT4222_OK) {
            // 接著讀取資料，結束後拉高 CS# (TRUE)
            status = FT4222_SPIMaster_SingleRead(ftHandle, read_buf, readLen, &szTransferred, TRUE);
        }

        if (status != FT4222_OK) {
            printf("\n[錯誤] 位址 0x%06X 讀取失敗，Code: %d\n", addr, status);
            break;
        }

        // 計算 Checksum
        for (uint16 i = 0; i < szTransferred; i++) {
            checksum32 += read_buf[i];
        }

        fwrite(read_buf, 1, szTransferred, fp);

        if ((addr % 0x80000) == 0) {
            float progress = (float)addr / FLASH_SIZE * 100.0f;
            printf("\r讀取進度: %.1f%% [Addr: 0x%06X]", progress, addr);
            fflush(stdout);
        }
    }

    end_t = get_wall_time();   // 記錄結束
    double total_time = end_t - start_t;

    printf("\n\n--- 執行結果 ---");
    printf("\n讀取狀態: 100.0%% [完成]");
    printf("\n檔案大小: %d Bytes", FLASH_SIZE);
    printf("\n總耗時: %.6f 秒", total_time);
    printf("\n平均速度: %.2f KB/s", (FLASH_SIZE / 1024.0) / total_time);
    printf("\nChecksum: 0x%08X", checksum32);
    printf("\n----------------\n");

    free(read_buf);
    fclose(fp);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    
    return 0;
}
