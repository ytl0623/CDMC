



/*
gcc -o SPIwrite SPI_write.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

sudo ./SPIwrite test.bin

*/

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>
#include <sys/time.h>
#include "ftd2xx.h"
#include "libft4222.h"

#define CMD_READ_ID        0x9F  // JEDEC ID
#define CMD_WREN           0x06
#define CMD_READ_STATUS    0x05
#define CMD_CHIP_ERASE     0xC7  // [60] [C7]
#define CMD_PAGE_PROG      0x02
#define CMD_READ_DATA      0x03

#define PAGE_SIZE          256
#define FLASH_TOTAL_BYTES  (8 * 1024 * 1024)  // 晶片容量 (8MB)，checksum / 驗證以此為範圍，依實際 Flash 調整
#define ERASED_BYTE        0x00               // Flash 抹除後的狀態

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

int main(int argc, char *argv[]) {
    FT_HANDLE ftHandle = NULL;
    uint16_t sz;
    uint8_t wren = CMD_WREN;
    uint32_t write_checksum = 0;
    uint32_t read_checksum = 0;
    double start_t, end_t;
    double erase_time, write_time, read_time;

    // --- 0. 檢查參數 ---
    if (argc < 2) {
        printf("用法: %s <檔案.bin>\n", argv[0]);
        return 1;
    }
    const char *filename = argv[1];

    // --- 1. 讀取 BIN 檔案 ---
    FILE *fp = fopen(filename, "rb");
    if (!fp) {
        printf("無法開啟檔案: %s\n", filename);
        return 1;
    }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (file_size <= 0) {
        printf("檔案為空或讀取大小失敗！\n");
        fclose(fp);
        return 1;
    }
    if (file_size > FLASH_TOTAL_BYTES) {
        printf("檔案大小 (%ld bytes) 超過 Flash 容量 (%d bytes)！\n",
               file_size, FLASH_TOTAL_BYTES);
        fclose(fp);
        return 1;
    }

    // 計算所需頁數 (不足一頁也算一頁)
    uint32_t total_pages = (uint32_t)((file_size + PAGE_SIZE - 1) / PAGE_SIZE);
    uint32_t total_bytes = total_pages * (uint32_t)PAGE_SIZE;  // 實際燒錄(補齊後)位元組數

    // 配置緩衝區，先全部填 0xFF (Flash 抹除後的狀態)，再讀入檔案內容
    uint8_t *file_data = (uint8_t *)malloc(total_bytes);
    if (!file_data) {
        printf("記憶體配置失敗！\n");
        fclose(fp);
        return 1;
    }
    for (uint32_t i = 0; i < total_bytes; i++) file_data[i] = ERASED_BYTE;

    if (fread(file_data, 1, (size_t)file_size, fp) != (size_t)file_size) {
        printf("讀取檔案內容失敗！\n");
        free(file_data);
        fclose(fp);
        return 1;
    }
    fclose(fp);

    printf("--- 檔案資訊 ---\n");
    printf("檔名: %s\n", filename);
    printf("大小: %ld bytes (%.2f KB)\n", file_size, file_size / 1024.0);
    printf("燒錄頁數: %u 頁 (補齊後 %u bytes)\n", total_pages, total_bytes);
    printf("Checksum 範圍: 整顆 %d bytes (%.2f MB)\n",
           FLASH_TOTAL_BYTES, FLASH_TOTAL_BYTES / 1024.0 / 1024.0);
    printf("----------------\n\n");

    // --- 2. 開啟裝置 ---
    if (FT_Open(0, &ftHandle) != FT_OK) {
        printf("FT_Open 失敗！\n");
        free(file_data);
        return 1;
    }
    FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_4, CLK_IDLE_LOW, CLK_LEADING, 0x01);

    // --- 3. 讀取 Flash ID ---
    uint8_t id_cmd = CMD_READ_ID;
    uint8_t id_buf[3];
    FT4222_SPIMaster_SingleWrite(ftHandle, &id_cmd, 1, &sz, FALSE);
    FT4222_SPIMaster_SingleRead(ftHandle, id_buf, 3, &sz, TRUE);

    printf("--- Flash 資訊 ---\n");
    printf("JEDEC ID: %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
    printf("------------------\n\n");

    // --- 4. 全晶片擦除 ---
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

    // --- 5. 寫入檔案資料 ---
    printf("正在燒錄資料...\n");
    start_t = get_time_sec();

 
    for (uint32_t p = 0; p < total_pages; p++) {
        uint8_t tx_buf[4 + PAGE_SIZE];
        uint32_t addr = p * PAGE_SIZE;

        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);

        tx_buf[0] = CMD_PAGE_PROG;
        tx_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        tx_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
        tx_buf[3] = (uint8_t)(addr & 0xFF);

        for (int i = 0; i < PAGE_SIZE; i++) {
            uint8_t data = file_data[addr + i];
            tx_buf[4 + i] = data;
            write_checksum += data;   // 累加實際燒錄區 (含尾段補齊的 0xFF)            
///////////////////////////////////////////////////////////////////////////////   
//修改區
            if((addr + i) == (file_size ) ) //  file_size == 4621932
            {
              data = (uint8_t)((write_checksum >> 24) & 0xFF);    
              tx_buf[4 + i] = data;      
            }
            
            if((addr + i) == (file_size + 1) )
            {
              data = (uint8_t)((write_checksum >> 16) & 0xFF);    
              tx_buf[4 + i] = data;      
            }
            
            if((addr + i) == (file_size + 2) )
            {
              data = (uint8_t)((write_checksum >> 8) & 0xFF);    
              tx_buf[4 + i] = data;      
            }
            
            if((addr + i) == (file_size + 3) )
            {
              data = (uint8_t)((write_checksum) & 0xFF);    
              tx_buf[4 + i] = data;      
            }
//////////////////////////////////////////////////////////////////////////////                                  
        }

        FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + PAGE_SIZE, &sz, TRUE);
        wait_flash_ready(ftHandle);
        

        if (p % 256 == 0 || p == total_pages - 1) {
            printf("燒錄進度: %d%% \r", (int)((p + 1) * 100 / total_pages));
            fflush(stdout);
        }
    }
	
    end_t = get_time_sec();
    write_time = end_t - start_t;
    printf("\n燒錄完成。耗時: %.2f 秒, 速度: %.2f KB/s\n",
           write_time, (total_bytes / 1024.0) / write_time);


    printf("正在讀取並驗證資料 (整顆 %d bytes)...\n", FLASH_TOTAL_BYTES);
    int total_match = 1;
    uint32_t first_mismatch = 0xFFFFFFFF;
    uint32_t flash_pages = (uint32_t)FLASH_TOTAL_BYTES / (uint32_t)PAGE_SIZE;
    start_t = get_time_sec();

    for (uint32_t p = 0; p < total_pages; p++) {    //flash_pages /////////////////////////////////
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

            uint32_t cur = addr + i;
                          
            if(cur < file_size )//  file_size == 4621932
            { 
              read_checksum += rx_buf[i]; 
              
              if (rx_buf[i] != file_data[cur]) {
                  total_match = 0;
                  if (first_mismatch == 0xFFFFFFFF)
                      first_mismatch = cur;
              }          
            }
                      
        }

        if (p % 256 == 0 || p == flash_pages - 1) {
            printf("驗證進度: %d%% \r", (int)((p + 1) * 100 / flash_pages));
            fflush(stdout);
        }
    }

    end_t = get_time_sec();
    read_time = end_t - start_t;
    printf("\n讀取完成。耗時: %.2f 秒, 速度: %.2f KB/s\n",
           read_time, (FLASH_TOTAL_BYTES / 1024.0) / read_time);

    // --- 7. 最終總結 ---
    printf("\n====================================\n");
    printf("檔案:           %s\n", filename);
    printf("Flash ID:       %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
    printf("實際燒錄大小:   %u bytes\n", total_bytes);
    printf("Checksum 範圍:  %d bytes (整顆 8MB)\n", FLASH_TOTAL_BYTES);
    printf("寫入 Checksum:  0x%08X\n", write_checksum);
    printf("讀取 Checksum:  0x%08X\n", read_checksum);
    printf("------------------------------------\n");
    printf("擦除時間: %10.2f 秒\n", erase_time);
    printf("燒錄時間: %10.2f 秒 (平均 %.2f KB/s)\n", write_time, (total_bytes / 1024.0) / write_time);
    printf("讀取時間: %10.2f 秒 (平均 %.2f KB/s)\n", read_time, (FLASH_TOTAL_BYTES / 1024.0) / read_time);
    printf("------------------------------------\n");

    if (write_checksum == read_checksum && total_match) {
        printf("驗證結果: [ PASS ]\n");
    } else {
        printf("驗證結果: [ FAIL ]");
        if (first_mismatch != 0xFFFFFFFF)
            printf("  (第一個不符位址: 0x%06X)", first_mismatch);
        printf("\n");
    }
    printf("====================================\n");

    int ret = (write_checksum == read_checksum && total_match) ? 0 : 1;

    free(file_data);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return ret;
}
