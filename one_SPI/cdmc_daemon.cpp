// cdmc_daemon.cpp
// g++ -O2 -Wall cdmc_daemon.cpp -o cdmc_daemon
// sudo ./cdmc_daemon
//
// ★ 命令定義「以 PC 端 RunClustering3 為主」★
//   PC 送出 2-byte frame = [ txBytes[0]=命令 , txBytes[1]=值 ]
//   NX 每收到一個有效命令、且把對應動作做完後，
//   必須把「收到的同一組 2 bytes 原樣回傳」當作 ACK。
//   PC 端 UART_cmd_RX 會比對 rxBytes[0]==txBytes[0] && rxBytes[1]==txBytes[1]
//
//   對應 RunClustering3：
//     txBytes[0]=0x00, txBytes[1]=0x01   reset            -> 軟重置
//     txBytes[0]=0x01, txBytes[1]=0x01   ready send bin    -> ./uart 收 bin
//     txBytes[0]=0x02, txBytes[1]=0x01   write FLASH       -> ./SPIwrite
//     txBytes[0]=0x03, txBytes[1]=0x01   CDMC BMP          -> ./cdmc_bin_to_bmp
//
//   ★ 新增:顯示單張圖 (txBytes[1] = 灰階值 1~255) ★
//     txBytes[0]=0x04, txBytes[1]=gray   顯示 紅色 灰階 gray 的圖
//     txBytes[0]=0x05, txBytes[1]=gray   顯示 綠色 灰階 gray 的圖
//     txBytes[0]=0x06, txBytes[1]=gray   顯示 藍色 灰階 gray 的圖
//   注意:gray 是「十進位」灰階值,例如灰階 20 -> txBytes[1] = 20 (0x14)
//        ACK 回傳的第 2 byte 即為同一個 gray，PC 端比對不變。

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

// 顯示單張圖時的輸出資料夾 (BMP 會渲染到這裡)
static const char*   SHOW_DIR  = "./show";

// 是否在渲染完後自動把 BMP 顯示到螢幕。
//   1 = 渲染 + 顯示
//   0 = 只渲染、存檔，不顯示 (目前設定)
#define ENABLE_DISPLAY 0
static const char*   FB_DEV    = "/dev/fb0";          // framebuffer 裝置

// ─── 命令 = RunClustering3 的 txBytes[0] ───────────
static const uint8_t CMD_RESET     = 0x00;  // reset
static const uint8_t CMD_UART_RECV = 0x01;  // ready send bin
static const uint8_t CMD_SPI_WRITE = 0x02;  // write FLASH
static const uint8_t CMD_FLASH2BMP = 0x03;  // CDMC BMP (全部灰階/顏色)

// ★ 新增:顯示單張 (val = 灰階) ★
static const uint8_t CMD_SHOW_R    = 0x04;  // 顯示紅色, val = 灰階
static const uint8_t CMD_SHOW_G    = 0x05;  // 顯示綠色, val = 灰階
static const uint8_t CMD_SHOW_B    = 0x06;  // 顯示藍色, val = 灰階

static const uint8_t EXPECT_VALUE  = 0x01;  // 00~03 的 txBytes[1] 固定 0x01

// Reset 是否真的重開機。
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

