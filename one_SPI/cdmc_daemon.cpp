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

#include <dirent.h>              // DP 偵測：掃 /sys/class/drm、/run/user、/home
#include <poll.h>                // 主迴圈多路等待
#include <sys/socket.h>          // uevent netlink
#include <linux/netlink.h>

// ─── 設定 ─────────────────────────────────────────
static const char*   PORT      = "/dev/ttyUSB0";
static const speed_t BAUD      = B3000000;
static const char*   WORK_DIR  = "/home/auo/Desktop/CDMC/one_SPI";

static const char*   SHOW_DIR  = "./show";
static const char*   FB_DEV    = "/dev/fb0";

static const char*   BMP_DIR   = "./test";
static const int     BMP_MAX   = 4;

#define USE_VT_GRAPHICS 1

// ═══ DP 面板偵測 / 立即燒錄設定 ═══════════════════
static const char*   PANEL_MODE = "1036x660";     // 目標面板解析度

// ★ 熱插拔反應速度（重點）★
static const int HOTPLUG_SETTLE_MS   = 0;    // 收到 uevent 後先等多久 (0 = 完全不等)
static const int HOTPLUG_CONFIRM_MS  = 4000; // 收到事件後最多花多久確認面板
static const int HOTPLUG_RETRY_MS    = 60;   // 確認迴圈的重試間隔
static const int PANEL_SETTLE_MS     = 0;    // 確認到面板後、燒錄前的緩衝 (0 = 立即燒)

// I2C_Write 的 PanelReset 自己會造成 hotplug，這段時間內的事件全部吸收
static const int SELF_EVENT_COOLDOWN_MS = 3000;

static const int PANEL_WAIT_SEC   = 8;    // 開機時最多等幾秒
static const int POLL_TIMEOUT_MS  = 1000; // 沒事件時的保險複查間隔

// ═══ 偵測來源設定 ═══════════════════════════════
// 1 = 優先用 xrandr (X server 層，NVIDIA 專有驅動下較準)
#define USE_XRANDR_DETECT 1

// X 環境探測失敗後，隔多久重試一次 (ms)
static const int X_REPROBE_MS = 15000;

// sysfs 路徑是否檢查 EDID (NVIDIA 下常為空檔，預設關閉)
#define USE_EDID_CHECK 0

// 是否要求模式清單內含 PANEL_MODE
#define REQUIRE_MODE_MATCH 1

// ★ 盲眼模式 ★
// gdm 被停掉後 X 會死；若 sysfs 也看不到任何 DP connector，
// 就無從判斷面板狀態。此時把「每個 DRM hotplug 事件」直接當成插入來燒錄。
// 拔除事件也會觸發一次燒錄，但 I2C_Write 會自行失敗，無副作用。
#define BLIND_BURN_ON_HOTPLUG 1

// 啟動時印出所有 connector 的偵測細節 (排錯用)
#define PANEL_DEBUG_DUMP 1

// ─── 命令 ─────────────────────────────────────────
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

static const uint8_t EXPECT_VALUE  = 0x01;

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

static int wait_serial() {
    int fd = -1;
    for (int i = 0; ; i++) {
        fd = open_serial();
        if (fd >= 0) break;
        if (i == 0)  fprintf(stderr, "[WAIT] 等待 %s 出現...\n", PORT);
        if (i == 60) fprintf(stderr, "[WARN] 已等待 60 秒，仍持續重試\n");
        sleep(1);
    }
    fprintf(stderr, "[OK  ] %s 已開啟\n", PORT);
    return fd;
}

// ─── 讀 / 寫 ─────────────────────────────────────
static bool read_full(int fd, uint8_t* buf, int n) {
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
    bool ok = write_full(fd, frame, 2);
    fprintf(stderr, ok ? "[ACK ] echo %02X %02X\n" : "[ERR ] echo failed\n",
            frame[0], frame[1]);
    return ok;
}

