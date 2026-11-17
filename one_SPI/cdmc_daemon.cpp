// cdmc_daemon.cpp
// g++ -O2 -Wall -std=c++11 cdmc_daemon.cpp -o cdmc_daemon
// sudo ./cdmc_daemon

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/time.h>

#include "ft4222_lock.h"

struct Ft4222LockGuard {
    int  fd;
    bool set_env;

    explicit Ft4222LockGuard(const char* caller = "cdmc_daemon") : fd(-1), set_env(false) {
        fd = ft4222_lock_acquire(caller);
        if (fd >= 0) {
            setenv(FT4222_LOCK_ENV, "1", 1);
            set_env = true;
        }
    }

    ~Ft4222LockGuard() {
        if (set_env) {
            unsetenv(FT4222_LOCK_ENV);
        }
        ft4222_lock_release(fd);
    }
};

static const char*   PORT           = "/dev/ttyUSB0";
static const speed_t DEFAULT_BAUD   = B57600;
static const speed_t HIGH_BAUD      = B3000000;
static const char*   WORK_DIR       = "/home/auo/Desktop/CDMC/one_SPI";
static const char*   MAIN_PY_PATH   = "/home/auo/Desktop/CDMC/one_SPI/main.py";
static const char*   BMP_DIR        = "/home/auo/Desktop/CDMC/one_SPI/test";
static const char*   CDMC_FIFO_PATH = "/tmp/cdmc_cmd";
static const int     BMP_MIN        = 1;
static const int     BMP_MAX        = 255;

static const int     I2C_WRITE_TIMEOUT_SEC = 30;
static const int     POLL_TIMEOUT_MS       = 1000;

static const int     SERIAL_RETRY_MS     = 1000;
static const int     UART_REOPEN_WAIT_MS = 15000;

#define MAX_PANELS 2

static const uint8_t CMD_RESET          = 0x00;
static const uint8_t CMD_UART_RECV      = 0x01;
static const uint8_t CMD_SPI_WRITE      = 0x02;
static const uint8_t CMD_SET_BRIGHTNESS = 0x03;
static const uint8_t CMD_DEMURA         = 0x04; // 01:on / 00:off
static const uint8_t CMD_DG             = 0x05;
static const uint8_t CMD_OTP_CHECK      = 0x06; // auto_pipeline.sh all
static const uint8_t CMD_SHOW_COLOR_RGB = 0x46;

static const uint8_t CMD_SHOW_BMP       = 0x0A;
static const uint8_t CMD_ENTER_UPDATE   = 0x0B;

static const int     BRIGHTNESS_MIN     = 1;
static const int     BRIGHTNESS_MAX     = 5;

static bool g_demura_enabled = false;

// ─── 單調時鐘 ─────────────────────────────────────
static int64_t now_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void delay_before_ack() {
    usleep(300 * 1000);
}

// ─── 控制 GPU 補償模組 (透過 /tmp/cdmc_cmd FIFO) ─────────────
static bool notify_gpu_cdmc(bool enable) {
    // 必須使用 O_WRONLY | O_NONBLOCK，避免若 GPU 程式尚未啟動時造成 open 卡死阻塞
    // 加入短暫重試機制，避免在 GPU 模組重啟過程中因短暫 ENOENT/ENXIO 失敗
    int fifo_fd = -1;
    for (int retry = 0; retry < 5; retry++) {
        fifo_fd = open(CDMC_FIFO_PATH, O_WRONLY | O_NONBLOCK);
        if (fifo_fd >= 0) break;
        if (errno != ENOENT && errno != ENXIO) break;
        usleep(50 * 1000); // 50ms
    }

    if (fifo_fd < 0) {
        fprintf(stderr, "[WARN] 無法開啟 %s (%s)，GPU 補償主程式可能未運行！\n",
                CDMC_FIFO_PATH, strerror(errno));
        return false;
    }

    const char* msg = enable ? "cmd=1\n" : "cmd=0\n";
    ssize_t written = write(fifo_fd, msg, strlen(msg));
    close(fifo_fd);

    if (written > 0) {
        fprintf(stderr, "[FIFO] 已成功通知 GPU 補償模組: %s", msg);
        return true;
    } else {
        fprintf(stderr, "[ERR ] 寫入 %s 失敗: %s\n", CDMC_FIFO_PATH, strerror(errno));
        return false;
    }
}

// ─── 開啟 UART ────────────────────────────────────
static int open_serial(speed_t baud = DEFAULT_BAUD) {
    int fd = open(PORT, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        static int last_errno = 0;
        if (errno != last_errno) {
            fprintf(stderr, "[ERR] open %s: %s\n", PORT, strerror(errno));
            last_errno = errno;
        }
        return -1;
    }
    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) { close(fd); return -1; }

    cfsetispeed(&tty, baud);
    cfsetospeed(&tty, baud);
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

    tcflush(fd, TCIOFLUSH);
    if (tcsetattr(fd, TCSANOW, &tty) != 0) { close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);

    fcntl(fd, F_SETFL, O_NONBLOCK);
    uint8_t drain[256];
    while (read(fd, drain, sizeof(drain)) > 0) {}
    fcntl(fd, F_SETFL, 0);
    tcflush(fd, TCIOFLUSH);

    return fd;
}

