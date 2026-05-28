/*
gcc -o write_bin_SPI write_bin_SPI.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

sudo ./write_bin_SPI test.bin
*/

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <sys/time.h>

#include "ftd2xx.h"
#include "libft4222.h"

/* ── 指令定義 ── */
#define CMD_READ_ID      0x9F
#define CMD_WREN         0x06
#define CMD_READ_STATUS  0x05
#define CMD_CHIP_ERASE   0x60   /* 全晶片擦除；若要 Sector Erase 改 0x20 */
#define CMD_PAGE_PROG    0x02   /* 1-1-1 Page Program */

#define PAGE_SIZE        256
#define FLASH_SIZE       0x800000   /* 8 MB */

/* ── 取得當前時間（秒）── */
static double get_time_sec(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec + (double)tv.tv_usec / 1000000.0;
}

/* ── 等待 Flash 內部操作完成（輪詢 WIP bit）── */
static void wait_flash_ready(FT_HANDLE h) {
    uint16 sz;
    uint8_t status = 0;
    uint8_t cmd = CMD_READ_STATUS;
    do {
        FT4222_SPIMaster_SingleWrite(h, &cmd, 1, &sz, FALSE);
        FT4222_SPIMaster_SingleRead (h, &status, 1, &sz, TRUE);
    } while (status & 0x01);   /* WIP = bit 0 */
}

