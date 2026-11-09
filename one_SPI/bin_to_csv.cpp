

/*
 

sudo g++ -O3 -Wall bin_to_csv.cpp -o bin_to_csv  -lpthread
sudo ./bin_to_csv 


 
	
*/





#include <stdio.h>
#include <stdlib.h>

#define ROWS        3
#define COLS_FULL   1024
#define BITS_PER_VALUE 12
 

int RGB_Value_bin[ROWS][COLS_FULL];
 

 
/* ---------- 存成 DG.csv 格式 ---------- */
int SaveTableToCSV(const char *csvPath, int src[ROWS][COLS_FULL])
{
    FILE *fo = fopen(csvPath, "wb");   // "wb" 確保輸出 \r\n
    if (!fo) {
        perror("CSV 開檔失敗");
        return -1;
    }

    // 前 2 行 header
    for (int i = 0; i < 2; i++)
        fprintf(fo, "0,0,0,0,0,0,,,,,\r\n");

    // 1024 行資料: 0,0,0,0,0,0,,index,R,G,B
    for (int k = 0; k < COLS_FULL; k++) {
        fprintf(fo, "0,0,0,0,0,0,,%d,%d,%d,%d\r\n",
                k, src[0][k], src[1][k], src[2][k]);
    }

    fclose(fo);
    return 0;
}


int main(int argc, char *argv[])
{
    const char *filePath   = (argc > 1) ? argv[1] : "DG.bin";
    const char *outCsvPath = (argc > 2) ? argv[2] : "DG.csv";

    long totalBits  = (long)ROWS * COLS_FULL * BITS_PER_VALUE;
    long totalBytes = (totalBits + 7) / 8;

///////////////////////////////////////////////////////////////////////////
    FILE *fp = fopen(filePath, "rb");
    if (!fp) {
        perror("開檔失敗");
        return 1;
    }

    unsigned char *data = (unsigned char *)malloc(totalBytes);
    if (!data) {
        fprintf(stderr, "記憶體配置失敗\n");
        fclose(fp);
        return 1;
    }

    size_t readCount = fread(data, 1, totalBytes, fp);
    fclose(fp);

    if (readCount != (size_t)totalBytes) {
        fprintf(stderr, "檔案大小不符! 預期 %ld bytes, 實際讀到 %zu bytes\n",
                totalBytes, readCount);
        free(data);
        return 1;
    }

    // 檢查資料是否全為 0xFF 或全為 0x00 (無效數據拒絕轉檔)
    bool is_all_ff = true, is_all_zero = true;
    for (size_t i = 0; i < (size_t)totalBytes; i++) {
        if (data[i] != 0xFF) is_all_ff = false;
        if (data[i] != 0x00) is_all_zero = false;
    }
    if (is_all_ff) {
        fprintf(stderr, "[錯誤] %s 資料全為 0xFF (空白/損壞)，拒絕轉檔！\n", filePath);
        free(data);
        return 1;
    }
    if (is_all_zero) {
        fprintf(stderr, "[錯誤] %s 資料全為 0x00，拒絕轉檔！\n", filePath);
        free(data);
        return 1;
    }
///////////////////////////////////////////////////////////////////////////
    // 還原 1024 點 table (與前一版相同邏輯)
    long bitPos = 0;
    for (int j = 0; j < ROWS; j++) {
        for (int k = 0; k < COLS_FULL; k++) {
            int value = 0;
            for (int b = 0; b < BITS_PER_VALUE; b++) {
                long curBit = bitPos + b;
                long byteIndex = curBit / 8;
                int bitOffsetInByte = 7 - (int)(curBit % 8);
                int bit = (data[byteIndex] >> bitOffsetInByte) & 0x01;
                value = (value << 1) | bit;
            }
            RGB_Value_bin[j][k] = value;
            bitPos += BITS_PER_VALUE;
        }
    }
    free(data);

    printf("還原完成 (1024點),  ...\n\n");

    
    
    
     
    

    for (int j = 0; j < ROWS; j++) {
        printf("Channel %d 抽樣法: ", j);
        for (int k = 0; k < 20; k++) printf("%d ", RGB_Value_bin[j][k]);
        printf("\n");
    }


 

////////////////////////////////////////////////////////////////////////////////////////////////
//RGB_Value_bin[3][1024];
 
    if (SaveTableToCSV(outCsvPath, RGB_Value_bin) == 0)
        printf("已輸出 %s\n", outCsvPath);

    return 0;
}