// ─── 動態切換 UART Baudrate ───────────────────────
static bool set_serial_baud(int fd, speed_t baud) {
    if (fd < 0) return false;
    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        fprintf(stderr, "[ERR ] tcgetattr failed: %s\n", strerror(errno));
        return false;
    }

    cfsetispeed(&tty, baud);
    cfsetospeed(&tty, baud);

    tcflush(fd, TCIOFLUSH);
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        fprintf(stderr, "[ERR ] tcsetattr failed: %s\n", strerror(errno));
        return false;
    }
    tcflush(fd, TCIOFLUSH);

    // 清空暫存中的殘留資料
    fcntl(fd, F_SETFL, O_NONBLOCK);
    uint8_t drain[256];
    while (read(fd, drain, sizeof(drain)) > 0) {}
    fcntl(fd, F_SETFL, 0);
    tcflush(fd, TCIOFLUSH);

    return true;
}

// ══════════════════════════════════════════════════
//  UART 狀態（非阻塞管理）
// ══════════════════════════════════════════════════
static int     g_fd                 = -1;
static int64_t g_next_serial_try_ms = 0;
static bool    g_wait_logged        = false;

static void try_open_serial() {
    if (g_fd >= 0) return;
    if (now_ms() < g_next_serial_try_ms) return;
    g_next_serial_try_ms = now_ms() + SERIAL_RETRY_MS;

    int fd = open_serial(DEFAULT_BAUD);
    if (fd >= 0) {
        g_fd = fd;
        g_wait_logged = false;
        fprintf(stderr, "[OK  ] %s 已開啟 (Baudrate: 57600)\n", PORT);
    } else if (!g_wait_logged) {
        fprintf(stderr, "[WAIT] 等待 %s 出現...\n", PORT);
        g_wait_logged = true;
    }
}

static void drop_serial(const char* why) {
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
    fprintf(stderr, "[WARN] UART 關閉 (%s)，等待重新連接...\n", why);
    g_next_serial_try_ms = now_ms() + SERIAL_RETRY_MS;
    g_wait_logged = false;
}

// ─── 讀 / 寫 ─────────────────────────────────────
static bool read_full(int fd, uint8_t* buf, int n, int timeout_ms = 1000) {
    if (fd < 0) return false;
    int got = 0, zero_reads = 0;
    while (got < n) {
        struct pollfd pfd;
        pfd.fd      = fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, timeout_ms);
        if (pr < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] read_full poll 錯誤: %s\n", strerror(errno));
            return false;
        }
        if (pr == 0) {
            fprintf(stderr, "[ERR] read_full 超時 (%d ms 未收到剩餘資料，已收 %d/%d bytes)\n",
                    timeout_ms, got, n);
            return false;
        }
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fprintf(stderr, "[ERR] read_full poll 異常 (revents=0x%X)\n", pfd.revents);
            return false;
        }

        int r = read(fd, buf + got, n - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] read: %s\n", strerror(errno));
            return false;
        }
        if (r == 0) {
            if (++zero_reads > 50) {
                fprintf(stderr, "[ERR] read 連續回傳 0，判定斷線\n");
                return false;
            }
            usleep(10 * 1000);
            continue;
        }
        zero_reads = 0;
        got += r;
    }
    return true;
}

static bool write_full(int fd, const uint8_t* buf, int n) {
    if (fd < 0) return false;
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
    tcdrain(fd);
    return true;
}

static bool send_ack(int fd, const uint8_t* frame) {
    if (fd < 0) {
        fprintf(stderr, "[SKIP] UART 不在，略過 ack %02X %02X\n", frame[0], frame[1]);
        return false;
    }
    bool ok = write_full(fd, frame, 2);
    fprintf(stderr, ok ? "[ACK ] echo %02X %02X\n" : "[ERR ] echo failed\n",
            frame[0], frame[1]);
    return ok;
}

static bool send_result(int fd, const uint8_t* frame, bool ok) {
    if (fd < 0) {
        fprintf(stderr, "[SKIP] UART 不在，略過 reply (result=%d)\n", (int)ok);
        return false;
    }
    uint8_t out[2] = { frame[0], ok ? frame[1] : (uint8_t)0xFF };
    bool sent = write_full(fd, out, 2);
    if (sent)
        fprintf(stderr, "[%s] reply %02X %02X\n", ok ? "ACK " : "FAIL", out[0], out[1]);
    else
        fprintf(stderr, "[ERR ] reply failed\n");
    return sent;
}

// ─── 執行外部程式 ────────────────────────────────
static int run_cmd(const char* desc, const char* cmd, int timeout_sec = 15) {
    char wrapped_cmd[640];
    std::snprintf(wrapped_cmd, sizeof(wrapped_cmd),
                  "timeout --preserve-status -k 2 %d %s", timeout_sec, cmd);

    fprintf(stderr, "\n[RUN] %s -> %s\n", desc, wrapped_cmd);
    int rc = system(wrapped_cmd);
    if (rc == -1) { fprintf(stderr, "[ERR] system() failed\n"); return -1; }
    if (WIFEXITED(rc)) {
        int code = WEXITSTATUS(rc);
        if (code == 124 || code == 137 || code == 143)
            fprintf(stderr, "[ERR] %s 執行超時 (%d 秒強制中斷, code=%d)\n",
                    desc, timeout_sec, code);
        else
            fprintf(stderr, "[END] %s exit code = %d\n", desc, code);
        return code;
    }
    fprintf(stderr, "[ERR] %s abnormal termination\n", desc);
    return -1;
}

// ══════════════════════════════════════════════════
//  xrandr 偵測 (X server 層)
// ══════════════════════════════════════════════════
static char    g_xenv[512]       = "";
static bool    g_x_usable        = false;

