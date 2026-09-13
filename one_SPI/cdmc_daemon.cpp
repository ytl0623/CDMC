// OK
// cdmc_daemon.cpp
// g++ -O2 -Wall -std=c++11 cdmc_daemon.cpp -o cdmc_daemon
// sudo ./cdmc_daemon

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <ctime>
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

static const char*   PORT         = "/dev/ttyUSB0";
static const speed_t BAUD         = B3000000;
static const char*   WORK_DIR     = "/home/auo/Desktop/CDMC/one_SPI";
static const char*   MAIN_PY_PATH = "/home/auo/Desktop/CDMC/one_SPI/main.py";
static const char*   BMP_DIR      = "/home/auo/Desktop/CDMC/one_SPI/test";
static const int     BMP_MIN      = 1;
static const int     BMP_MAX      = 4;

static const int     I2C_WRITE_TIMEOUT_SEC = 30;
static const int     POLL_TIMEOUT_MS  = 1000;

static const int     SERIAL_RETRY_MS     = 1000;
static const int     UART_REOPEN_WAIT_MS = 15000;

#define MAX_PANELS 8

static const uint8_t CMD_RESET        = 0x00;
static const uint8_t CMD_UART_RECV    = 0x01;
static const uint8_t CMD_SPI_WRITE    = 0x02;

// 0x04 / 0x05 / 0x06 先註解
// static const uint8_t CMD_SET_R        = 0x04;
// static const uint8_t CMD_SET_G        = 0x05;
// static const uint8_t CMD_SHOW_RGB     = 0x06;

// 0x07 / 0x08 / 0x09: 暫存 R、G 值，收到 B 值後透過 Socket IPC（端口 18888）或啟動 main.py 顯示純色
static const uint8_t CMD_SET_R_ORI    = 0x07;
static const uint8_t CMD_SET_G_ORI    = 0x08;
static const uint8_t CMD_SHOW_ORI     = 0x09;

static const uint8_t CMD_SHOW_BMP     = 0x0A;
static const uint8_t CMD_ENTER_UPDATE = 0x0B;

// ─── 單調時鐘 ─────────────────────────────────────
static int64_t now_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void delay_before_ack() {
    usleep(300 * 1000);
}

