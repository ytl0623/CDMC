// cdmc_daemon.cpp
// g++ -O2 -Wall cdmc_daemon.cpp -o cdmc_daemon
// sudo ./cdmc_daemon
//
// ★ 命令定義「以 PC 端 RunClustering3 為主」★
//   PC 送出 2-byte frame = [ txBytes[0]=命令 , txBytes[1]=值(固定 0x01) ]
//   NX 每收到一個有效命令、且把對應動作做完後，
//   必須把「收到的同一組 2 bytes 原樣回傳」當作 ACK。
//   PC 端 UART_cmd_RX 會比對 rxBytes[0]==txBytes[0] && rxBytes[1]==txBytes[1]
//
//   對應 RunClustering3：
//     txBytes[0]=0x00, txBytes[1]=0x01  reset            -> 軟重置
//     txBytes[0]=0x01, txBytes[1]=0x01  ready send bin    -> ./uart 收 bin
//     txBytes[0]=0x02, txBytes[1]=0x01  write FLASH       -> ./SPIwrite
//     txBytes[0]=0x03, txBytes[1]=0x01  CDMC BMP          -> ./cdmc_bin_to_bmp

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cstdlib>

#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <sys/wait.h>
#include <sys/reboot.h>
#include <signal.h>

// ─── 設定 ─────────────────────────────────────────
static const char*   PORT      = "/dev/ttyUSB0";
static const speed_t BAUD      = B3000000;            // 與 uart2.cpp 一致
static const char*   WORK_DIR  = "/home/auo/Desktop/CDMC/one_SPI";

// ─── 命令 = RunClustering3 的 txBytes[0] ───────────
static const uint8_t CMD_RESET     = 0x00;  // reset
static const uint8_t CMD_UART_RECV = 0x01;  // ready send bin
static const uint8_t CMD_SPI_WRITE = 0x02;  // write FLASH
static const uint8_t CMD_FLASH2BMP = 0x03;  // CDMC BMP

static const uint8_t EXPECT_VALUE  = 0x01;  // RunClustering3 的 txBytes[1] 固定 0x01

// Reset 是否真的重開機。RunClustering3 是連續送四步，建議維持 0(軟重置)。
#define RESET_DOES_REBOOT 0

static void delay_before_ack() {
    usleep(300 * 1000);   // 300ms：撐住 PC 字串版「關TX埠→開RX埠」的空窗
}

// ─── 開 UART ────────────────────────────────────
static int open_serial() {
    int fd = open(PORT, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        fprintf(stderr, "[ERR] open %s: %s\n", PORT, strerror(errno));
        return -1;
    }
    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) { close(fd); return -1; }

    cfsetispeed(&tty, BAUD);
    cfsetospeed(&tty, BAUD);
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
    tty.c_cc[VMIN]  = 1;     // 至少讀到 1 byte 才返回
    tty.c_cc[VTIME] = 0;

    tcflush(fd, TCIOFLUSH);
    if (tcsetattr(fd, TCSANOW, &tty) != 0) { close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);

    // 清光殘留資料
    fcntl(fd, F_SETFL, O_NONBLOCK);
    uint8_t drain[256];
    while (read(fd, drain, sizeof(drain)) > 0) {}
    fcntl(fd, F_SETFL, 0);
    tcflush(fd, TCIOFLUSH);

    return fd;
}

// ─── 讀 N bytes (block until 收滿) ─────────────────
static bool read_full(int fd, uint8_t* buf, int n) {
    int got = 0;
    while (got < n) {
        int r = read(fd, buf + got, n - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] read: %s\n", strerror(errno));
            return false;
        }
        if (r == 0) continue;
        got += r;
    }
    return true;
}

// ─── 寫 N bytes (block until 送完) ─────────────────
static bool write_full(int fd, const uint8_t* buf, int n) {
    int sent = 0;
    while (sent < n) {
        int w = write(fd, buf + sent, n - sent);
        if (w < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] write: %s\n", strerror(errno));
            return false;
        }
        sent += w;
    }
    tcdrain(fd);   // 等所有 bytes 真的送出去，確保 PC 收得到
    return true;
}

// ─── 回 ACK：把收到的 2 bytes 原樣送回 PC ───────────
static bool send_ack(int fd, const uint8_t* frame) {
    bool ok = write_full(fd, frame, 2);
    if (ok)
        fprintf(stderr, "[ACK ] echo %02X %02X\n", frame[0], frame[1]);
    else
        fprintf(stderr, "[ERR ] echo failed\n");
    return ok;
}