static bool try_x_env(const char* disp, const char* xauth) {
    char cmd[768];
    if (xauth && xauth[0])
        std::snprintf(cmd, sizeof(cmd),
            "timeout 3 env DISPLAY=%.32s XAUTHORITY=%.320s xrandr --query 2>/dev/null",
            disp, xauth);
    else
        std::snprintf(cmd, sizeof(cmd),
            "timeout 3 env DISPLAY=%.32s xrandr --query 2>/dev/null", disp);

    FILE* p = popen(cmd, "r");
    if (!p) return false;

    char line[512];
    bool ok = false;
    while (fgets(line, sizeof(line), p))
        if (strncmp(line, "Screen ", 7) == 0) { ok = true; break; }
    while (fgets(line, sizeof(line), p)) {}
    pclose(p);

    if (ok) {
        if (xauth && xauth[0])
            std::snprintf(g_xenv, sizeof(g_xenv),
                          "DISPLAY=%.32s XAUTHORITY=%.320s", disp, xauth);
        else
            std::snprintf(g_xenv, sizeof(g_xenv), "DISPLAY=%.32s", disp);
    }
    return ok;
}

static bool probe_x_env() {
    g_xenv[0] = '\0';
    // 指定鎖定虛擬桌面 :1 (GPU 模組固定抓取 DISPLAY=:1)
    static const char* displays[] = { ":1", nullptr };

    char cands[24][256];
    int  nc = 0;
    cands[nc][0] = '\0'; nc++;

    {
        DIR* d = opendir("/run/user");
        if (d) {
            struct dirent* e;
            while ((e = readdir(d)) != nullptr && nc < 20) {
                if (e->d_name[0] == '.') continue;
                std::snprintf(cands[nc], sizeof(cands[0]),
                              "/run/user/%.200s/gdm/Xauthority", e->d_name); nc++;
                if (nc >= 20) break;
                std::snprintf(cands[nc], sizeof(cands[0]),
                              "/run/user/%.200s/.Xauthority", e->d_name); nc++;
            }
            closedir(d);
        }
    }
    {
        DIR* d = opendir("/home");
        if (d) {
            struct dirent* e;
            while ((e = readdir(d)) != nullptr && nc < 22) {
                if (e->d_name[0] == '.') continue;
                std::snprintf(cands[nc], sizeof(cands[0]),
                              "/home/%.200s/.Xauthority", e->d_name); nc++;
            }
            closedir(d);
        }
    }
    if (nc < 23) { std::snprintf(cands[nc], sizeof(cands[0]),
                                 "/var/run/lightdm/root/:0"); nc++; }
    if (nc < 24) { std::snprintf(cands[nc], sizeof(cands[0]),
                                 "/root/.Xauthority"); nc++; }

    for (int di = 0; displays[di]; di++) {
        for (int ci = 0; ci < nc; ci++) {
            if (cands[ci][0] && access(cands[ci], R_OK) != 0) continue;
            if (try_x_env(displays[di], cands[ci])) {
                fprintf(stderr, "[X   ] 使用 %s\n", g_xenv);
                g_x_usable = true;
                return true;
            }
        }
    }
    fprintf(stderr, "[WARN] 找不到可用的 X 環境 (xrandr 無法連線)\n");
    g_x_usable = false;
    return false;
}

// ══════════════════════════════════════════════════
//  面板初始化（供 UART CMD_RESET 調用）
// ══════════════════════════════════════════════════
static void report_burn_result(int rc) {
    if (rc == 0) {
        fprintf(stderr, "[OK  ] 所有 FT4222 初始化完成\n");
        return;
    }
    if (rc == 124 || rc == 137 || rc == 143) {
        fprintf(stderr, "[WARN] I2C_Write 逾時被中斷 (code=%d)，"
                        "請確認 I2C_WRITE_TIMEOUT_SEC=%d 是否足夠\n",
                rc, I2C_WRITE_TIMEOUT_SEC);
        return;
    }
    if (rc == 0xFF) {
        fprintf(stderr, "[WARN] I2C_Write 參數錯誤或找不到任何 FT4222\n");
        return;
    }
    fprintf(stderr, "[WARN] I2C init 部分失敗 (bitmask=0x%02X):", rc);
    for (int i = 0; i < MAX_PANELS; i++)
        if (rc & (1 << i)) fprintf(stderr, " PANEL%d", i);
    fprintf(stderr, "\n");
}

// ══════════════════════════════════════════════════
//  面板數量動態偵測 (目前單片 USB 1，亦相容雙片)
// ══════════════════════════════════════════════════
static const char* get_panel_arg() {
    bool p0 = (access("/sys/bus/usb/devices/1-2.1", F_OK) == 0);
    bool p1 = (access("/sys/bus/usb/devices/1-2.3", F_OK) == 0);

    if (p0 && p1) {
        fprintf(stderr, "[PANEL] 偵測到雙面板 (1-2.1 & 1-2.3 連接) -> 使用 --all\n");
        return "--all";
    } else if (p0 && !p1) {
        fprintf(stderr, "[PANEL] 偵測到單面板 (1-2.1 連接) -> 使用 --panel 0\n");
        return "--panel 0";
    } else if (!p0 && p1) {
        fprintf(stderr, "[PANEL] 偵測到單面板 (1-2.3 連接) -> 使用 --panel 1\n");
        return "--panel 1";
    } else {
        fprintf(stderr, "[PANEL] 未由 sysfs 偵測到面板，預設使用 --panel 0 (USB 1)\n");
        return "--panel 0";
    }
}

static bool do_panel_init(const char* why) {
    const char* panel_arg = get_panel_arg();
    char i2c_cmd[256];
    std::snprintf(i2c_cmd, sizeof(i2c_cmd), "./I2C_Write fd %s", panel_arg);

    int rc = run_cmd(why, i2c_cmd, I2C_WRITE_TIMEOUT_SEC);
    report_burn_result(rc);

    /*
    // 若 I2C 初始化成功，接著補寫 Gamma
    if (rc == 0) {
        char gamma_cmd[256];
        std::snprintf(gamma_cmd, sizeof(gamma_cmd), "./Gamma_Write %s", panel_arg);
        int grc = run_cmd("GAMMA_WRITE", gamma_cmd, 15);
        if (grc != 0) {
            fprintf(stderr, "[WARN] Gamma_Write 執行失敗 (code=%d)\n", grc);
        }
    }
    */

    return rc == 0;
}