// ─── 開 UART ────────────────────────────────────
static int open_serial() {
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

    int fd = open_serial();
    if (fd >= 0) {
        g_fd = fd;
        g_wait_logged = false;
        fprintf(stderr, "[OK  ] %s 已開啟\n", PORT);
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
static bool read_full(int fd, uint8_t* buf, int n) {
    if (fd < 0) return false;
    int got = 0, zero_reads = 0;
    while (got < n) {
        int r = read(fd, buf + got, n - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] read: %s\n", strerror(errno));
            return false;
        }
        if (r == 0) {
            if (++zero_reads > 100) {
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
static int64_t g_x_last_probe_ms = -1000000;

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
    g_x_last_probe_ms = now_ms();
    g_xenv[0] = '\0';

    static const char* displays[] = { ":0", ":1", nullptr };

    char cands[24][256];
    int  nc = 0;
    cands[nc][0] = '\0'; nc++;

    {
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

// 解析 I2C_Write 的 bitmask 離開碼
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

static bool do_panel_init(const char* why) {
    int rc = run_cmd(why, "./I2C_Write", I2C_WRITE_TIMEOUT_SEC);
    report_burn_result(rc);

    // 若 I2C 初始化成功，接著補燒 Gamma，確保 reset 後面板 Gamma 正常
    if (rc == 0) {
        int grc = run_cmd("GAMMA_WRITE", "./Gamma_Write", 15);
        if (grc != 0) {
            fprintf(stderr, "[WARN] Gamma_Write 執行失敗 (code=%d)\n", grc);
        }
    }

    return rc == 0;
}

static bool reopen_serial_within(int ms) {
    int64_t t0 = now_ms();
    while (now_ms() - t0 < ms) {
        g_next_serial_try_ms = 0;
        try_open_serial();
        if (g_fd >= 0) return true;
        usleep(200 * 1000);
    }
    return false;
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

    if (rlen > 0 && strstr(reply, "OK")) {
        return true;
    }
    return false;
}

static int run_show_rgb(uint8_t rVal, uint8_t gVal, uint8_t bVal) {
    fprintf(stderr, "[RGB ] Request pure color: R=%d G=%d B=%d\n",
            (int)rVal, (int)gVal, (int)bVal);

    // 1. 嘗試透過 socket 發送給已在運行的 main.py
    if (send_rgb_socket(rVal, gVal, bVal)) {
        fprintf(stderr, "[RGB ] Updated color via socket IPC successfully.\n");
        return 0;
    }

    // 2. 若 socket 連線失敗，代表 main.py 尚未啟動，尋找路徑並啟動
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
        (g_xenv[0] ? g_xenv : "DISPLAY=:0"),
        py_path, (int)rVal, (int)gVal, (int)bVal);

    fprintf(stderr, "[RGB ] Launching RGB tool: %s\n", launch_cmd);
    system(launch_cmd);

    // 3. 等待 main.py 啟動就緒並透過 socket 確認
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
        fprintf(stderr, "[WARN] RGB tool launched in background, continuing.\n");
    }

    return 0;
}

static bool send_bmp_socket(const char* target) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return false;

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 300000; // 300ms timeout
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

    if (rlen > 0 && strstr(reply, "OK")) {
        return true;
    }
    return false;
}

static int run_show_bmp(uint8_t idx) {
    fprintf(stderr, "[BMP ] Request show BMP index=%d\n", (int)idx);

    // 測試圖片只有 1-4.bmp 其餘報錯
    if (idx < BMP_MIN || idx > BMP_MAX) {
        fprintf(stderr, "[ERR ] 測試圖片只有 1-4.bmp，其餘報錯！(無效 index=%d)\n", (int)idx);
        return -1;
    }

    // 1. 測試圖片唯一路徑: /home/auo/Desktop/CDMC/one_SPI/test
    char target[256];
    std::snprintf(target, sizeof(target), "%s/%d.bmp", BMP_DIR, (int)idx);

    if (access(target, R_OK) != 0) {
        fprintf(stderr, "[ERR ] 無法讀取 BMP 檔案: %s (測試圖片唯一路徑: %s)\n", target, BMP_DIR);
        return -1;
    }

    // 2. 嘗試透過 socket 發送給已在運行的 main.py
    if (send_bmp_socket(target)) {
        fprintf(stderr, "[BMP ] Updated BMP via socket IPC successfully (target: %s).\n", target);
        return 0;
    }

    // 3. 若 socket 連線失敗，代表 main.py 尚未啟動，尋找路徑並啟動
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
        (g_xenv[0] ? g_xenv : "DISPLAY=:0"),
        py_path, target);

    fprintf(stderr, "[BMP ] Launching main.py: %s\n", launch_cmd);
    system(launch_cmd);

    // 4. 等待 main.py 啟動就緒並透過 socket 確認
    bool ok = false;
    for (int i = 0; i < 15; i++) {
        usleep(100 * 1000); // 100ms
        if (send_bmp_socket(target)) {
            ok = true;
            break;
        }
    }

    if (ok) {
        fprintf(stderr, "[BMP ] RGB/BMP tool started and displayed BMP successfully.\n");
    } else {
        fprintf(stderr, "[WARN] RGB/BMP tool launched in background, continuing.\n");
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
    fprintf(stderr, "[CFG ] 燒錄逾時 %d 秒\n", I2C_WRITE_TIMEOUT_SEC);

    if (chdir(WORK_DIR) != 0) {
        fprintf(stderr, "[ERR] cd %s: %s\n", WORK_DIR, strerror(errno));
        return 1;
    }

    try_open_serial();

    probe_x_env();

    // 啟動時先讀一次 SPI Flash
    {
        int rc = run_cmd("STARTUP_SPI_READ", "./SPI_Read", 10);
        if (rc != 0)
            fprintf(stderr, "[WARN] 啟動讀取 SPI_Read 失敗 (code=%d)，繼續啟動\n", rc);
        else
            fprintf(stderr, "[OK  ] 啟動讀取 SPI_Read 完成\n");
    }

    fprintf(stderr, "[OK] Listening...%s\n",
            g_fd < 0 ? " (等待 UART 裝置連接...)" : "");

    // uint8_t R_val = 0, G_val = 0, B_val = 0;
    uint8_t R_ori = 0, G_ori = 0, B_ori = 0;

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

        uint8_t frame[2];
        if (!read_full(g_fd, frame, 2)) {
            drop_serial("read failed");
            continue;
        }

        uint8_t cmd = frame[0];
        uint8_t val = frame[1];
        fprintf(stderr, "[CMD ] cmd=%02X val=%02X\n", cmd, val);

        switch (cmd) {
        case CMD_RESET:
        {
            fprintf(stderr, "[ACT ] Reset\n");
            tcflush(g_fd, TCIOFLUSH);

            bool ok = do_panel_init("RESET_I2C_INIT");

            delay_before_ack();
            send_result(g_fd, frame, ok);
            break;
        }

        case CMD_UART_RECV:
            fprintf(stderr, "[ACT ] Closing UART, running ./uart ...\n");
            if (g_fd >= 0) { close(g_fd); g_fd = -1; }
            {
                int rc = run_cmd("UART_RECV", "./uart", 60);
                if (reopen_serial_within(UART_REOPEN_WAIT_MS)) {
                    delay_before_ack();
                    send_result(g_fd, frame, rc == 0);
                    fprintf(stderr, "[OK  ] Listening again...\n");
                } else {
                    fprintf(stderr, "[WARN] ./uart 後 %d ms 內 UART 未回來，"
                                    "繼續以 DP 燒錄模式運作\n", UART_REOPEN_WAIT_MS);
                }
            }
            break;

        case CMD_SPI_WRITE:
        {
            int rc = run_cmd("SPI_WRITE", "./SPI_Write test.bin", 30);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            break;
        }

        /* 0x04 / 0x05 / 0x06 先註解
        case CMD_SET_R:
            R_val = val;
            fprintf(stderr, "[ACT ] Set R_val=%d (不顯示)\n", (int)R_val);
            delay_before_ack();
            send_ack(g_fd, frame);
            break;

        case CMD_SET_G:
            G_val = val;
            fprintf(stderr, "[ACT ] Set G_val=%d (不顯示)\n", (int)G_val);
            delay_before_ack();
            send_ack(g_fd, frame);
            break;

        case CMD_SHOW_RGB:
        {
            B_val = val;
            fprintf(stderr, "[ACT ] Show MERGE  R=%d  G=%d  B=%d\n",
                    (int)R_val, (int)G_val, (int)B_val);
            int rc = run_show_rgb(R_val, G_val, B_val);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            R_val = G_val = B_val = 0;
            break;
        }
        */

        // 0x07 / 0x08 / 0x09: 暫存 R、G 值，收到 B 值後透過 Socket IPC（端口 18888）或啟動 main.py 顯示純色
        case CMD_SET_R_ORI:
            R_ori = val;
            fprintf(stderr, "[ACT ] Set R_ori=%d (不顯示)\n", (int)R_ori);
            delay_before_ack();
            send_ack(g_fd, frame);
            break;

        case CMD_SET_G_ORI:
            G_ori = val;
            fprintf(stderr, "[ACT ] Set G_ori=%d (不顯示)\n", (int)G_ori);
            delay_before_ack();
            send_ack(g_fd, frame);
            break;

        case CMD_SHOW_ORI:
        {
            B_ori = val;
            fprintf(stderr, "[ACT ] Show Pure Color  R=%d  G=%d  B=%d\n",
                    (int)R_ori, (int)G_ori, (int)B_ori);
            int rc = run_show_rgb(R_ori, G_ori, B_ori);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            R_ori = G_ori = B_ori = 0;
            break;
        }

        case CMD_SHOW_BMP:
        {
            fprintf(stderr, "[ACT ] Show BMP  index=%d\n", (int)val);
            int rc = run_show_bmp(val);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            break;
        }

        case CMD_ENTER_UPDATE:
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