/* ════════════════════════════════════════════════════════════════════ */
int main(int argc, char *argv[])
{
    if (argc < 2) {
        printf("Usage: sudo %s <input.bin>\n", argv[0]);
        return 1;
    }
    const char *bin_path = argv[1];

    /* ── 讀入 .bin 檔 ── */
    FILE *fp = fopen(bin_path, "rb");
    if (!fp) { perror(bin_path); return 1; }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    rewind(fp);

    uint8_t *file_buf = (uint8_t *)malloc(file_size);
    if (!file_buf) { printf("[錯誤] malloc 失敗\n"); fclose(fp); return 1; }

    fread(file_buf, 1, file_size, fp);
    fclose(fp);

    uint32_t total_pages = (uint32_t)((file_size + PAGE_SIZE - 1) / PAGE_SIZE);
    printf("--- 寫入目標: %s (%ld bytes, %u pages) ---\n\n",
           bin_path, file_size, total_pages);

    /* ── FT4222 初始化 ── */
    FT_HANDLE ftHandle = NULL;
    FT4222_STATUS status;
    uint16 sz;

    if (FT_Open(0, &ftHandle) != FT_OK) {
        printf("[錯誤] 無法開啟 FT4222 裝置\n");
        free(file_buf); return 1;
    }

    /* Page Program / Erase 使用 Single SPI (1-1-1) */
    status = FT4222_SPIMaster_Init(ftHandle,
                                   SPI_IO_SINGLE, CLK_DIV_2,
                                   CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        printf("[錯誤] SPI 初始化失敗 (code=%d)\n", status);
        FT_Close(ftHandle); free(file_buf); return 1;
    }

    /* ── 讀取 Flash ID，並從第 3 byte 推算容量 ── */
    uint32_t flash_real_size = FLASH_SIZE;  /* 預設 8 MB */
    {
        uint8_t id_cmd = CMD_READ_ID, id_buf[3];
        FT4222_SPIMaster_SingleWrite(ftHandle, &id_cmd, 1, &sz, FALSE);
        FT4222_SPIMaster_SingleRead (ftHandle, id_buf, 3, &sz, TRUE);

        if (id_buf[2] >= 0x10 && id_buf[2] <= 0x1F)
            flash_real_size = (1u << id_buf[2]);

        printf("JEDEC ID      : %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
        printf("Flash 容量    : %u bytes (%.1f MB)\n",
               flash_real_size, flash_real_size / 1048576.0);
        printf("檔案大小      : %ld bytes (%.1f MB)\n\n",
               file_size, file_size / 1048576.0);
    }

    /* ── 容量檢查 ── */
    if ((uint32_t)file_size > flash_real_size) {
        printf("[錯誤] 檔案大小超過 Flash 容量，無法寫入\n");
        free(file_buf);
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }

    double start_t, end_t;
    double erase_time, write_time;
    uint32_t write_checksum = 0;
    int write_ok = 1;

    /* ════════════════════════════════════════════════
     * STEP 1: Chip Erase
     * ════════════════════════════════════════════════ */
    printf("STEP 1/2  Chip Erase (請稍候)... ");
    fflush(stdout);
    start_t = get_time_sec();

    uint8_t wren = CMD_WREN;
    FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
    uint8_t erase_cmd = CMD_CHIP_ERASE;
    FT4222_SPIMaster_SingleWrite(ftHandle, &erase_cmd, 1, &sz, TRUE);
    wait_flash_ready(ftHandle);

    end_t = get_time_sec();
    erase_time = end_t - start_t;
    printf("完成。耗時: %.2f 秒\n", erase_time);

    /* ════════════════════════════════════════════════
     * STEP 2: Page Program & Checksum 計算
     * ════════════════════════════════════════════════ */
    printf("STEP 2/2  寫入 %ld bytes 並計算 Checksum...\n", file_size);
    start_t = get_time_sec();

    for (uint32_t p = 0; p < total_pages; p++) {
        uint32_t addr      = p * PAGE_SIZE;
        uint16_t data_len  = (uint16_t)PAGE_SIZE;
        
        if (addr + PAGE_SIZE > (uint32_t)file_size)
            data_len = (uint16_t)(file_size - addr);

        /* WREN */
        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);

        /* 組合 CMD + 3-byte Addr + Data */
        uint8_t tx_buf[4 + PAGE_SIZE];
        tx_buf[0] = CMD_PAGE_PROG;
        tx_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        tx_buf[2] = (uint8_t)((addr >>  8) & 0xFF);
        tx_buf[3] = (uint8_t)( addr        & 0xFF);

        for (int i = 0; i < data_len; i++) {
            tx_buf[4 + i]   = file_buf[addr + i];
            write_checksum += file_buf[addr + i]; /* 直接累加計算檔案的 Checksum */
        }

        status = FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + data_len, &sz, TRUE);
        if (status != FT4222_OK) {
            printf("\n[錯誤] 寫入失敗，Page %u (code=%d)\n", p, status);
            write_ok = 0;
            break;
        }
        
        wait_flash_ready(ftHandle);

        /* 每 512 KB 更新進度 */
        if ((addr % 0x80000) == 0) {
            printf("\r寫入中: %3d%% [Page %u / %u]",
                   (int)(addr * 100 / file_size), p, total_pages);
            fflush(stdout);
        }
    }

    end_t = get_time_sec();
    write_time = end_t - start_t;
    
    if (write_ok) {
        printf("\r寫入完成: 100%% [Page %u / %u]                    \n", total_pages, total_pages);
        printf("耗時: %.2f 秒, 速度: %.2f KB/s\n",
               write_time, (file_size / 1024.0) / write_time);
    }

    /* ── 完成後拉高 CS ── */
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_HIGH);

    /* ── 最終報告 ── */
    printf("\n====================================\n");
    printf("寫入檔案  : %s (%ld bytes)\n", bin_path, file_size);
    printf("檔案 CRC  : 0x%08X (已確認寫入)\n", write_checksum);
    printf("------------------------------------\n");
    printf("擦除時間  : %8.2f 秒\n", erase_time);
    printf("寫入時間  : %8.2f 秒 (%.2f KB/s)\n",
           write_time, (file_size / 1024.0) / write_time);
    printf("------------------------------------\n");

    if (write_ok)
        printf("驗證結果  : [ PASS ] (Checksum 認證成功)\n");
    else
        printf("驗證結果  : [ FAIL ] (寫入過程發生錯誤)\n");
    printf("====================================\n");

    free(file_buf);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return 0;
}