// ─── 顯示流程 ──────────────────────────────────────
static const char* find_rgb_tool_path() {
    if (access(MAIN_PY_PATH, R_OK) == 0) {
        return MAIN_PY_PATH;
    }
    fprintf(stderr, "[ERR ] main.py 唯一路徑不存在或無法讀取: %s\n", MAIN_PY_PATH);
    return nullptr;
}

static bool send_rgb_socket(uint8_t r, uint8_t g, uint8_t b) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 200000; // 200ms
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(18888);
    if (inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr) <= 0) {
        close(sock);
        return false;
    }

    if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
        close(sock);
        return false;
    }

    char buf[64];
    int len = std::snprintf(buf, sizeof(buf), "%d %d %d\n", (int)r, (int)g, (int)b);
    if (send(sock, buf, len, 0) < 0) {
        close(sock);
        return false;
    }

    char reply[64] = {0};
    int rlen = recv(sock, reply, sizeof(reply) - 1, 0);
    close(sock);

    return (rlen > 0 && strstr(reply, "OK"));
}

static int run_show_rgb(uint8_t rVal, uint8_t gVal, uint8_t bVal) {
    fprintf(stderr, "[RGB ] Request pure color: R=%d G=%d B=%d\n",
            (int)rVal, (int)gVal, (int)bVal);

    if (send_rgb_socket(rVal, gVal, bVal)) {
        fprintf(stderr, "[RGB ] Updated color via socket IPC successfully.\n");
        return 0;
    }

    const char* py_path = find_rgb_tool_path();
    if (!py_path) {
        fprintf(stderr, "[ERR ] Cannot find main.py for RGB tool!\n");
        return -1;
    }

    if (!g_x_usable || !g_xenv[0]) {
        probe_x_env();
    }

    char launch_cmd[1024];
    std::snprintf(launch_cmd, sizeof(launch_cmd),
        "nohup env %s python3 \"%s\" %d %d %d >/dev/null 2>&1 &",
        (g_xenv[0] ? g_xenv : "DISPLAY=:1"),
        py_path, (int)rVal, (int)gVal, (int)bVal);

    fprintf(stderr, "[RGB ] Launching RGB tool: %s\n", launch_cmd);
    system(launch_cmd);

    bool ok = false;
    for (int i = 0; i < 15; i++) {
        usleep(100 * 1000); // 100ms
        if (send_rgb_socket(rVal, gVal, bVal)) {
            ok = true;
            break;
        }
    }

    if (ok) {
        fprintf(stderr, "[RGB ] RGB tool started and synchronized.\n");
    } else {
        fprintf(stderr, "[ERR ] RGB tool failed to start or synchronize via socket!\n");
    }

    return ok ? 0 : -1;
}

static bool send_bmp_socket(const char* target) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 300000; // 300ms
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(18888);
    if (inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr) <= 0) {
        close(sock);
        return false;
    }

    if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
        close(sock);
        return false;
    }

    char buf[512];
    int len = std::snprintf(buf, sizeof(buf), "BMP %s\n", target);
    if (send(sock, buf, len, 0) < 0) {
        close(sock);
        return false;
    }

    char reply[64] = {0};
    int rlen = recv(sock, reply, sizeof(reply) - 1, 0);
    close(sock);

    return (rlen > 0 && strstr(reply, "OK"));
}

static int run_show_bmp(uint8_t idx) {
    fprintf(stderr, "[BMP ] Request show BMP index=%d\n", (int)idx);

    if (idx < BMP_MIN || idx > BMP_MAX) {
        fprintf(stderr, "[ERR ] 測試圖片 index 無效: %d (有效範圍: %d ~ %d)\n", (int)idx, BMP_MIN, BMP_MAX);
        return -1;
    }

    char target[256];
    std::snprintf(target, sizeof(target), "%s/%d.bmp", BMP_DIR, (int)idx);

    if (access(target, R_OK) != 0) {
        // 若小寫 .bmp 不存在，嘗試大寫 .BMP
        char target_upper[256];
        std::snprintf(target_upper, sizeof(target_upper), "%s/%d.BMP", BMP_DIR, (int)idx);
        if (access(target_upper, R_OK) == 0) {
            std::strncpy(target, target_upper, sizeof(target) - 1);
            target[sizeof(target) - 1] = '\0';
        } else {
            fprintf(stderr, "[ERR ] 無法讀取 BMP 檔案: %s (測試圖片唯一路徑: %s)\n", target, BMP_DIR);
            return -1;
        }
    }

    if (send_bmp_socket(target)) {
        fprintf(stderr, "[BMP ] Updated BMP via socket IPC successfully (target: %s).\n", target);
        return 0;
    }

    const char* py_path = find_rgb_tool_path();
    if (!py_path) {
        fprintf(stderr, "[ERR ] Cannot find main.py for RGB/BMP tool!\n");
        return -1;
    }

    if (!g_x_usable || !g_xenv[0]) {
        probe_x_env();
    }

    char launch_cmd[1024];
    std::snprintf(launch_cmd, sizeof(launch_cmd),
        "nohup env %s python3 \"%s\" --bmp \"%s\" >/dev/null 2>&1 &",
        (g_xenv[0] ? g_xenv : "DISPLAY=:1"),
        py_path, target);

    fprintf(stderr, "[BMP ] Launching main.py: %s\n", launch_cmd);
    system(launch_cmd);

    bool ok = false;
    for (int i = 0; i < 15; i++) {
        usleep(100 * 1000);
        if (send_bmp_socket(target)) {
            ok = true;
            break;
        }
    }

    if (ok) {
        fprintf(stderr, "[BMP ] RGB/BMP tool started and displayed BMP successfully.\n");
    } else {
        fprintf(stderr, "[ERR ] RGB/BMP tool failed to start or display BMP via socket!\n");
    }

    return ok ? 0 : -1;
}

