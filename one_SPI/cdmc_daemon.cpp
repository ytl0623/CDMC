// cdmc_daemon.cpp
// g++ -O2 -Wall cdmc_daemon.cpp -o cdmc_daemon
// sudo ./cdmc_daemon
//
// ★ 命令定義「以 PC 端 RunClustering3 為主」★
//   PC 送出 2-byte frame = [ txBytes[0]=命令 , txBytes[1]=值 ]
//   NX 每收到一個有效命令、且把對應動作做完後，
//   必須把「收到的同一組 2 bytes 原樣回傳」當作 ACK。
//
//   對應 RunClustering3：
//     txBytes[0]=0x00, txBytes[1]=0x01   reset            -> 軟重置
//     txBytes[0]=0x01, txBytes[1]=0x01   ready send bin    -> ./uart 收 bin
//     txBytes[0]=0x02, txBytes[1]=0x01   write FLASH       -> ./SPIwrite
//     txBytes[0]=0x03, txBytes[1]=0x01   CDMC BMP          -> ./cdmc_bin_to_bmp
//
//   ★★ 顯示流程改為「先累積 R/G/B 灰階，最後一次合併顯示」★★
//     txBytes[0]=0x04, txBytes[1]=gray   記錄 R_val = gray  (不顯示，只回 ACK)
//     txBytes[0]=0x05, txBytes[1]=gray   記錄 G_val = gray  (不顯示，只回 ACK)
//     txBytes[0]=0x06, txBytes[1]=gray   記錄 B_val = gray，
//                                        並用 (R_val, G_val, B_val) 三個各自的灰階
//                                        合併成一張白畫面，直接顯示到螢幕，再回 ACK
//
//   範例：PC 依序送  04 64 / 05 64 / 06 64  (64 = 100 十進位)
//         => 顯示 R=100, G=100, B=100 合併的畫面。
//         三個灰階可以不同，例如 04 50 / 05 80 / 06 64
//         => 顯示 R=80(0x50), G=128(0x80), B=100(0x64) 合併的畫面。
//
//   ※ 為什麼不用 --color W --gray N？
//     因為那會讓 R/G/B 三色「同一個灰階」。這裡三色灰階可不同，
//     所以呼叫 cdmc_bin_to_bmp 時用 --gray-r / --gray-g / --gray-b 分別指定。
//
// ★★ 顯示方式：cdmc_bin_to_bmp --fb 直接寫 /dev/fb0 ★★
//   (route 1：開機進桌面 -> 背景 stop gdm 讓 fb0 留著且不被桌面蓋 -> 再跑本 daemon)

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

// 顯示時的輸出資料夾 (--fb 模式下不寫檔，但 cdmc_bin_to_bmp 仍需要一個位置參數)
static const char*   SHOW_DIR  = "./show";

static const char*   FB_DEV    = "/dev/fb0";          // framebuffer 裝置

// 顯示前是否把 console 切到圖形模式 (KD_GRAPHICS)，避免游標/kernel 訊息蓋住畫面。
#define USE_VT_GRAPHICS 1

// ─── 命令 = RunClustering3 的 txBytes[0] ───────────
static const uint8_t CMD_RESET     = 0x00;  // reset
static const uint8_t CMD_UART_RECV = 0x01;  // ready send bin
static const uint8_t CMD_SPI_WRITE = 0x02;  // write FLASH
static const uint8_t CMD_FLASH2BMP = 0x03;  // CDMC BMP (全部灰階/顏色)

// ★ 顯示流程 (val = 灰階) ★
static const uint8_t CMD_SET_R     = 0x04;  // 記錄 R_val (不顯示)
static const uint8_t CMD_SET_G     = 0x05;  // 記錄 G_val (不顯示)
static const uint8_t CMD_SHOW_RGB  = 0x06;  // 記錄 B_val + 合併顯示 (R_val,G_val,B_val)

static const uint8_t EXPECT_VALUE  = 0x01;  // 00~03 的 txBytes[1] 固定 0x01

// Reset 是否真的重開機。
#define RESET_DOES_REBOOT 0

