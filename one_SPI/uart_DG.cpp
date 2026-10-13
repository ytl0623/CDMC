/*
高速：57600, 115200, 230400, 460800, 921600 bps

sudo g++ -O3 -Wall uart_DG.cpp -o uart_DG -lpthread
sudo ./uart_DG



	
*/





#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cmath>

#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <sys/time.h>

static const long     FILE_BYTES  = 4608L;          // 純資料大小   = 3096072L;                  //153L           3840
static const char*    OUT_FILE    = "DG.bin";        // "ClusteringResult_ALL.bin"             "test.bin"         "DG.bin"
static const speed_t  BAUD_SPEED  = B3000000;
static const int      ROUNDS      = 1;
// ─── 固定參數 ──────────────────────────────────────────────────────────────
static const char*    PORT        = "/dev/ttyUSB0";
static const long     TOTAL_BYTES = FILE_BYTES + 4;    // 含末尾 4-byte CheckSum
static const int      BUF_SIZE    = 8192;
// ──────────────────────────────────────────────────────────────────────────

static double now_sec()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return tv.tv_sec + tv.tv_usec * 1e-6;
}

static int open_serial(const char* port)
{
    int fd = open(port, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        fprintf(stderr, "[錯誤] 無法開啟 %s: %s\n", port, strerror(errno));
        return -1;
    }

    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        fprintf(stderr, "[錯誤] tcgetattr: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    cfsetispeed(&tty, BAUD_SPEED);
    cfsetospeed(&tty, BAUD_SPEED);

    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |=  CS8;
    tty.c_cflag &= ~CRTSCTS;
    tty.c_cflag |=  CREAD | CLOCAL;

    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);
    tty.c_oflag &= ~OPOST;

    tty.c_cc[VMIN]  = 1;
    tty.c_cc[VTIME] = 0;

    // 套用設定前先清空（舊設定下可能有殘留資料）
    tcflush(fd, TCIOFLUSH);

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        fprintf(stderr, "[錯誤] tcsetattr: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    // 套用新設定後再清空一次（確保乾淨）
    tcflush(fd, TCIOFLUSH);

    // 以非阻塞方式把驅動 FIFO 裡殘留的位元組全部丟棄
    // （tcflush 只清 kernel buffer，USB 晶片內部 FIFO 可能還有資料）
    {
        uint8_t drain[256];
        fcntl(fd, F_SETFL, O_NONBLOCK);        // 暫時切成非阻塞
        while (read(fd, drain, sizeof(drain)) > 0) {}  // 讀光為止
        fcntl(fd, F_SETFL, 0);                 // 切回阻塞
        tcflush(fd, TCIOFLUSH);                // 最後再清一次
    }

    printf("[OK] UART 暫存已清空\n");
    return fd;
}


//   1. 完整接收 TOTAL_BYTES 到 raw_buf（邊收邊顯示進度）
//   2. raw_buf[0 .. FILE_BYTES-1] 寫入 test.bin
//   3. 對 raw_buf[0 .. FILE_BYTES-1] 計算 checksum
//   4. raw_buf[FILE_BYTES .. FILE_BYTES+3] 解析為接收到的 checksum
//   5. 比對兩者
static bool receive_one_round(int fd, FILE* fout, int round,
                               uint8_t* raw_buf, double* out_sec)
{
    // ── 步驟 1：接收 ──────────────────────────────────────────
    long   total_rx = 0;
    double t_start  = now_sec();

    while (total_rx < TOTAL_BYTES) {
        long need = TOTAL_BYTES - total_rx;
        int  ask  = (need < BUF_SIZE) ? (int)need : BUF_SIZE;

        int n = read(fd, raw_buf + total_rx, ask);
        if (n < 0) {
            fprintf(stderr, "\n[錯誤] read: %s\n", strerror(errno));
            return false;
        }
        if (n == 0) continue;

        total_rx += n;

        // 進度顯示
        double elapsed  = now_sec() - t_start;
        double progress = (double)total_rx / TOTAL_BYTES * 100.0;
        double speed_kb = (total_rx / 1024.0) / fmax(elapsed, 0.001);
        printf("\r  Round %3d/%d | 進度: %5.1f%% | 已收: %7ld/%ld bytes | 速度: %.1f KB/s   ", round, ROUNDS, progress, total_rx, TOTAL_BYTES, speed_kb);             
        fflush(stdout);
    }

    *out_sec = now_sec() - t_start;
    printf("\n");

    // ── 步驟 2：寫入 DG.bin ─────────────────────────────────
    rewind(fout);
    size_t written = fwrite(raw_buf, 1, FILE_BYTES, fout);
    fflush(fout);
    if ((long)written != FILE_BYTES) {
        fprintf(stderr, "  [錯誤] 寫入檔案不完整: %zu / %ld bytes\n", written, FILE_BYTES);
        return false;
    }

    // ── 步驟 3：計算 checksum ─────────────────────────────────
    uint32_t calc_checksum = 0;
    for (long i = 0; i < FILE_BYTES; i++) {
        calc_checksum += raw_buf[i];
    }

    // ── 步驟 4：解析接收到的 checksum（小端序）───────────────
    uint32_t recv_checksum =
          (uint32_t)raw_buf[FILE_BYTES + 0]
        | (uint32_t)raw_buf[FILE_BYTES + 1] << 8
        | (uint32_t)raw_buf[FILE_BYTES + 2] << 16
        | (uint32_t)raw_buf[FILE_BYTES + 3] << 24;

    // ── 步驟 5：比對 ──────────────────────────────────────────
    bool ok = (calc_checksum == recv_checksum);
    printf("  CheckSum 計算=0x%08X 接收=0x%08X  %s  (%.2f 秒, %.2f KB/s)\n",calc_checksum, recv_checksum,ok ? "OK" : "FAIL",*out_sec,(FILE_BYTES / 1024.0) / fmax(*out_sec, 0.001));
           
    return ok;
}

int main()
{
    printf("資料大小: %ld bytes        Output: %s              \n", FILE_BYTES,OUT_FILE);

    int fd = open_serial(PORT);
    if (fd < 0) return 1;
    printf("[OK] 已開啟 %s\n", PORT);

    FILE* fout = fopen(OUT_FILE, "wb");
    if (!fout) {
        fprintf(stderr, "[錯誤] 無法建立 %s: %s\n", OUT_FILE, strerror(errno));
        close(fd);
        return 1;
    }

    // 一次性配置接收緩衝區（TOTAL_BYTES = 3096076 bytes，約 3 MB）
    uint8_t* raw_buf = new uint8_t[TOTAL_BYTES];
    if (!raw_buf) {
        fprintf(stderr, "[錯誤] 記憶體配置失敗\n");
        fclose(fout);
        close(fd);
        return 1;
    }

    int    pass_count  = 0;
    int    fail_count  = 0;
    double total_sec   = 0.0;
 

    for (int i = 1; i <= ROUNDS; i++) {
        double round_sec = 0.0;
        bool ok = receive_one_round(fd, fout, i, raw_buf, &round_sec);
        total_sec += round_sec;
        if (ok) pass_count++; else fail_count++;
    }

    delete[] raw_buf;
    fclose(fout);
    close(fd);

    printf("成功: %d           失敗: %d\n",    pass_count, fail_count);
    printf("平均每輪: %.2f 秒\n", total_sec / ROUNDS);
    
     

    return (fail_count == 0) ? 0 : 1;
}