// ─── 亮度切換流程 (CMD 0x03) ───────────────────────────
static bool send_brightness_socket(uint8_t level) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 300000; // 300ms
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(18888);
    if (inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr) <= 0) {
        close(sock);
        return false;
    }

    if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
        close(sock);
        return false;
    }

    char buf[64];
    int len = std::snprintf(buf, sizeof(buf), "LEVEL %d\n", (int)level);
    if (send(sock, buf, len, 0) < 0) {
        close(sock);
        return false;
    }

    char reply[64] = {0};
    int rlen = recv(sock, reply, sizeof(reply) - 1, 0);
    close(sock);

    return (rlen > 0 && strstr(reply, "OK"));
}

static int run_set_brightness(uint8_t level) {
    fprintf(stderr, "[BRIGHT] Request set brightness level=%d\n", (int)level);

    if (level < BRIGHTNESS_MIN || level > BRIGHTNESS_MAX) {
        fprintf(stderr, "[ERR ] 亮度 level 無效: %d (有效範圍: %d ~ %d)\n",
                (int)level, BRIGHTNESS_MIN, BRIGHTNESS_MAX);
        return -1;
    }

    // 1. 若 GUI (main.py) 正在運行中，透過 Socket IPC 即時更新亮度
    if (send_brightness_socket(level)) {
        fprintf(stderr, "[BRIGHT] Updated brightness via socket IPC successfully (level: %d).\n", (int)level);
        return 0;
    }

    // 2. 若 GUI 未運行，直接透過 main.py --level 套用硬體亮度
    const char* py_path = find_rgb_tool_path();
    if (!py_path) {
        fprintf(stderr, "[ERR ] Cannot find main.py for brightness control!\n");
        return -1;
    }

    char cmd[512];
    std::snprintf(cmd, sizeof(cmd),
                  "env LD_LIBRARY_PATH=\"%s:$LD_LIBRARY_PATH\" python3 \"%s\" --level %d",
                  WORK_DIR, py_path, (int)level);
    fprintf(stderr, "[BRIGHT] GUI not running, applying brightness directly via main.py: %s\n", cmd);
    int rc = run_cmd("SET_BRIGHTNESS", cmd, 10);
    if (rc == 0) {
        fprintf(stderr, "[BRIGHT] Brightness level %d applied successfully via main.py.\n", (int)level);
        return 0;
    } else {
        fprintf(stderr, "[ERR ] Failed to apply brightness level %d via main.py (code=%d)!\n", (int)level, rc);
        return -1;
    }
}

// ─── 高速接收 BIN 資料 (3,000,000 bps) ─────────────
static bool receive_bin_data(int fd, const char* out_path = "test.bin", long file_bytes = 4621932L) {
    const long TOTAL_BYTES = file_bytes + 4; // 含 4-byte CheckSum
    static const int BUF_SIZE = 8192;

    uint8_t* raw_buf = (uint8_t*)malloc(TOTAL_BYTES);
    if (!raw_buf) {
        fprintf(stderr, "[ERR ] 記憶體配置失敗 (receive_bin_data)\n");
        return false;
    }

    long    total_rx   = 0;
    int     zero_reads = 0;
    int64_t t_start    = now_ms();

    fprintf(stderr, "[BIN ] 開始接收 BIN 資料 (%s): 預期 %ld bytes @ 3000000 bps ...\n",
            out_path, TOTAL_BYTES);

    while (total_rx < TOTAL_BYTES) {
        struct pollfd pfd;
        pfd.fd      = fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, 3000);
        if (pr <= 0) {
            fprintf(stderr, "\n[ERR ] 接收 BIN 超時 (已接收 %ld/%ld bytes)\n", total_rx, TOTAL_BYTES);
            free(raw_buf);
            return false;
        }

        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fprintf(stderr, "\n[ERR ] UART 狀態異常 (revents=0x%X)\n", pfd.revents);
            free(raw_buf);
            return false;
        }

        long need = TOTAL_BYTES - total_rx;
        int  ask  = (need < BUF_SIZE) ? (int)need : BUF_SIZE;
        int  n    = read(fd, raw_buf + total_rx, ask);
        if (n < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "\n[ERR ] read 錯誤: %s\n", strerror(errno));
            free(raw_buf);
            return false;
        }
        if (n == 0) {
            if (++zero_reads > 100) {
                fprintf(stderr, "\n[ERR ] read 連續回傳 0，判定 UART 斷線 (已收 %ld/%ld bytes)\n",
                        total_rx, TOTAL_BYTES);
                free(raw_buf);
                return false;
            }
            usleep(1000);
            continue;
        }
        zero_reads = 0;

        total_rx += n;

        if (total_rx % (1024 * 512) == 0 || total_rx == TOTAL_BYTES) {
            double elapsed_s = (now_ms() - t_start) / 1000.0;
            double pct       = (double)total_rx / TOTAL_BYTES * 100.0;
            double speed_kb  = (total_rx / 1024.0) / (elapsed_s > 0.001 ? elapsed_s : 0.001);
            fprintf(stderr, "\r[BIN ] 進度: %5.1f%% | 已收: %7ld/%ld bytes | 速度: %.1f KB/s   ",
                    pct, total_rx, TOTAL_BYTES, speed_kb);
        }
    }
    fprintf(stderr, "\n");

    uint32_t calc_checksum = 0;
    for (long i = 0; i < file_bytes; i++) {
        calc_checksum += raw_buf[i];
    }

    uint32_t recv_checksum =
          (uint32_t)raw_buf[file_bytes + 0]
        | ((uint32_t)raw_buf[file_bytes + 1] << 8)
        | ((uint32_t)raw_buf[file_bytes + 2] << 16)
        | ((uint32_t)raw_buf[file_bytes + 3] << 24);

    bool ok = (calc_checksum == recv_checksum);
    double total_sec = (now_ms() - t_start) / 1000.0;
    fprintf(stderr, "[BIN ] CheckSum 計算=0x%08X 接收=0x%08X  %s  (耗時 %.2f 秒, %.2f KB/s)\n",
            calc_checksum, recv_checksum, ok ? "OK" : "MISMATCH",
            total_sec, (file_bytes / 1024.0) / (total_sec > 0.001 ? total_sec : 0.001));

    if (ok) {
        FILE* fout = fopen(out_path, "wb");
        if (!fout) {
            fprintf(stderr, "[ERR ] 無法建立檔案 %s: %s\n", out_path, strerror(errno));
            ok = false;
        } else {
            size_t written = fwrite(raw_buf, 1, file_bytes, fout);
            fclose(fout);
            if ((long)written != file_bytes) {
                fprintf(stderr, "[ERR ] 寫入檔案長度不符: %zu / %ld\n", written, file_bytes);
                ok = false;
            } else {
                fprintf(stderr, "[OK  ] BIN 已成功儲存至 %s (%ld bytes)\n", out_path, file_bytes);
            }
        }
    }

    free(raw_buf);
    return ok;
}

