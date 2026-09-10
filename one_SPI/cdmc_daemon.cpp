<<<<<<< HEAD
=======
// OK
>>>>>>> USA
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
#include <sys/reboot.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <linux/kd.h>
#include <dirent.h>
#include <poll.h>
#include <sys/socket.h>
#include <linux/netlink.h>

static const char*   PORT      = "/dev/ttyUSB0";
static const speed_t BAUD      = B3000000;
static const char*   WORK_DIR  = "/home/auo/Desktop/CDMC/one_SPI";
static const char*   FB_DEV    = "/dev/fb0";
static const char*   BMP_DIR   = "./test";
static const int     BMP_MAX   = 4;

#define USE_VT_GRAPHICS 1

static const char*   PANEL_MODE = "1036x660";
<<<<<<< HEAD
static const int EXPECT_PANELS       = 2;
=======
static const int EXPECT_PANELS       = 1;
>>>>>>> USA
static const int PANEL_STABLE_MS     = 400;
static const int STARTUP_STABLE_MS   = 3000;

static const int I2C_WRITE_TIMEOUT_SEC = 30;

<<<<<<< HEAD
static const int HOTPLUG_SETTLE_MS   = 0;
=======
static const int HOTPLUG_SETTLE_MS   = 300;
>>>>>>> USA
static const int HOTPLUG_CONFIRM_MS  = 4000;
static const int HOTPLUG_RETRY_MS    = 60;
static const int PANEL_SETTLE_MS     = 0;
static const int SELF_EVENT_COOLDOWN_MS = 5000;
static const int PANEL_WAIT_SEC   = 8;
static const int POLL_TIMEOUT_MS  = 1000;

static const int SERIAL_RETRY_MS     = 1000;
static const int UART_REOPEN_WAIT_MS = 15000;

<<<<<<< HEAD
#define USE_XRANDR_DETECT 1
static const int X_REPROBE_MS = 15000;
#define USE_EDID_CHECK 0
=======
#define USE_XRANDR_DETECT 0
static const int X_REPROBE_MS = 15000;
#define USE_EDID_CHECK 1
>>>>>>> USA
#define REQUIRE_MODE_MATCH 1
#define BLIND_BURN_ON_HOTPLUG 1
#define PANEL_DEBUG_DUMP 1

#define MAX_PANELS 8

static const uint8_t CMD_RESET     = 0x00;
static const uint8_t CMD_UART_RECV = 0x01;
static const uint8_t CMD_SPI_WRITE = 0x02;
static const uint8_t CMD_FLASH2BMP = 0x03;

static const uint8_t CMD_SET_R     = 0x04;
static const uint8_t CMD_SET_G     = 0x05;
static const uint8_t CMD_SHOW_RGB  = 0x06;

static const uint8_t CMD_SET_R_ORI = 0x07;
static const uint8_t CMD_SET_G_ORI = 0x08;
static const uint8_t CMD_SHOW_ORI  = 0x09;

static const uint8_t CMD_SHOW_BMP  = 0x0A;
static const uint8_t CMD_ENTER_UPDATE = 0x0B;

#define RESET_DOES_REBOOT 0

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
        fprintf(stderr, "[WAIT] 等待 %s 出現（DP 燒錄功能不受影響）...\n", PORT);
        g_wait_logged = true;
    }
}

static void drop_serial(const char* why) {
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
    fprintf(stderr, "[WARN] UART 關閉 (%s)，DP 偵測與燒錄繼續運作\n", why);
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
//  共用小工具
// ══════════════════════════════════════════════════
static bool read_line(const char* path, char* buf, size_t n) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    bool ok = (fgets(buf, (int)n, f) != nullptr);
    fclose(f);
    if (!ok) return false;
    buf[strcspn(buf, "\r\n")] = '\0';
    return true;
}

static bool file_has(const char* path, const char* needle) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[128];
    bool hit = false;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, needle)) { hit = true; break; }
    }
    fclose(f);
    return hit;
}