static bool send_result(int fd, const uint8_t* frame, bool ok) {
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
                  "timeout --preserve-status %d %s", timeout_sec, cmd);

    fprintf(stderr, "\n[RUN] %s -> %s\n", desc, wrapped_cmd);
    int rc = system(wrapped_cmd);
    if (rc == -1) { fprintf(stderr, "[ERR] system() failed\n"); return -1; }
    if (WIFEXITED(rc)) {
        int code = WEXITSTATUS(rc);
        if (code == 124 || code == 137)
            fprintf(stderr, "[ERR] %s 執行超時 (%d 秒強制中斷)\n", desc, timeout_sec);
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

// sysfs 裡是否看得到任何 DP connector（判斷這條路通不通）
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

static bool sysfs_panel_connected(char* name, size_t nlen) {
    DIR* d = opendir("/sys/class/drm");
    if (!d) return false;

    bool found = false;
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

        if (name && nlen) std::snprintf(name, nlen, "%s", e->d_name);
        found = true;
        break;
    }
    closedir(d);
    return found;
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
static char    g_last_conn[64]   = "";

static bool try_x_env(const char* disp, const char* xauth) {
    char cmd[768];
    if (xauth && xauth[0])
        std::snprintf(cmd, sizeof(cmd),
            "timeout 3 env DISPLAY=%s XAUTHORITY=%s xrandr --query 2>/dev/null",
            disp, xauth);
    else
        std::snprintf(cmd, sizeof(cmd),
            "timeout 3 env DISPLAY=%s xrandr --query 2>/dev/null", disp);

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
            std::snprintf(g_xenv, sizeof(g_xenv), "DISPLAY=%s XAUTHORITY=%s", disp, xauth);
        else
            std::snprintf(g_xenv, sizeof(g_xenv), "DISPLAY=%s", disp);
    }
    return ok;
}