// ─── 高速接收 DG.bin 資料 (參考 uart_DG.cpp: 4608 bytes + 4-byte CheckSum) ──
static bool receive_dg_data(int fd, const char* out_path = "DG.bin") {
    static const long DG_FILE_BYTES = 4608L;
    return receive_bin_data(fd, out_path, DG_FILE_BYTES);
}

// ─── 顯示指定顏色（連動通知 GPU 模組 CDMC 狀態）───────
static int show_color(uint8_t rVal, uint8_t gVal, uint8_t bVal, bool demura_on) {
    fprintf(stderr, "[ACT ] Show Pure Color via main.py: R=%d G=%d B=%d (Demura=%s)\n",
            (int)rVal, (int)gVal, (int)bVal, demura_on ? "ON" : "OFF");
    // 同步確保 GPU 端 CDMC 狀態與當前設定一致
    notify_gpu_cdmc(demura_on);
    return run_show_rgb(rVal, gVal, bVal);
}

// ─── auto_pipeline 模式常數與別名統整 ──────────────────────────
static const char* PIPELINE_MODE_DEMURA = "demura";
static const char* PIPELINE_MODE_DG     = "dg";
static const char* PIPELINE_MODE_ALL    = "all";

// 模式別名統一正規化 (支援 demura/--demura/-d, dg/--dg, all/--all/-a)
static const char* normalize_pipeline_mode(const char* mode) {
    if (!mode || !mode[0]) return PIPELINE_MODE_DEMURA;
    if (std::strcmp(mode, "all") == 0 || std::strcmp(mode, "--all") == 0 ||
        std::strcmp(mode, "-a") == 0  || std::strcmp(mode, "ALL") == 0   ||
        std::strcmp(mode, "--ALL") == 0) {
        return PIPELINE_MODE_ALL;
    }
    if (std::strcmp(mode, "dg") == 0 || std::strcmp(mode, "--dg") == 0 ||
        std::strcmp(mode, "DG") == 0 || std::strcmp(mode, "--DG") == 0) {
        return PIPELINE_MODE_DG;
    }
    if (std::strcmp(mode, "demura") == 0 || std::strcmp(mode, "--demura") == 0 ||
        std::strcmp(mode, "-d") == 0     || std::strcmp(mode, "DEMURA") == 0   ||
        std::strcmp(mode, "--DEMURA") == 0) {
        return PIPELINE_MODE_DEMURA;
    }
    return mode;
}

// ─── 同步執行自動化校正流程與重啟主程式 ─────────────────────
static bool sync_auto_pipeline(const char* mode = PIPELINE_MODE_DEMURA, int timeout_sec = 60) {
    const char* norm_mode = normalize_pipeline_mode(mode);
    g_demura_enabled = false;
    fprintf(stderr, "[ACT ] 同步執行自動化校正流程 (%s) 與重啟主程式...\n", norm_mode);

    char cmd_buf[512];
    std::snprintf(cmd_buf, sizeof(cmd_buf),
                  "/home/auo/Desktop/CDMC/one_SPI/auto_pipeline.sh %s > /home/auo/Desktop/CDMC/one_SPI/auto_pipeline.log 2>&1",
                  norm_mode);

    int prc = run_cmd("AUTO_PIPELINE", cmd_buf, timeout_sec);
    bool ok = (prc == 0);

    if (ok) {
        // 確認 GPU 主程式通訊管道 (/tmp/cdmc_cmd) 已建立就緒（最多等待 3 秒）
        bool fifo_ready = false;
        for (int i = 0; i < 30; i++) {
            if (access(CDMC_FIFO_PATH, F_OK) == 0) {
                fifo_ready = true;
                break;
            }
            usleep(100 * 1000);
        }
        if (fifo_ready) {
            fprintf(stderr, "[ACT ] GPU 補償主程式與通訊管道已完全就緒。\n");
        } else {
            fprintf(stderr, "[WARN] auto_pipeline.sh 已結束，但尚未偵測到 %s\n", CDMC_FIFO_PATH);
        }
    } else {
        fprintf(stderr, "[ERR ] auto_pipeline.sh 執行失敗 (code=%d)，詳細請見 /home/auo/Desktop/CDMC/one_SPI/auto_pipeline.log\n", prc);
    }
    return ok;
}