// 把名稱附加到逗號分隔的清單
static void append_name(char* buf, size_t n, const char* name) {
    if (!buf || !n) return;
    size_t len = strlen(buf);
    if (len + 2 >= n) return;
    if (len) { buf[len++] = ','; buf[len] = '\0'; }
    std::snprintf(buf + len, n - len, "%s", name);
}

// ══════════════════════════════════════════════════
//  路徑 A：sysfs 偵測
// ══════════════════════════════════════════════════
static bool has_valid_edid(const char* conn) {
    char path[512];
    std::snprintf(path, sizeof(path), "/sys/class/drm/%s/edid", conn);
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    uint8_t hdr[8];
    size_t n = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (n < sizeof(hdr)) return false;
    static const uint8_t magic[8] =
        { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    return memcmp(hdr, magic, sizeof(magic)) == 0;
}

static bool sysfs_has_dp_connector() {
    DIR* d = opendir("/sys/class/drm");
    if (!d) return false;
    bool any = false;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        if (strncmp(e->d_name, "card", 4) != 0) continue;
        if (!strstr(e->d_name, "-DP-"))         continue;
        char path[512], val[64];
        std::snprintf(path, sizeof(path), "/sys/class/drm/%s/status", e->d_name);
        if (read_line(path, val, sizeof(val))) { any = true; break; }
    }
    closedir(d);
    return any;
}

// ★ 改為計數：回傳符合條件的 connector 數量 ★
static int sysfs_count_panels(char* names, size_t nlen) {
    DIR* d = opendir("/sys/class/drm");
    if (!d) return 0;

    int count = 0;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        if (strncmp(e->d_name, "card", 4) != 0) continue;
        if (!strstr(e->d_name, "-DP-"))         continue;

        char path[512], val[64];

        std::snprintf(path, sizeof(path), "/sys/class/drm/%s/status", e->d_name);
        if (!read_line(path, val, sizeof(val))) continue;
        if (strcmp(val, "connected") != 0)      continue;

#if USE_EDID_CHECK
        if (!has_valid_edid(e->d_name))         continue;
#endif

#if REQUIRE_MODE_MATCH
        std::snprintf(path, sizeof(path), "/sys/class/drm/%s/modes", e->d_name);
        if (!file_has(path, PANEL_MODE))        continue;
#endif

        append_name(names, nlen, e->d_name);
        if (++count >= MAX_PANELS) break;
    }
    closedir(d);
    return count;
}

static void dump_sysfs_connectors() {
    DIR* d = opendir("/sys/class/drm");
    if (!d) {
        fprintf(stderr, "[DBG ] 無法開啟 /sys/class/drm: %s\n", strerror(errno));
        return;
    }
    fprintf(stderr, "[DBG ] ---- /sys/class/drm ----\n");
    struct dirent* e;
    bool any = false;
    while ((e = readdir(d)) != nullptr) {
        if (strncmp(e->d_name, "card", 4) != 0) continue;
        if (!strchr(e->d_name, '-'))            continue;
        any = true;
        char path[512], st[64] = "?";
        std::snprintf(path, sizeof(path), "/sys/class/drm/%s/status", e->d_name);
        read_line(path, st, sizeof(st));
        std::snprintf(path, sizeof(path), "/sys/class/drm/%s/modes", e->d_name);
        bool m = file_has(path, PANEL_MODE);
        fprintf(stderr, "[DBG ]   %-22s status=%-12s edid=%d mode_match=%d\n",
                e->d_name, st, (int)has_valid_edid(e->d_name), (int)m);
    }
    if (!any)
        fprintf(stderr, "[DBG ]   (無任何 connector，可能 nvidia-drm.modeset=0)\n");
    closedir(d);
}

// ══════════════════════════════════════════════════
//  路徑 B：xrandr 偵測 (X server 層)
// ══════════════════════════════════════════════════
static char    g_xenv[512]       = "";
static bool    g_x_usable        = false;
static int64_t g_x_last_probe_ms = -1000000;
static bool    g_gdm_stopped     = false;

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