static bool probe_x_env() {
    g_x_last_probe_ms = now_ms();
    g_xenv[0] = '\0';

    static const char* displays[] = { ":0", ":1", nullptr };

    char cands[24][256];
    int  nc = 0;
    cands[nc][0] = '\0'; nc++;                      // 靠 root 自己的環境

    {
        DIR* d = opendir("/run/user");
        if (d) {
            struct dirent* e;
            while ((e = readdir(d)) != nullptr && nc < 20) {
                if (e->d_name[0] == '.') continue;
                std::snprintf(cands[nc], sizeof(cands[0]),
                              "/run/user/%s/gdm/Xauthority", e->d_name); nc++;
                if (nc >= 20) break;
                std::snprintf(cands[nc], sizeof(cands[0]),
                              "/run/user/%s/.Xauthority", e->d_name); nc++;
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
                              "/home/%s/.Xauthority", e->d_name); nc++;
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

static bool xrandr_panel_connected(char* name, size_t nlen) {
    if (!g_x_usable || !g_xenv[0]) return false;

    char cmd[768];
    std::snprintf(cmd, sizeof(cmd),
                  "timeout 3 env %s xrandr --query 2>/dev/null", g_xenv);

    FILE* p = popen(cmd, "r");
    if (!p) return false;

    char line[512];
    char cur[64] = "", hit_name[64] = "";
    bool in_target = false, mode_ok = false, found = false, saw_screen = false;

    auto finalize = [&]() {
        if (!in_target || found) { in_target = false; return; }
#if REQUIRE_MODE_MATCH
        if (!mode_ok) { in_target = false; return; }
#endif
        found = true;
        std::snprintf(hit_name, sizeof(hit_name), "%s", cur);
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
        return false;
    }
    if (found && name && nlen) std::snprintf(name, nlen, "%s", hit_name);
    return found;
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
//  回傳：1 = 面板已連接, 0 = 未連接, -1 = 無可用來源(盲眼)
// ══════════════════════════════════════════════════
static int panel_state(char* name, size_t nlen) {
#if USE_XRANDR_DETECT
    if (!g_gdm_stopped) {
        if (!g_x_usable && now_ms() - g_x_last_probe_ms >= X_REPROBE_MS)
            probe_x_env();

        if (g_x_usable) {
            char nm[64] = "";
            if (xrandr_panel_connected(nm, sizeof(nm))) {
                std::snprintf(g_last_conn, sizeof(g_last_conn), "%s", nm);
                if (name && nlen) std::snprintf(name, nlen, "%s", nm);
                return 1;
            }
            if (g_x_usable) return 0;   // xrandr 正常，只是沒接 → 確定未連接
        }
    }
#endif
    if (sysfs_has_dp_connector()) {
        char nm[64] = "";
        if (sysfs_panel_connected(nm, sizeof(nm))) {
            std::snprintf(g_last_conn, sizeof(g_last_conn), "%s", nm);
            if (name && nlen) std::snprintf(name, nlen, "%s", nm);
            return 1;
        }
        return 0;
    }
    return -1;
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

// 把佇列排乾，回傳這批裡有沒有 DRM hotplug 事件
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
//  面板初始化 / 邊緣偵測
// ══════════════════════════════════════════════════
static bool    g_panel_ready   = false;
static int64_t g_init_done_ms  = 0;
static int     g_burn_count    = 0;

static bool in_cooldown() {
    return g_init_done_ms && (now_ms() - g_init_done_ms < SELF_EVENT_COOLDOWN_MS);
}

static bool do_panel_init(const char* why) {
    int rc = run_cmd(why, "./I2C_Write", 20);
    if (rc != 0) {
        fprintf(stderr, "[WARN] I2C init 失敗 (code=%d)\n", rc);
        return false;
    }
    fprintf(stderr, "[OK  ] I2C init 完成\n");
    return true;
}

// ★ 立即燒錄 ★
static void burn_now(const char* why, const char* conn, int64_t t_event) {
    g_burn_count++;
    fprintf(stderr, "[DP  ] #%d 偵測到 %s 面板 on %s，延遲 %lld ms → 立即燒錄\n",
            g_burn_count, PANEL_MODE, (conn && conn[0]) ? conn : "?",
            (long long)(now_ms() - t_event));

    if (PANEL_SETTLE_MS > 0) usleep(PANEL_SETTLE_MS * 1000);

    g_panel_ready  = do_panel_init(why);
    g_init_done_ms = now_ms();

    // 排掉 I2C_Write 的 PanelReset 自己造成的 hotplug 事件
    read_drm_hotplug(g_uevt);
    g_init_done_ms = now_ms();
}

// 一般狀態評估（保險輪詢用）
static void panel_evaluate(const char* why) {
    char conn[64] = "";
    int64_t t0 = now_ms();
    int st = panel_state(conn, sizeof(conn));

    if (st < 0) return;                       // 盲眼模式，交給 hotplug 處理

    if (in_cooldown()) {                      // 冷卻期：吸收自身造成的變化
        if (st == 1) g_panel_ready = true;
        else         g_panel_ready = false;
        return;
    }

    if (st == 1 && !g_panel_ready) {
        burn_now(why, conn, t0);
    } else if (st == 0 && g_panel_ready) {
        fprintf(stderr, "[DP  ] 面板移除\n");
        g_panel_ready = false;
    }
}

// ★ 收到 hotplug 事件：快速確認並立即燒錄 ★
static void on_hotplug_event() {
    int64_t t_event = now_ms();

    if (HOTPLUG_SETTLE_MS > 0) usleep(HOTPLUG_SETTLE_MS * 1000);

    bool blind = false;

    while (now_ms() - t_event < HOTPLUG_CONFIRM_MS) {
        char conn[64] = "";
        int st = panel_state(conn, sizeof(conn));

        if (st < 0) { blind = true; break; }

        if (in_cooldown()) {                  // 自身 PanelReset 造成的重連
            if (st == 1) g_panel_ready = true;
            return;
        }

        if (st == 1) {
            if (!g_panel_ready) burn_now("HOTPLUG_I2C_INIT", conn, t_event);
            return;                           // 已在燒或已就緒
        }

        if (st == 0 && g_panel_ready) {       // 確定是拔除
            fprintf(stderr, "[DP  ] 面板移除 (延遲 %lld ms)\n",
                    (long long)(now_ms() - t_event));
            g_panel_ready = false;
            return;
        }

        usleep(HOTPLUG_RETRY_MS * 1000);      // 尚未成立，繼續等 link training
    }

#if BLIND_BURN_ON_HOTPLUG
    if (blind) {
        if (in_cooldown()) return;
        fprintf(stderr, "[DP  ] 盲眼模式：hotplug 事件 → 直接燒錄\n");
        burn_now("BLIND_HOTPLUG_I2C_INIT", "blind", t_event);
        return;
    }
#endif

    if (!blind)
        fprintf(stderr, "[DP  ] hotplug 後 %d ms 內未確認到 %s，忽略\n",
                HOTPLUG_CONFIRM_MS, PANEL_MODE);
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
        "./cdmc_bin_to_bmp test.bin %s --color W "
        "--gray-r %d --gray-g %d --gray-b %d --fb --fbdev %s --vt",
        SHOW_DIR, (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc_bin_to_bmp test.bin %s --color W "
        "--gray-r %d --gray-g %d --gray-b %d --fb --fbdev %s",
        SHOW_DIR, (int)rVal, (int)gVal, (int)bVal, FB_DEV);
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
        "./cdmc_bin_to_bmp test.bin --fb --ori -r %d -g %d -b %d --fbdev %s --vt",
        (int)rVal, (int)gVal, (int)bVal, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc_bin_to_bmp test.bin --fb --ori -r %d -g %d -b %d --fbdev %s",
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
        "./cdmc_bin_to_bmp --show \"%s\" --fb --fbdev %s --vt --fit", path, FB_DEV);
#else
    std::snprintf(cmd, sizeof(cmd),
        "./cdmc_bin_to_bmp --show \"%s\" --fb --fbdev %s --fit", path, FB_DEV);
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

    if (chdir(WORK_DIR) != 0) {
        fprintf(stderr, "[ERR] cd %s: %s\n", WORK_DIR, strerror(errno));
        return 1;
    }

    int fd = wait_serial();
    g_uevt = open_uevent_socket();

#if USE_XRANDR_DETECT
    probe_x_env();
#endif

#if PANEL_DEBUG_DUMP
    dump_xrandr_connectors();
    dump_sysfs_connectors();
#endif

    // 啟動時等待面板出現
    {
        char conn[64] = "";
        int64_t t0 = now_ms();
        bool got = false;
        for (int i = 0; i < PANEL_WAIT_SEC * 10; i++) {
            if (panel_state(conn, sizeof(conn)) == 1) { got = true; break; }
            usleep(100 * 1000);
        }
        if (got)
            burn_now("STARTUP_I2C_INIT", conn, t0);
        else
            fprintf(stderr, "[WARN] %d 秒內未偵測到 %s 面板，等待熱插拔\n",
                    PANEL_WAIT_SEC, PANEL_MODE);
    }

    // 啟動時先讀一次 SPI Flash
    {
        int rc = run_cmd("STARTUP_SPI_READ", "./SPIread", 10);
        if (rc != 0)
            fprintf(stderr, "[WARN] 啟動讀取 SPIread 失敗 (code=%d)，繼續啟動\n", rc);
        else
            fprintf(stderr, "[OK  ] 啟動讀取 SPIread 完成\n");
    }

    read_drm_hotplug(g_uevt);   // 清掉啟動過程累積的事件
    fprintf(stderr, "[OK] Listening...\n");

    uint8_t R_val = 0, G_val = 0, B_val = 0;
    uint8_t R_ori = 0, G_ori = 0, B_ori = 0;

    while (true) {
        struct pollfd pfd[2];
        int nfds = 1;
        pfd[0].fd = fd; pfd[0].events = POLLIN; pfd[0].revents = 0;
        if (g_uevt >= 0) {
            pfd[1].fd = g_uevt; pfd[1].events = POLLIN; pfd[1].revents = 0;
            nfds = 2;
        }

        int pr = poll(pfd, nfds, POLL_TIMEOUT_MS);

        if (pr < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[ERR] poll: %s\n", strerror(errno));
            close(fd);
            sleep(1);
            fd = wait_serial();
            continue;
        }

        if (pr == 0) {                       // 保險複查
            panel_evaluate("POLL_I2C_INIT");
            continue;
        }

        // ── DRM hotplug 事件（優先處理，反應速度最重要）──
        if (nfds == 2 && (pfd[1].revents & POLLIN)) {
            if (read_drm_hotplug(g_uevt)) {
                fprintf(stderr, "[DP  ] 收到 DRM hotplug 事件\n");
                on_hotplug_event();
            }
            continue;
        }

        if (nfds == 2 && (pfd[1].revents & (POLLERR | POLLHUP | POLLNVAL))) {
            fprintf(stderr, "[WARN] uevent socket 異常 (revents=0x%X)，重新開啟\n",
                    pfd[1].revents);
            close(g_uevt);
            g_uevt = open_uevent_socket();
            panel_evaluate("RECOVER_I2C_INIT");
            continue;
        }

        // ── UART 斷線 ──
        if (pfd[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fprintf(stderr, "[ERR] UART 斷線 (revents=0x%X)，重新開啟\n", pfd[0].revents);
            close(fd);
            sleep(1);
            fd = wait_serial();
            continue;
        }

        if (!(pfd[0].revents & POLLIN)) continue;

        uint8_t frame[2];
        if (!read_full(fd, frame, 2)) {
            close(fd);
            sleep(1);
            fd = wait_serial();
            continue;
        }

        uint8_t cmd = frame[0];
        uint8_t val = frame[1];
        fprintf(stderr, "[CMD ] cmd=%02X val=%02X\n", cmd, val);

        switch (cmd) {
        case CMD_RESET:
            fprintf(stderr, "[ACT ] Reset\n");
            tcflush(fd, TCIOFLUSH);
            #if RESET_DOES_REBOOT
                delay_before_ack();
                send_ack(fd, frame);
                close(fd);
                sleep(1);
                sync();
                reboot(RB_AUTOBOOT);
                return 0;
            #else
            {
                bool ok = do_panel_init("RESET_I2C_INIT");
                g_panel_ready  = ok;
                g_init_done_ms = now_ms();
                read_drm_hotplug(g_uevt);
                g_init_done_ms = now_ms();

                delay_before_ack();
                send_result(fd, frame, ok);
            }
            #endif
            break;

        case CMD_UART_RECV:
            fprintf(stderr, "[ACT ] Closing UART, running ./uart ...\n");
            close(fd);
            {
                int rc = run_cmd("UART_RECV", "./uart", 60);
                fd = wait_serial();
                delay_before_ack();
                send_result(fd, frame, rc == 0);
            }
            fprintf(stderr, "[OK  ] Listening again...\n");
            break;

        case CMD_SPI_WRITE:
        {
            int rc = run_cmd("SPI_WRITE", "./SPIwrite test.bin", 30);
            delay_before_ack();
            send_result(fd, frame, rc == 0);
            break;
        }

        case CMD_FLASH2BMP:
        {
            int rc = run_cmd("FLASH2BMP", "./cdmc_bin_to_bmp test.bin ./bmp", 30);
            delay_before_ack();
            send_result(fd, frame, rc == 0);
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
            int rc = run_show_rgb(R_val, G_val, B_val);
            delay_before_ack();
            send_result(fd, frame, rc == 0);
            R_val = G_val = B_val = 0;
            break;
        }

        case CMD_SET_R_ORI:
            R_ori = val;
            fprintf(stderr, "[ACT ] Set R_ori=%d (不顯示)\n", (int)R_ori);
            delay_before_ack();
            send_ack(fd, frame);
            break;

        case CMD_SET_G_ORI:
            G_ori = val;
            fprintf(stderr, "[ACT ] Set G_ori=%d (不顯示)\n", (int)G_ori);
            delay_before_ack();
            send_ack(fd, frame);
            break;

        case CMD_SHOW_ORI:
        {
            B_ori = val;
            fprintf(stderr, "[ACT ] Show ORI  R=%d  G=%d  B=%d\n",
                    (int)R_ori, (int)G_ori, (int)B_ori);
            int rc = run_show_ori(R_ori, G_ori, B_ori);
            delay_before_ack();
            send_result(fd, frame, rc == 0);
            R_ori = G_ori = B_ori = 0;
            break;
        }

        case CMD_SHOW_BMP:
        {
            fprintf(stderr, "[ACT ] Show BMP  index=%d\n", (int)val);
            int rc = run_show_bmp(val);
            delay_before_ack();
            send_result(fd, frame, rc == 0);
            break;
        }

        case CMD_ENTER_UPDATE:
        {
            delay_before_ack();
            send_ack(fd, frame);
            close(fd);
            if (g_uevt >= 0) close(g_uevt);
            system("systemctl start --no-block cdmc-recv.service");
            return 0;
        }

        default:
            fprintf(stderr, "[WARN] unknown cmd 0x%02X (no ack)\n", cmd);
            break;
        }
    }
    return 0;
}