// ─── 執行外部程式 ──────────────────────────────────
static int run_cmd(const char* desc, const char* cmd) {
    fprintf(stderr, "\n[RUN] %s -> %s\n", desc, cmd);
    int rc = system(cmd);
    if (rc == -1) {
        fprintf(stderr, "[ERR] system() failed\n");
        return -1;
    }
    if (WIFEXITED(rc)) {
        int code = WEXITSTATUS(rc);
        fprintf(stderr, "[END] %s exit code = %d\n", desc, code);
        return code;
    }
    fprintf(stderr, "[ERR] %s abnormal termination\n", desc);
    return -1;
}

// ─── 主迴圈 ──────────────────────────────────────
int main() {
    if (geteuid() != 0) {
        fprintf(stderr, "[ERR] 需要 sudo 執行\n");
        return 1;
    }

    fprintf(stderr, "===== CDMC Control Daemon =====\n");
    fprintf(stderr, "Port      : %s @ 3 Mbps\n", PORT);
    fprintf(stderr, "Work dir  : %s\n", WORK_DIR);
    fprintf(stderr, "Protocol  : [CMD VALUE]，動作完成後回傳同一組 2 bytes 當 ACK\n");
    fprintf(stderr, "  00 01 = Reset (軟重置)\n");
    fprintf(stderr, "  01 01 = UART 接收\n");
    fprintf(stderr, "  02 01 = SPI 燒錄\n");
    fprintf(stderr, "  03 01 = Flash -> BMP\n\n");

    if (chdir(WORK_DIR) != 0) {
        fprintf(stderr, "[ERR] cd %s: %s\n", WORK_DIR, strerror(errno));
        return 1;
    }

    int fd = open_serial();
    if (fd < 0) return 1;
    fprintf(stderr, "[OK] Listening...\n");

    while (true) {
        uint8_t frame[2];
        if (!read_full(fd, frame, 2)) {
            close(fd);
            sleep(1);
            fd = open_serial();
            if (fd < 0) { sleep(5); continue; }
            continue;
        }

        uint8_t cmd = frame[0];   // = RunClustering3 txBytes[0]
        uint8_t val = frame[1];   // = RunClustering3 txBytes[1]

        fprintf(stderr, "[CMD ] cmd=%02X val=%02X\n", cmd, val);

        switch (cmd) {
        case CMD_RESET:                       // RunClustering3: reset
            fprintf(stderr, "[ACT ] Reset\n");
            tcflush(fd, TCIOFLUSH);           // 清空殘留資料
#if RESET_DOES_REBOOT
            delay_before_ack();
            send_ack(fd, frame);              // 先回 ACK 再重開機
            close(fd);
            sleep(1);
            sync();
            reboot(RB_AUTOBOOT);
            return 0;                         // 不會到這
#else
            delay_before_ack(); 
            send_ack(fd, frame);              // 軟重置：daemon 保持運作
#endif
            break;

        case CMD_UART_RECV:                   // RunClustering3: ready send bin
            // 必須先 close fd，讓 ./uart 能 open 同一個 device
            fprintf(stderr, "[ACT ] Closing UART, running ./uart ...\n");
            close(fd);
            run_cmd("UART_RECV", "./uart");
            // PC 端是在 Uart_bin_Main 之後才讀 ACK，所以重開後才回
            fd = open_serial();
            if (fd < 0) {
                fprintf(stderr, "[FATAL] Cannot reopen %s\n", PORT);
                return 1;
            }
            delay_before_ack();
            send_ack(fd, frame);
            fprintf(stderr, "[OK  ] Listening again...\n");
            break;

        case CMD_SPI_WRITE:                   // RunClustering3: write FLASH
            run_cmd("SPI_WRITE", "./SPIwrite test.bin");
            delay_before_ack();
            send_ack(fd, frame);              // 燒錄完成後回 ACK
            break;

        case CMD_FLASH2BMP:                   // RunClustering3: CDMC BMP
            run_cmd("FLASH2BMP",
                "./cdmc_bin_to_bmp --flash ./bmp");
            delay_before_ack();
            send_ack(fd, frame);              // 轉檔完成後回 ACK
            break;

        default:
            // 不在 RunClustering3 命令表內：不回 ACK，讓 PC 端能察覺異常
            fprintf(stderr, "[WARN] unknown cmd 0x%02X (no ack)\n", cmd);
            break;
        }
    }
    return 0;
}