// ─── 主迴圈 ──────────────────────────────────────
int main() {
    if (geteuid() != 0) {
        fprintf(stderr, "[ERR] 需要 sudo 執行\n");
        return 1;
    }

    // 忽略 SIGPIPE，避免對端 (FIFO/Socket) 關閉時導致 Daemon 崩潰閃退
    signal(SIGPIPE, SIG_IGN);

    fprintf(stderr, "===== CDMC Control Daemon =====\n");
    fprintf(stderr, "[CFG ] 預設波特率 57600，燒錄逾時 %d 秒\n", I2C_WRITE_TIMEOUT_SEC);

    if (chdir(WORK_DIR) != 0) {
        fprintf(stderr, "[ERR] cd %s: %s\n", WORK_DIR, strerror(errno));
        return 1;
    }

    try_open_serial();
    probe_x_env();

    fprintf(stderr, "[OK] Listening...%s\n",
            g_fd < 0 ? " (等待 UART 裝置連接...)" : "");

    while (true) {
        try_open_serial();

        if (g_fd < 0) {
            usleep(POLL_TIMEOUT_MS * 1000);
            continue;
        }

        struct pollfd pfd;
        pfd.fd      = g_fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, POLL_TIMEOUT_MS);

        if (pr < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] poll: %s\n", strerror(errno));
            drop_serial("poll error");
            continue;
        }

        if (pr == 0) {
            continue;
        }

        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            char msg[64];
            std::snprintf(msg, sizeof(msg), "revents=0x%X", pfd.revents);
            drop_serial(msg);
            continue;
        }

        if (!(pfd.revents & POLLIN)) continue;

        // 讀取第 1 個 byte：命令碼 cmd
        uint8_t cmd = 0;
        if (!read_full(g_fd, &cmd, 1)) {
            drop_serial("read cmd failed");
            continue;
        }

        // 指令 0x46: 接收 0x46 R_val, G_val, B_val (ACK 0x01 / FAIL 0xFF)
        if (cmd == CMD_SHOW_COLOR_RGB) {
            uint8_t rgb[3];
            if (!read_full(g_fd, rgb, 3)) {
                drop_serial("read rgb parameters failed");
                continue;
            }
            uint8_t rVal = rgb[0];
            uint8_t gVal = rgb[1];
            uint8_t bVal = rgb[2];
            fprintf(stderr, "[CMD ] 0x46 (SHOW COLOR) R=%d G=%d B=%d (Demura=%s)\n",
                    (int)rVal, (int)gVal, (int)bVal, g_demura_enabled ? "ON" : "OFF");

            int rc = show_color(rVal, gVal, bVal, g_demura_enabled);

            delay_before_ack();
            uint8_t out[2] = { CMD_SHOW_COLOR_RGB, (rc == 0) ? (uint8_t)0x01 : (uint8_t)0xFF };
            write_full(g_fd, out, 2);
            fprintf(stderr, "[%s] reply %02X %02X (ACK result=%s)\n",
                    (rc == 0) ? "ACK " : "FAIL", out[0], out[1],
                    (rc == 0) ? "OK(01)" : "FAIL(FF)");
            continue;
        }

        // 其餘標準 2-byte 指令：讀取第 2 個 byte (val)
        uint8_t val = 0;
        if (!read_full(g_fd, &val, 1)) {
            drop_serial("read val failed");
            continue;
        }

        uint8_t frame[2] = { cmd, val };
        fprintf(stderr, "[CMD ] cmd=%02X val=%02X\n", cmd, val);

        switch (cmd) {
        case CMD_RESET: // 0x00 reset
        {
            fprintf(stderr, "[ACT ] Reset\n");
            tcflush(g_fd, TCIOFLUSH);

            bool ok = false;
            {
                Ft4222LockGuard ft_lock("cdmc_daemon:RESET");

                // 1. 重置面板硬體 (I2C + Gamma)
                ok = do_panel_init("RESET_I2C_INIT");

                // 2. 執行自動化校正流程與重啟主程式 (/home/auo/Desktop/CDMC/one_SPI/auto_pipeline.sh demura)
                if (ok) {
                    fprintf(stderr, "[ACT ] 面板硬體初始化成功，同步執行自動化校正流程 (demura)...\n");
                    ok = sync_auto_pipeline(PIPELINE_MODE_DEMURA);
                } else {
                    fprintf(stderr, "[ERR ] 面板硬體初始化失敗 (RESET_I2C_INIT)\n");
                }
            }

            // 3. 同步重設 CDMC 開關為 OFF
            g_demura_enabled = false;
            notify_gpu_cdmc(false);

            delay_before_ack();
            send_result(g_fd, frame, ok);
            break;
        }

        case CMD_UART_RECV: // 0x01 切換成 3,000,000 bps 接收 BIN，回覆後切回 57,600
        {
            fprintf(stderr, "[ACT ] 切換 baudrate 至 3000000 接收 BIN ...\n");
            set_serial_baud(g_fd, HIGH_BAUD);
            bool ok = receive_bin_data(g_fd, "test.bin");

            delay_before_ack();
            send_result(g_fd, frame, ok);

            tcdrain(g_fd);
            usleep(50 * 1000);
            set_serial_baud(g_fd, DEFAULT_BAUD);
            fprintf(stderr, "[ACT ] Baudrate 已還原為 57600\n");
            break;
        }

        case CMD_SPI_WRITE: // 0x02 燒錄 BIN 到 flash (SPI_write)
        {
            bool ok = false;
            {
                Ft4222LockGuard ft_lock("cdmc_daemon:SPI_WRITE");

                // 1. SPI_Write 動態適配面板 (單片 --panel 0/1, 雙片 --all，逾時 90 秒)
                const char* panel_arg = get_panel_arg();
                char spi_write_cmd[256];
                std::snprintf(spi_write_cmd, sizeof(spi_write_cmd), "./SPI_Write %s test.bin", panel_arg);

                int rc = run_cmd("SPI_WRITE", spi_write_cmd, 90);
                ok = (rc == 0);

                // 2. 【同步等待】：燒錄成功後，同步執行自動化校正流程與重啟主程式
                //    確保 Flash 回讀、28 張 BMP 產檔與 GPU 主程式啟動完全就緒 (逾時 30 秒)
                if (ok) {
                    fprintf(stderr, "[ACT ] SPI_Write 寫入 Flash 成功。\n");
                    ok = sync_auto_pipeline(PIPELINE_MODE_DEMURA);
                } else {
                    fprintf(stderr, "[ERR ] SPI_Write 寫入 Flash 失敗 (code=%d)\n", rc);
                }
            }

            // 3. 一切完全就緒後，才回送 ACK 給上位機
            delay_before_ack();
            send_result(g_fd, frame, ok);
            break;
        }

        case CMD_SET_BRIGHTNESS: // 0x03 切換亮度 (1~5 檔)
        {
            fprintf(stderr, "[ACT ] Set Brightness level=%d\n", (int)val);
            int rc = run_set_brightness(val);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            break;
        }

        case CMD_DEMURA: // 0x04 demura 01:on / 00:off
        {
            if (val == 0x01) {
                g_demura_enabled = true;
                fprintf(stderr, "[ACT ] Demura ON (0x01)\n");
                // 【關鍵修正】通知 GPU 補償主程式開啟 CDMC
                bool ok = notify_gpu_cdmc(true);
                delay_before_ack();
                send_result(g_fd, frame, ok);
            } else if (val == 0x00) {
                g_demura_enabled = false;
                fprintf(stderr, "[ACT ] Demura OFF (0x00)\n");
                // 【關鍵修正】通知 GPU 補償主程式關閉 CDMC
                bool ok = notify_gpu_cdmc(false);
                delay_before_ack();
                send_result(g_fd, frame, ok);
            } else {
                fprintf(stderr, "[WARN] 無效的 Demura 參數 0x%02X (支援 01:on / 00:off)\n", val);
                delay_before_ack();
                send_result(g_fd, frame, false);
            }
            break;
        }

        case CMD_DG: // 0x05 切換成 3,000,000 bps 接收 DG.bin，執行 DG_Write 寫入 Flash，回覆後切回 57,600
        {
            fprintf(stderr, "[ACT ] 切換 baudrate 至 3000000 接收 DG.bin ...\n");
            set_serial_baud(g_fd, HIGH_BAUD);
            bool ok = receive_dg_data(g_fd, "DG.bin");

            if (ok) {
                Ft4222LockGuard ft_lock("cdmc_daemon:DG_WRITE");

                // 1. DG_Write 動態適配面板 (單片 --panel 0/1, 雙片 --all，逾時 30 秒)
                const char* panel_arg = get_panel_arg();
                char dg_write_cmd[256];
                std::snprintf(dg_write_cmd, sizeof(dg_write_cmd), "./DG_Write %s DG.bin", panel_arg);

                int rc = run_cmd("DG_WRITE", dg_write_cmd, 30);
                ok = (rc == 0);
                if (ok) {
                    fprintf(stderr, "[ACT ] DG_Write 寫入 Flash 成功。\n");
                } else {
                    fprintf(stderr, "[ERR ] DG_Write 寫入 Flash 失敗 (code=%d)\n", rc);
                }
            } else {
                fprintf(stderr, "[ERR ] 接收 DG.bin 失敗，略過 DG_Write 寫入 Flash\n");
            }

            delay_before_ack();
            send_result(g_fd, frame, ok);

            tcdrain(g_fd);
            usleep(50 * 1000);
            set_serial_baud(g_fd, DEFAULT_BAUD);
            fprintf(stderr, "[ACT ] Baudrate 已還原為 57600\n");
            break;
        }

        case CMD_OTP_CHECK: // 0x06 執行 auto_pipeline.sh all
        {
            fprintf(stderr, "[ACT ] OTP Check (0x06): 執行 auto_pipeline.sh %s ...\n", PIPELINE_MODE_ALL);
            bool ok = false;
            {
                Ft4222LockGuard ft_lock("cdmc_daemon:OTP_CHECK");
                ok = sync_auto_pipeline(PIPELINE_MODE_ALL, 60);
            }
            delay_before_ack();
            send_result(g_fd, frame, ok);
            break;
        }

        case CMD_SHOW_BMP: // 0x0A 顯示指定測試圖 (N.bmp)
        {
            fprintf(stderr, "[ACT ] Show BMP index=%d\n", (int)val);
            int rc = run_show_bmp(val);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            break;
        }

        case CMD_ENTER_UPDATE: // 0x0B
        {
            delay_before_ack();
            send_ack(g_fd, frame);
            if (g_fd >= 0) close(g_fd);

            int rc = system("systemctl start --no-block cdmc-recv.service");
            if (rc != 0)
                fprintf(stderr, "[WARN] 啟動 cdmc-recv.service 失敗 (rc=%d)\n", rc);
            return 0;
        }

        default:
            fprintf(stderr, "[WARN] unknown cmd 0x%02X (no ack)\n", cmd);
            break;
        }
    }
    return 0;
}