// ─── 顯示單張圖:渲染指定 color/gray 的 BMP，再(可選)顯示 ──
//   color = 'R' / 'G' / 'B'
//   gray  = 灰階值 (1~255)
//   回傳 render 的 exit code (0 = 成功)。顯示失敗不視為致命。
static int run_show(char color, uint8_t gray) {
    // 1) 從 Flash 讀資料，只渲染 color + gray 這一張
    //    (daemon 本身已是 root，system() 會繼承 root，--flash 可正常讀 FT4222)
    char cmd[256];
    std::snprintf(cmd, sizeof(cmd),
                  "./cdmc_bin_to_bmp --flash %s --color %c --gray %d",
                  SHOW_DIR, color, (int)gray);
    int rc = run_cmd("RENDER", cmd);
    if (rc != 0) {
        fprintf(stderr, "[ERR ] render failed (code=%d)\n", rc);
        return rc;
    }

    // 2) 顯示產生的 BMP。檔名規則對齊 cdmc_bin_to_bmp：CDMC_render_<C>_g%03d.bmp
#if ENABLE_DISPLAY
    char img[256];
    std::snprintf(img, sizeof(img), "%s/CDMC_render_%c_g%03d.bmp",
                  SHOW_DIR, color, (int)gray);

    // 先關掉上一張，再以背景方式顯示這一張，避免 daemon 被 viewer 卡住
    //  (此處用 fbi 顯示到 framebuffer；若你的環境用別的顯示方式，改這兩行即可)
    system("pkill -x fbi 2>/dev/null");
    char dcmd[512];
    std::snprintf(dcmd, sizeof(dcmd),
                  "fbi -d %s -T 1 -noverbose -a %s >/dev/null 2>&1 &",
                  FB_DEV, img);
    run_cmd("DISPLAY", dcmd);
#endif

    return 0;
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
    fprintf(stderr, "Show dir  : %s\n", SHOW_DIR);
    fprintf(stderr, "Protocol  : [CMD VALUE]，動作完成後回傳同一組 2 bytes 當 ACK\n");
    fprintf(stderr, "  00 01 = Reset (軟重置)\n");
    fprintf(stderr, "  01 01 = UART 接收\n");
    fprintf(stderr, "  02 01 = SPI 燒錄\n");
    fprintf(stderr, "  03 01 = Flash -> BMP (全部)\n");
    fprintf(stderr, "  04 gg = 顯示 R 灰階 gg (gg=1~255)\n");
    fprintf(stderr, "  05 gg = 顯示 G 灰階 gg (gg=1~255)\n");
    fprintf(stderr, "  06 gg = 顯示 B 灰階 gg (gg=1~255)\n\n");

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

        uint8_t cmd = frame[0];   // = txBytes[0]
        uint8_t val = frame[1];   // = txBytes[1]

        fprintf(stderr, "[CMD ] cmd=%02X val=%02X\n", cmd, val);

        switch (cmd) {
        case CMD_RESET:                       // reset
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

        case CMD_UART_RECV:                   // ready send bin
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

        case CMD_SPI_WRITE:                   // write FLASH
            run_cmd("SPI_WRITE", "./SPIwrite test.bin");
            delay_before_ack();
            send_ack(fd, frame);              // 燒錄完成後回 ACK
            break;

        case CMD_FLASH2BMP:                   // CDMC BMP (全部灰階/顏色)
            run_cmd("FLASH2BMP",
                "./cdmc_bin_to_bmp --flash ./bmp");
            delay_before_ack();
            send_ack(fd, frame);              // 轉檔完成後回 ACK
            break;

        // ★ 新增:顯示單張 (val = 灰階 1~255) ★
        case CMD_SHOW_R:                      // 顯示紅色
        case CMD_SHOW_G:                      // 顯示綠色
        case CMD_SHOW_B:                      // 顯示藍色
        {
            char color = (cmd == CMD_SHOW_R) ? 'R'
                       : (cmd == CMD_SHOW_G) ? 'G'
                       :                       'B';

            if (val < 1) {  // 灰階有效範圍 1~255；0 視為異常但仍回 ACK 讓 PC 知道收到
                fprintf(stderr, "[WARN] gray=0 out of range (1~255)，仍嘗試渲染\n");
            }

            fprintf(stderr, "[ACT ] Show %c gray=%d\n", color, (int)val);
            run_show(color, val);             // 渲染 + (可選)顯示

            delay_before_ack();
            send_ack(fd, frame);              // 動作完成後回傳同一組 2 bytes
            break;
        }

        default:
            // 不在命令表內：不回 ACK，讓 PC 端能察覺異常
            fprintf(stderr, "[WARN] unknown cmd 0x%02X (no ack)\n", cmd);
            break;
        }
    }
    return 0;
}