// ★ 改為計數：回傳符合條件的 output 數量，-1 = xrandr 不可用 ★
static int xrandr_count_panels(char* names, size_t nlen) {
    if (!g_x_usable || !g_xenv[0]) return -1;

    char cmd[768];
    std::snprintf(cmd, sizeof(cmd),
                  "timeout 3 env %s xrandr --query 2>/dev/null", g_xenv);

    FILE* p = popen(cmd, "r");
    if (!p) return -1;

    char line[512];
    char cur[64] = "";
    bool in_target = false, mode_ok = false, saw_screen = false;
    int  count = 0;

    auto finalize = [&]() {
        if (!in_target) return;
#if REQUIRE_MODE_MATCH
        if (!mode_ok) { in_target = false; return; }
#endif
        if (count < MAX_PANELS) {
            append_name(names, nlen, cur);
            count++;
        }
        in_target = false;
    };

    while (fgets(line, sizeof(line), p)) {
        if (line[0] == ' ' || line[0] == '\t') {
            if (in_target && strstr(line, PANEL_MODE)) mode_ok = true;
            continue;
        }
        finalize();
        if (strncmp(line, "Screen ", 7) == 0) { saw_screen = true; continue; }

        char nm[64], st[64];
        if (std::sscanf(line, "%63s %63s", nm, st) != 2) continue;
        if (strncmp(nm, "DP", 2) != 0)    continue;
        if (strcmp(st, "connected") != 0) continue;

        std::snprintf(cur, sizeof(cur), "%s", nm);
        in_target = true;
        mode_ok   = false;
    }
    finalize();
    pclose(p);

    if (!saw_screen) {
        g_x_usable = false;
        fprintf(stderr, "[WARN] xrandr 連線失效，標記 X 不可用\n");
        return -1;
    }
    return count;
}

static void dump_xrandr_connectors() {
    if (!g_x_usable || !g_xenv[0]) {
        fprintf(stderr, "[DBG ] X 不可用，略過 xrandr dump\n");
        return;
    }
    char cmd[768];
    std::snprintf(cmd, sizeof(cmd),
                  "timeout 3 env %s xrandr --query 2>/dev/null", g_xenv);
    FILE* p = popen(cmd, "r");
    if (!p) return;
    fprintf(stderr, "[DBG ] ---- xrandr ----\n");
    char line[512];
    while (fgets(line, sizeof(line), p)) {
        if (line[0] == ' ' || line[0] == '\t') continue;
        line[strcspn(line, "\r\n")] = '\0';
        fprintf(stderr, "[DBG ]   %s\n", line);
    }
    pclose(p);
}

// ══════════════════════════════════════════════════
//  統一偵測入口
//  回傳：>=0 面板數量, -1 = 無可用來源(盲眼)
// ══════════════════════════════════════════════════
static int panel_count(char* names, size_t nlen) {
    if (names && nlen) names[0] = '\0';

#if USE_XRANDR_DETECT
    if (!g_gdm_stopped) {
        if (!g_x_usable && now_ms() - g_x_last_probe_ms >= X_REPROBE_MS)
            probe_x_env();

        if (g_x_usable) {
            int c = xrandr_count_panels(names, nlen);
            if (c >= 0) return c;               // xrandr 正常，數字可信
        }
    }
#endif
    if (sysfs_has_dp_connector())
        return sysfs_count_panels(names, nlen);

    return -1;                                  // 盲眼
}

// ══════════════════════════════════════════════════
//  uevent netlink
// ══════════════════════════════════════════════════
static int g_uevt = -1;

