/*
gcc -o write_bin write_bin.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

sudo ./write_bin CDMC_Full_Bin_Format_0512.bin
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
#define CMD_QUAD_READ_6B 0x6B   /* QSPI 讀回驗證用 */

#define PAGE_SIZE        256
#define FLASH_SIZE       0x800000   /* 8 MB */
#define CHUNK_SIZE       32768      /* 驗證時每次讀 32 KB */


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
        // usleep(200);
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

    /* flash 容量先不擋，等讀到 JEDEC ID 後再判斷 */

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

        /* JEDEC ID byte[2] = density code，Flash 容量 = 2^density bytes */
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
    double erase_time, write_time, verify_time;
    uint32_t write_checksum = 0, read_checksum = 0;

    /* ════════════════════════════════════════════════
     * STEP 1: Chip Erase
     * ════════════════════════════════════════════════ */
    printf("STEP 1/3  Chip Erase (請稍候)... ");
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
     * STEP 2: Page Program
     * ════════════════════════════════════════════════ */
    printf("STEP 2/3  寫入 %ld bytes...\n", file_size);
    start_t = get_time_sec();

    for (uint32_t p = 0; p < total_pages; p++) {
        uint32_t addr      = p * PAGE_SIZE;
        uint16_t data_len  = (uint16_t)PAGE_SIZE;
        /* 最後一頁可能不足 256 bytes */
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
            write_checksum += file_buf[addr + i];
        }

        FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + data_len, &sz, TRUE);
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
    printf("\r寫入完成: 100%% [Page %u / %u]                    \n", total_pages, total_pages);
    printf("耗時: %.2f 秒, 速度: %.2f KB/s\n",
           write_time, (file_size / 1024.0) / write_time);

    /* ════════════════════════════════════════════════
     * STEP 3: 讀回驗證 (QSPI 快速讀取)
     * ════════════════════════════════════════════════ */
    printf("STEP 3/3  讀回驗證 (QSPI)...\n");

    /* 切換成 QSPI 模式 */
    FT4222_SPIMaster_Init(ftHandle,
                          SPI_IO_QUAD, CLK_DIV_2,
                          CLK_IDLE_LOW, CLK_LEADING, 0x01);
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);

    uint8_t *read_buf = (uint8_t *)malloc(CHUNK_SIZE);
    if (!read_buf) { printf("[錯誤] malloc 失敗\n"); goto cleanup; }

    int verify_ok = 1;
    start_t = get_time_sec();

    for (uint32_t addr = 0; addr < (uint32_t)file_size; addr += CHUNK_SIZE) {
        uint16_t readLen = (uint16_t)CHUNK_SIZE;
        if (addr + CHUNK_SIZE > (uint32_t)file_size)
            readLen = (uint16_t)(file_size - addr);

        uint8_t write_buf[5] = {
            CMD_QUAD_READ_6B,
            (uint8_t)((addr >> 16) & 0xFF),
            (uint8_t)((addr >>  8) & 0xFF),
            (uint8_t)( addr        & 0xFF),
            0x00    /* Dummy Byte */
        };
        uint32 transferred;
        status = FT4222_SPIMaster_MultiReadWrite(
            ftHandle, read_buf, write_buf,
            5, 0, readLen, &transferred);

        if (status != FT4222_OK) {
            printf("\n[錯誤] 驗證讀取失敗，位址 0x%06X (code=%d)\n", addr, status);
            verify_ok = 0;
            break;
        }

        for (uint32_t i = 0; i < transferred; i++) {
            read_checksum += read_buf[i];
            if (read_buf[i] != file_buf[addr + i]) {
                printf("\n[MISMATCH] 位址 0x%06X: 寫 0x%02X 讀 0x%02X\n",
                       addr + i, file_buf[addr + i], read_buf[i]);
                verify_ok = 0;
            }
        }

        if ((addr % 0x80000) == 0) {
            printf("\r驗證中: %3d%% [Addr: 0x%06X]",
                   (int)(addr * 100 / file_size), addr);
            fflush(stdout);
        }
    }

    end_t = get_time_sec();
    verify_time = end_t - start_t;
    printf("\r驗證完成: 100%%                              \n");
    printf("耗時: %.2f 秒, 速度: %.2f KB/s\n",
           verify_time, (file_size / 1024.0) / verify_time);

    /* ── 完成後拉高 CS ── */
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_HIGH);
    {
        uint8_t dummy[5] = {0}; uint32 dt;
        FT4222_SPIMaster_MultiReadWrite(ftHandle, dummy, dummy, 5, 0, 0, &dt);
    }

    /* ── 最終報告 ── */
    printf("\n====================================\n");
    printf("寫入檔案  : %s (%ld bytes)\n", bin_path, file_size);
    printf("寫入 CRC  : 0x%08X\n", write_checksum);
    printf("讀回 CRC  : 0x%08X\n", read_checksum);
    printf("------------------------------------\n");
    printf("擦除時間  : %8.2f 秒\n", erase_time);
    printf("寫入時間  : %8.2f 秒 (%.2f KB/s)\n",
           write_time, (file_size / 1024.0) / write_time);
    printf("驗證時間  : %8.2f 秒 (%.2f KB/s)\n",
           verify_time, (file_size / 1024.0) / verify_time);
    printf("------------------------------------\n");

    if (verify_ok && (write_checksum == read_checksum))
        printf("驗證結果  : [ PASS ]\n");
    else
        printf("驗證結果  : [ FAIL ]\n");
    printf("====================================\n");

cleanup:
    free(read_buf);
    free(file_buf);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return 0;
}