static void delay_before_ack() {
    //usleep(300 * 1000);   // 300ms：撐住 PC 字串版「關TX埠→開RX埠」的空窗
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

// ─── 回結果：成功 → 原樣 echo；失敗 → 第2 byte 改成 0xFF ───
//   ok=true  : 回 [cmd, val]   (= 原 frame，PC 比對成功)
//   ok=false : 回 [cmd, 0xFF]  (PC 收到就知道這命令執行失敗)
static bool send_result(int fd, const uint8_t* frame, bool ok) {
    uint8_t out[2] = { frame[0], ok ? frame[1] : (uint8_t)0xFF };
    bool sent = write_full(fd, out, 2);
    if (sent)
        fprintf(stderr, "[%s] reply %02X %02X\n",
                ok ? "ACK " : "FAIL", out[0], out[1]);
    else
        fprintf(stderr, "[ERR ] reply failed\n");
    return sent;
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

// ─── 合併顯示：R_val / G_val / B_val 三個各自灰階，合併成白畫面直接上螢幕 ──
//   呼叫 cdmc_bin_to_bmp 的 --color W + --gray-r/--gray-g/--gray-b (三色各自灰階)。
//   gray 0 代表該通道不亮(黑);1~255 為正常灰階。
//   回傳 exit code (0 = 成功)。
static int run_show_rgb(uint8_t rVal, uint8_t gVal, uint8_t bVal) {
    // static bool gdm_stopped = false;
    // if (!gdm_stopped) {
    //     fprintf(stderr, "[ACT ] First show: stopping gdm to free framebuffer...\n");
    //     // gdm3 停不掉就退而求其次停 display-manager；都失敗也不擋後面
    //     run_cmd("STOP_GDM", "systemctl stop gdm3 || systemctl stop display-manager || true");
    //     sleep(2);            // 等 Xorg 放掉 fb0 (你的機器停 gdm 後 fb0 會保留)
    //     gdm_stopped = true;
    // }
    
    char cmd[384];
#if USE_VT_GRAPHICS
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc_bin_to_bmp test.bin %s --color W "
        "--gray-r %d --gray-g %d --gray-b %d --fb --fbdev %s --vt",
        SHOW_DIR, (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc_bin_to_bmp test.bin %s --color W "
        "--gray-r %d --gray-g %d --gray-b %d --fb --fbdev %s",
        SHOW_DIR, (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#endif

    int rc = run_cmd("RENDER+SHOW(RGB-merge)", cmd);
    if (rc != 0) {
        fprintf(stderr, "[ERR ] render/show failed (code=%d)\n", rc);
        return rc;
    }
    return 0;
}

// ─── 主迴圈 ──────────────────────────────────────
int main() {
    if (geteuid() != 0) {
        fprintf(stderr, "[ERR] 需要 sudo 執行\n");
        return 1;
    }

    fprintf(stderr, "===== CDMC Control Daemon =====\n");

    if (chdir(WORK_DIR) != 0) {
        fprintf(stderr, "[ERR] cd %s: %s\n", WORK_DIR, strerror(errno));
        return 1;
    }

    int fd = open_serial();
    if (fd < 0) return 1;
    fprintf(stderr, "[OK] Listening...\n");

    // ★ 累積三通道灰階的狀態 (預設 0 = 該通道黑) ★
    uint8_t R_val = 0;
    uint8_t G_val = 0;
    uint8_t B_val = 0;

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
            fprintf(stderr, "[ACT ] Closing UART, running ./uart ...\n");
            close(fd);
            {
                int rc = run_cmd("UART_RECV", "./uart");
                fd = open_serial();
                if (fd < 0) {
                    fprintf(stderr, "[FATAL] Cannot reopen %s\n", PORT);
                    return 1;
                }
                delay_before_ack();
                send_result(fd, frame, rc == 0);   // 失敗回 FF
            }
            fprintf(stderr, "[OK  ] Listening again...\n");
            break;

        case CMD_SPI_WRITE:                   // write FLASH
        {
            int rc = run_cmd("SPI_WRITE", "./SPIwrite test.bin");
            delay_before_ack();
            send_result(fd, frame, rc == 0);   // 燒錄失敗回 FF
            break;
        }

        case CMD_FLASH2BMP:                   // CDMC BMP (全部灰階/顏色)
        {
            int rc = run_cmd("FLASH2BMP", "./cdmc_bin_to_bmp test.bin ./bmp");
            delay_before_ack();
            send_result(fd, frame, rc == 0);   // 轉檔失敗回 FF
            break;
        }

        case CMD_SET_R:
            R_val = val;
            fprintf(stderr, "[ACT ] Set R_val=%d (不顯示)\n", (int)R_val);
            delay_before_ack();
            send_ack(fd, frame);
            break;

        case CMD_SET_G:
            G_val = val;
            fprintf(stderr, "[ACT ] Set G_val=%d (不顯示)\n", (int)G_val);
            delay_before_ack();
            send_ack(fd, frame);
            break;

        case CMD_SHOW_RGB:
        {
            B_val = val;
            fprintf(stderr, "[ACT ] Show MERGE  R=%d  G=%d  B=%d\n",
                    (int)R_val, (int)G_val, (int)B_val);
            int rc = run_show_rgb(R_val, G_val, B_val);   // 渲染 + 顯示

            delay_before_ack();
            send_result(fd, frame, rc == 0);   // 顯示失敗(含 fb0 開不起來)回 FF

            R_val = 0; G_val = 0; B_val = 0;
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