static int open_uevent_socket() {
    struct sockaddr_nl nls;
    memset(&nls, 0, sizeof(nls));
    nls.nl_family = AF_NETLINK;
    nls.nl_pid    = getpid();
    nls.nl_groups = 1;

    int s = socket(PF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    if (s < 0) {
        fprintf(stderr, "[WARN] netlink socket 失敗: %s (改用純輪詢)\n", strerror(errno));
        return -1;
    }
    int rcvbuf = 1024 * 1024;
    if (setsockopt(s, SOL_SOCKET, SO_RCVBUFFORCE, &rcvbuf, sizeof(rcvbuf)) < 0)
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

    if (bind(s, (struct sockaddr*)&nls, sizeof(nls)) < 0) {
        fprintf(stderr, "[WARN] netlink bind 失敗: %s (改用純輪詢)\n", strerror(errno));
        close(s);
        return -1;
    }
    fprintf(stderr, "[OK  ] uevent 監聽已啟動\n");
    return s;
}

static bool read_drm_hotplug(int s) {
    if (s < 0) return false;
    char buf[8192];
    bool hit = false;
    while (true) {
        ssize_t len = recv(s, buf, sizeof(buf) - 1, MSG_DONTWAIT);
        if (len <= 0) {
            if (len < 0 && errno == ENOBUFS) {
                fprintf(stderr, "[WARN] uevent 緩衝溢出，強制複查面板\n");
                hit = true;
                continue;
            }
            break;
        }
        buf[len] = '\0';
        bool is_drm = false, is_hotplug = false;
        for (ssize_t i = 0; i < len; ) {
            const char* line = buf + i;
            if (strcmp(line, "SUBSYSTEM=drm") == 0) is_drm = true;
            if (strcmp(line, "HOTPLUG=1")     == 0) is_hotplug = true;
            i += (ssize_t)strlen(line) + 1;
        }
        if (is_drm && is_hotplug) hit = true;
    }
    return hit;
}

// ══════════════════════════════════════════════════
//  面板初始化 / 邊緣偵測（多面板版）
// ══════════════════════════════════════════════════
static int     g_last_count    = 0;      // 上次確認的面板數
static int64_t g_init_done_ms  = 0;
static int     g_burn_count    = 0;
static bool    g_burning       = false;  // ★ 燒錄進行中，擋掉一切重入

static bool in_cooldown() {
    return g_init_done_ms && (now_ms() - g_init_done_ms < SELF_EVENT_COOLDOWN_MS);
}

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

static int count_ft4222() {
    FILE* p = popen("timeout 10 ./I2C_Write --list 2>/dev/null", "r");
    if (!p) return -1;

    char line[256];
    int  n = 0;
    bool saw_header = false;
    while (fgets(line, sizeof(line), p)) {
        if (strstr(line, "FT4222 / Panel")) { saw_header = true; continue; }
        // 只算 "  [0] PANEL0  base=... OK" 這種行
        if (strstr(line, "base=0x") && strstr(line, "OK")) n++;
    }
    pclose(p);
    return saw_header ? n : -1;
}

static bool do_panel_init(const char* why, int panel_cnt) {
    int ft = count_ft4222();

    if (ft < 0) {
        fprintf(stderr, "[WARN] 無法取得 FT4222 數量，仍嘗試燒錄\n");
    } else {
        fprintf(stderr, "[CHK ] FT4222 %d 顆 / 面板 %d 片\n", ft, panel_cnt);
        if (panel_cnt > 0 && ft < panel_cnt)
            fprintf(stderr, "[WARN] ★ FT4222 只有 %d 顆，少於面板 %d 片，"
                            "將有面板不會被初始化 ★\n", ft, panel_cnt);
        if (panel_cnt > 0 && ft > panel_cnt)
            fprintf(stderr, "[WARN] FT4222 有 %d 顆但只認到 %d 片面板，"
                            "空的那顆會 I2C NAK 並拖慢燒錄\n", ft, panel_cnt);
    }

    int rc = run_cmd(why, "./I2C_Write --all", I2C_WRITE_TIMEOUT_SEC);
    report_burn_result(rc);

    // FT 數不足時，即使 rc==0 也不算完全成功
    if (rc == 0 && ft > 0 && panel_cnt > 0 && ft < panel_cnt)
        return false;
    return rc == 0;
}

static void burn_now(const char* why, const char* names, int64_t t_event, int count) {
    g_burn_count++;
    g_burning = true;

    fprintf(stderr, "[DP  ] #%d 偵測到 %d 片 %s 面板 [%s]，延遲 %lld ms → 立即燒錄全部 FT4222\n",
            g_burn_count, count, PANEL_MODE,
            (names && names[0]) ? names : "?",
            (long long)(now_ms() - t_event));

    if (PANEL_SETTLE_MS > 0) usleep(PANEL_SETTLE_MS * 1000);

    int64_t t0 = now_ms();
    do_panel_init(why, count);
    fprintf(stderr, "[DP  ] 燒錄耗時 %lld ms\n", (long long)(now_ms() - t0));

    // 排掉 I2C_Write 各片 PanelReset 造成的 hotplug 事件
    read_drm_hotplug(g_uevt);
    g_init_done_ms = now_ms();
    g_burning      = false;

<<<<<<< HEAD
    g_last_count = count;
=======
    // g_last_count = count;
>>>>>>> USA
}

// 等待面板數量穩定。回傳最終數量，-1 = 盲眼
static int wait_panel_stable(char* names, size_t nlen, int budget_ms) {
    int64_t t0 = now_ms();
    int     last = -2;
    int64_t last_change = t0;
    int     cur = 0;

    while (now_ms() - t0 < budget_ms) {
        cur = panel_count(names, nlen);
<<<<<<< HEAD
        if (cur < 0) return -1;                       // 盲眼，交給呼叫端

        if (cur != last) { last = cur; last_change = now_ms(); }

        if (cur >= EXPECT_PANELS) return cur;         // 湊齊了，不用再等
=======
        if (cur < 0) return -1;

        if (cur != last) { last = cur; last_change = now_ms(); }

        // 數量穩定夠久才採信；湊齊 EXPECT_PANELS 也要先穩定
>>>>>>> USA
        if (now_ms() - last_change >= PANEL_STABLE_MS) return cur;

        usleep(HOTPLUG_RETRY_MS * 1000);
    }
    return cur;
}

// 依數量變化決定動作
static void apply_count(const char* why, const char* names,
                        int cur, int64_t t_event) {
    if (in_cooldown()) {
        // 冷卻期只吸收事件，不更新基準；
        // 冷卻結束後 poll 會再比一次，該補燒的仍會補燒
        fprintf(stderr, "[DP  ] 冷卻期內偵測到 %d 片，暫不動作 (基準仍為 %d)\n",
                cur, g_last_count);
        return;
    }

    if (cur > g_last_count) {
        burn_now(why, names, t_event, cur);
    } else if (cur < g_last_count) {
        fprintf(stderr, "[DP  ] 面板數量 %d → %d (移除)\n", g_last_count, cur);
        g_last_count = cur;
    }
    // cur == g_last_count → 無變化，不動作
}

// 保險輪詢
static void panel_evaluate(const char* why) {
    if (g_burning) return;

    char names[256] = "";
    int64_t t0 = now_ms();
    int cur = panel_count(names, sizeof(names));

    if (cur < 0) return;                      // 盲眼，交給 hotplug 處理
    apply_count(why, names, cur, t0);
}

<<<<<<< HEAD
// ★ 收到 hotplug 事件 ★
=======
// ★ 收到 hotplug 事件 → 有面板就燒，拔除不燒 ★
>>>>>>> USA
static void on_hotplug_event() {
    if (g_burning) return;                    // 燒錄中，事件直接丟棄

    int64_t t_event = now_ms();
<<<<<<< HEAD
=======

    if (in_cooldown()) {                      // 擋 I2C_Write 自己造成的 reset 事件
        fprintf(stderr, "[DP  ] 冷卻期內收到 hotplug (%lld ms)，忽略\n",
                (long long)(now_ms() - g_init_done_ms));
        return;
    }

>>>>>>> USA
    if (HOTPLUG_SETTLE_MS > 0) usleep(HOTPLUG_SETTLE_MS * 1000);

    char names[256] = "";
    int cur = wait_panel_stable(names, sizeof(names), HOTPLUG_CONFIRM_MS);

<<<<<<< HEAD
    if (cur < 0) {                            // 盲眼模式
#if BLIND_BURN_ON_HOTPLUG
        if (in_cooldown()) return;
        fprintf(stderr, "[DP  ] 盲眼模式：hotplug 事件 → 直接燒錄全部 FT4222\n");
        burn_now("BLIND_HOTPLUG_I2C_INIT", "blind", t_event, 0);
=======
    if (cur == 0) {
        fprintf(stderr, "[DP  ] hotplug 後偵測到 0 片，判定為拔除，不燒錄\n");
        g_last_count = 0;
        return;
    }

    if (cur < 0) {                            // 盲眼：無法判斷插拔
#if BLIND_BURN_ON_HOTPLUG
        fprintf(stderr, "[DP  ] 盲眼模式：hotplug → 直接燒錄全部 FT4222\n");
        burn_now("BLIND_HOTPLUG_I2C_INIT", "blind", t_event, 0);
#else
        fprintf(stderr, "[DP  ] 盲眼模式且未啟用盲燒，忽略\n");
>>>>>>> USA
#endif
        return;
    }

<<<<<<< HEAD
    if (cur == g_last_count) {
        fprintf(stderr, "[DP  ] hotplug 後數量未變 (%d)，忽略\n", cur);
        return;
    }
    apply_count("HOTPLUG_I2C_INIT", names, cur, t_event);
=======
    fprintf(stderr, "[DP  ] hotplug 偵測到 %d 片，執行燒錄\n", cur);
    burn_now("HOTPLUG_I2C_INIT", names, t_event, cur);
>>>>>>> USA
}

// ══════════════════════════════════════════════════
static void pump_hotplug_once() {
    if (g_uevt < 0) return;
    if (read_drm_hotplug(g_uevt)) {
        fprintf(stderr, "[DP  ] 收到 DRM hotplug 事件\n");
        on_hotplug_event();
    }
}

static bool reopen_serial_within(int ms) {
    int64_t t0 = now_ms();
    while (now_ms() - t0 < ms) {
        g_next_serial_try_ms = 0;
        try_open_serial();
        if (g_fd >= 0) return true;
        pump_hotplug_once();
        usleep(200 * 1000);
    }
    return false;
}

// ─── 確保 framebuffer 可用 ─────────────────────────
static void ensure_fb_free() {
    if (g_gdm_stopped) return;
    fprintf(stderr, "[ACT ] First show: stopping gdm to free framebuffer...\n");
    run_cmd("STOP_GDM", "systemctl stop gdm3 || systemctl stop display-manager || true", 5);
    sleep(2);
    g_gdm_stopped = true;
    g_x_usable    = false;

    if (sysfs_has_dp_connector())
        fprintf(stderr, "[X   ] gdm 已停止，偵測來源切換為 sysfs\n");
    else
        fprintf(stderr, "[X   ] gdm 已停止且 sysfs 無 DP connector，"
                        "偵測進入盲眼模式 (每次 hotplug 直接燒錄)\n");
}

// ─── 顯示流程 ──────────────────────────────────────
static int run_show_rgb(uint8_t rVal, uint8_t gVal, uint8_t bVal) {
    ensure_fb_free();
    char cmd[384];
#if USE_VT_GRAPHICS
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc test.bin --also-bmp --color W "
        "--gray-r %d --gray-g %d --gray-b %d --fb --fbdev %s --vt", (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc test.bin --also-bmp --color W "
        "--gray-r %d --gray-g %d --gray-b %d --fb --fbdev %s", (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#endif
    int rc = run_cmd("RENDER+SHOW(RGB-merge)", cmd, 10);
    if (rc != 0) fprintf(stderr, "[ERR ] render/show failed (code=%d)\n", rc);
    return rc;
}

static int run_show_ori(uint8_t rVal, uint8_t gVal, uint8_t bVal) {
    ensure_fb_free();
    char cmd[384];
#if USE_VT_GRAPHICS
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc test.bin --fb --ori -r %d -g %d -b %d --fbdev %s --vt",
        (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc test.bin --fb --ori -r %d -g %d -b %d --fbdev %s",
        (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#endif
    int rc = run_cmd("RENDER+SHOW(ORI)", cmd, 10);
    if (rc != 0) fprintf(stderr, "[ERR ] ori render/show failed (code=%d)\n", rc);
    return rc;
}

static int run_show_bmp(uint8_t idx) {
    if (idx < 1 || idx > BMP_MAX) {
        fprintf(stderr, "[ERR ] invalid bmp index %d (allow 1~%d)\n", (int)idx, BMP_MAX);
        return -1;
    }
    char path[256];
    std::snprintf(path, sizeof(path), "%s/%d.bmp", BMP_DIR, (int)idx);
    if (access(path, R_OK) != 0) {
        fprintf(stderr, "[ERR ] cannot read %s: %s\n", path, strerror(errno));
        return -1;
    }
    ensure_fb_free();
    char cmd[384];
#if USE_VT_GRAPHICS
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc --show \"%s\" --fb --fbdev %s --vt --fit", path, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc --show \"%s\" --fb --fbdev %s --fit", path, FB_DEV);
#endif
    int rc = run_cmd("SHOW_BMP", cmd, 10);
    if (rc != 0) fprintf(stderr, "[ERR ] show bmp failed (code=%d)\n", rc);
    return rc;
}

// ─── 主迴圈 ──────────────────────────────────────
int main() {
    if (geteuid() != 0) {
        fprintf(stderr, "[ERR] 需要 sudo 執行\n");
        return 1;
    }

    fprintf(stderr, "===== CDMC Control Daemon =====\n");
    fprintf(stderr, "[CFG ] 目標模式 %s，預期面板數 %d，燒錄逾時 %d 秒\n",
            PANEL_MODE, EXPECT_PANELS, I2C_WRITE_TIMEOUT_SEC);

    if (chdir(WORK_DIR) != 0) {
        fprintf(stderr, "[ERR] cd %s: %s\n", WORK_DIR, strerror(errno));
        return 1;
    }

    try_open_serial();
    g_uevt = open_uevent_socket();

#if USE_XRANDR_DETECT
    probe_x_env();
#endif

#if PANEL_DEBUG_DUMP
    dump_xrandr_connectors();
    dump_sysfs_connectors();
#endif

    // 啟動時等待面板出現，並等數量穩定後一次燒完
    {
        char names[256] = "";
        int64_t t0 = now_ms();
        int cur = 0;

        for (int i = 0; i < PANEL_WAIT_SEC * 10; i++) {
            cur = panel_count(names, sizeof(names));
            if (cur > 0) break;
            usleep(100 * 1000);
        }

        if (cur > 0) {
            if (cur < EXPECT_PANELS) {
                fprintf(stderr, "[DP  ] 目前 %d 片，等待其餘面板出現...\n", cur);
                cur = wait_panel_stable(names, sizeof(names), STARTUP_STABLE_MS);
            }
            if (cur > 0)
                burn_now("STARTUP_I2C_INIT", names, t0, cur);
        } else if (cur == 0) {
            fprintf(stderr, "[WARN] %d 秒內未偵測到 %s 面板，等待熱插拔\n",
                    PANEL_WAIT_SEC, PANEL_MODE);
        } else {
            fprintf(stderr, "[WARN] 無可用偵測來源 (盲眼模式)，等待 hotplug\n");
        }
    }

    // 啟動時先讀一次 SPI Flash
    {
        int rc = run_cmd("STARTUP_SPI_READ", "./SPIread", 10);
        if (rc != 0)
            fprintf(stderr, "[WARN] 啟動讀取 SPIread 失敗 (code=%d)，繼續啟動\n", rc);
        else
            fprintf(stderr, "[OK  ] 啟動讀取 SPIread 完成\n");
    }

    read_drm_hotplug(g_uevt);
    fprintf(stderr, "[OK] Listening...%s\n",
            g_fd < 0 ? " (UART 尚未就緒，僅 DP 燒錄功能)" : "");

    uint8_t R_val = 0, G_val = 0, B_val = 0;
    uint8_t R_ori = 0, G_ori = 0, B_ori = 0;

    while (true) {
        try_open_serial();

        struct pollfd pfd[2];
        int idx_ser = -1, idx_uev = -1, nfds = 0;

        if (g_fd >= 0) {
            pfd[nfds].fd = g_fd;   pfd[nfds].events = POLLIN;
            pfd[nfds].revents = 0; idx_ser = nfds++;
        }
        if (g_uevt >= 0) {
            pfd[nfds].fd = g_uevt; pfd[nfds].events = POLLIN;
            pfd[nfds].revents = 0; idx_uev = nfds++;
        }

        int pr;
        if (nfds == 0) {
            usleep(POLL_TIMEOUT_MS * 1000);
            pr = 0;
        } else {
            pr = poll(pfd, nfds, POLL_TIMEOUT_MS);
        }

        if (pr < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] poll: %s\n", strerror(errno));
            if (idx_ser >= 0) drop_serial("poll error");
            continue;
        }

        if (pr == 0) {
<<<<<<< HEAD
            panel_evaluate("POLL_I2C_INIT");
=======
            // panel_evaluate("POLL_I2C_INIT");
>>>>>>> USA
            continue;
        }

        // ── DRM hotplug 事件（優先處理）──
        if (idx_uev >= 0 && (pfd[idx_uev].revents & POLLIN)) {
            if (read_drm_hotplug(g_uevt)) {
                fprintf(stderr, "[DP  ] 收到 DRM hotplug 事件\n");
                on_hotplug_event();
            }
            continue;
        }

        if (idx_uev >= 0 &&
            (pfd[idx_uev].revents & (POLLERR | POLLHUP | POLLNVAL))) {
            fprintf(stderr, "[WARN] uevent socket 異常 (revents=0x%X)，重新開啟\n",
                    pfd[idx_uev].revents);
            close(g_uevt);
            g_uevt = open_uevent_socket();
            panel_evaluate("RECOVER_I2C_INIT");
            continue;
        }

        if (idx_ser < 0) continue;

        if (pfd[idx_ser].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            char msg[64];
            std::snprintf(msg, sizeof(msg), "revents=0x%X", pfd[idx_ser].revents);
            drop_serial(msg);
            continue;
        }

        if (!(pfd[idx_ser].revents & POLLIN)) continue;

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
            fprintf(stderr, "[ACT ] Reset\n");
            tcflush(g_fd, TCIOFLUSH);
            #if RESET_DOES_REBOOT
                delay_before_ack();
                send_ack(g_fd, frame);
                if (g_fd >= 0) { close(g_fd); g_fd = -1; }
                sleep(1);
                sync();
                reboot(RB_AUTOBOOT);
                return 0;
            #else
            {
                g_burning = true;

                char names0[256] = "";
                int c0 = panel_count(names0, sizeof(names0));   // ← 先量一次

                bool ok = do_panel_init("RESET_I2C_INIT", c0 > 0 ? c0 : 0);
                read_drm_hotplug(g_uevt);
                g_init_done_ms = now_ms();
                g_burning = false;

                char names[256] = "";
                int c = panel_count(names, sizeof(names));
                g_last_count = (c > 0) ? c : 0;

                delay_before_ack();
                send_result(g_fd, frame, ok);
            }
            #endif
            break;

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
            int rc = run_cmd("SPI_WRITE", "./SPIwrite test.bin", 30);
            delay_before_ack();
            send_result(g_fd, frame, rc == 0);
            break;
        }

        // case CMD_FLASH2BMP:
        // {
        //     int rc = run_cmd("FLASH2BMP", "./cdmc test.bin ./bmp", 30);
        //     delay_before_ack();
        //     send_result(g_fd, frame, rc == 0);
        //     break;
        // }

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
            fprintf(stderr, "[ACT ] Show ORI  R=%d  G=%d  B=%d\n",
                    (int)R_ori, (int)G_ori, (int)B_ori);
            int rc = run_show_ori(R_ori, G_ori, B_ori);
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
            if (g_fd   >= 0) close(g_fd);
            if (g_uevt >= 0) close(g_uevt);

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