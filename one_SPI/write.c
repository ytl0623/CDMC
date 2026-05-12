#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>      // 亂數種子用
#include <sys/time.h> 
#include "ftd2xx.h"
#include "libft4222.h"

#define CMD_READ_ID        0x9F  // JEDEC ID
#define CMD_WREN           0x06
#define CMD_READ_STATUS    0x05
#define CMD_CHIP_ERASE     0x60  
#define CMD_PAGE_PROG      0x02
#define CMD_READ_DATA      0x03

#define PAGE_SIZE          256
#define TEST_PAGES         32768  // 總計 8MB
#define TOTAL_SIZE_BYTES   (TEST_PAGES * (uint32_t)PAGE_SIZE)

// 取得當前時間（秒）
double get_time_sec() {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec + (double)tv.tv_usec / 1000000.0;
}

// 等待 Flash 內部操作完成
void wait_flash_ready(FT_HANDLE ftHandle) {
    uint8_t cmd = CMD_READ_STATUS;
    uint8_t status = 0;
    uint16_t sz;
    do {
        FT4222_SPIMaster_SingleWrite(ftHandle, &cmd, 1, &sz, FALSE);
        FT4222_SPIMaster_SingleRead(ftHandle, &status, 1, &sz, TRUE);
        usleep(500); 
    } while (status & 0x01);
}

int main(void) {
    FT_HANDLE ftHandle = NULL;
    uint16_t sz;
    uint8_t wren = CMD_WREN;
    uint32_t write_checksum = 0;
    uint32_t read_checksum = 0;
    double start_t, end_t;
    double erase_time, write_time, read_time;

    // 初始化亂數種子
    srand(time(NULL));

    // 配置記憶體存儲預期資料，以便後續比對
    uint8_t *expected_data = (uint8_t *)malloc(TOTAL_SIZE_BYTES);
    if (!expected_data) {
        printf("記憶體配置失敗！\n");
        return -1;
    }

    // 預先產生亂數資料
    for (uint32_t i = 0; i < TOTAL_SIZE_BYTES; i++) {
        expected_data[i] = (uint8_t)(rand() % 256);
    }

    if (FT_Open(0, &ftHandle) != FT_OK) return -1;
    FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_2, CLK_IDLE_LOW, CLK_LEADING, 0x01);

    // --- 1. 讀取 Flash ID ---
    uint8_t id_cmd = CMD_READ_ID;
    uint8_t id_buf[3];
    FT4222_SPIMaster_SingleWrite(ftHandle, &id_cmd, 1, &sz, FALSE);
    FT4222_SPIMaster_SingleRead(ftHandle, id_buf, 3, &sz, TRUE);
    
    printf("--- Flash 資訊 ---\n");
    printf("JEDEC ID: %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
    printf("------------------\n\n");

    printf("--- 開始執行 8MB 效能測試 (亂數資料 + 時間統計) ---\n");

    // --- 2. 全晶片擦除 ---
    printf("正在執行 Chip Erase (請稍候)... ");
    fflush(stdout);
    start_t = get_time_sec();
    
    FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
    uint8_t erase_cmd = CMD_CHIP_ERASE;
    FT4222_SPIMaster_SingleWrite(ftHandle, &erase_cmd, 1, &sz, TRUE);
    wait_flash_ready(ftHandle);
    
    end_t = get_time_sec();
    erase_time = end_t - start_t;
    printf("完成。耗時: %.2f 秒\n", erase_time);

    // --- 3. 寫入亂數資料 ---
    printf("正在寫入 8MB 亂數資料...\n");
    start_t = get_time_sec();
    
    for (uint32_t p = 0; p < TEST_PAGES; p++) {
        uint8_t tx_buf[4 + PAGE_SIZE];
        uint32_t addr = p * PAGE_SIZE;

        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);

        tx_buf[0] = CMD_PAGE_PROG;
        tx_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        tx_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
        tx_buf[3] = (uint8_t)(addr & 0xFF);

        for (int i = 0; i < PAGE_SIZE; i++) {
            uint8_t data = expected_data[addr + i];
            tx_buf[4 + i] = data;
            write_checksum += data;
        }

        FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + PAGE_SIZE, &sz, TRUE);
        wait_flash_ready(ftHandle);

        if (p % 4096 == 0) {
            printf("寫入進度: %d%% \r", (p * 100 / TEST_PAGES));
            fflush(stdout);
        }
    }
    
    end_t = get_time_sec();
    write_time = end_t - start_t;
    printf("寫入完成。耗時: %.2f 秒, 速度: %.2f KB/s\n", 
           write_time, (TOTAL_SIZE_BYTES / 1024.0) / write_time);

    // --- 4. 讀取與驗證 ---
    printf("正在讀取並驗證資料...\n");
    int total_match = 1;
    start_t = get_time_sec();

    for (uint32_t p = 0; p < TEST_PAGES; p++) {
        uint32_t addr = p * PAGE_SIZE;
        uint8_t read_cmd[4] = {
            CMD_READ_DATA,
            (uint8_t)((addr >> 16) & 0xFF),
            (uint8_t)((addr >> 8) & 0xFF),
            (uint8_t)(addr & 0xFF)
        };
        uint8_t rx_buf[PAGE_SIZE];

        FT4222_SPIMaster_SingleWrite(ftHandle, read_cmd, 4, &sz, FALSE);
        FT4222_SPIMaster_SingleRead(ftHandle, rx_buf, PAGE_SIZE, &sz, TRUE);

        for (int i = 0; i < PAGE_SIZE; i++) {
            read_checksum += rx_buf[i];
            if (rx_buf[i] != expected_data[addr + i]) {
                total_match = 0;
            }
        }

        if (p % 4096 == 0) {
            printf("驗證進度: %d%% \r", (p * 100 / TEST_PAGES));
            fflush(stdout);
        }
    }
    
    end_t = get_time_sec();
    read_time = end_t - start_t;
    printf("讀取完成。耗時: %.2f 秒, 速度: %.2f KB/s\n", 
           read_time, (TOTAL_SIZE_BYTES / 1024.0) / read_time);

    // --- 5. 最終總結 ---
    printf("\n====================================\n");
    printf("Flash ID:       %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
    printf("寫入 Checksum:  0x%08X\n", write_checksum);
    printf("讀取 Checksum:  0x%08X\n", read_checksum);
    printf("------------------------------------\n");
    printf("擦除時間: %10.2f 秒\n", erase_time);
    printf("寫入時間: %10.2f 秒 (平均 %.2f KB/s)\n", write_time, (TOTAL_SIZE_BYTES / 1024.0) / write_time);
    printf("讀取時間: %10.2f 秒 (平均 %.2f KB/s)\n", read_time, (TOTAL_SIZE_BYTES / 1024.0) / read_time);
    printf("------------------------------------\n");
    
    if (write_checksum == read_checksum && total_match) {
        printf("驗證結果: [ PASS ]\n");
    } else {
        printf("驗證結果: [ FAIL ]\n");
    }
    printf("====================================\n");

    free(expected_data);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return 0;
}
