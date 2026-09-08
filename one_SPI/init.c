/* gcc -Wall -O2 -o init init.c -lgpiod
 *
 * 按下 GPIO35 → 執行 ./I2C_Write
 *   sudo ./init                    按鍵觸發，PBI 模式燒兩片
 *   sudo ./init fd                 按鍵觸發，User_Code 模式
 *   sudo ./init --panel 0          按鍵觸發，只燒第 0 片
 *   sudo ./init --once             不等按鍵，立刻跑一次（測試用）
 * 除了 --once 之外的參數全部原封不動轉給 I2C_Write。
 */
#include <gpiod.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libgen.h>
#include <limits.h>
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>

#define GPIO_CHIP    "gpiochip0"
#define GPIO_LINE    105
#define CONSUMER     "cdmc-trigger"
#define DEBOUNCE_US  30000
#define CHILD_NAME   "I2C_Write"
#define MAX_FWD_ARGS 32

static volatile sig_atomic_t g_run = 1;
static char g_dir[PATH_MAX];

static void on_signal(int s) { (void)s; g_run = 0; }

static void resolve_selfdir(void)
{
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n < 0) { strcpy(g_dir, "."); return; }
    buf[n] = '\0';
    snprintf(g_dir, sizeof(g_dir), "%s", dirname(buf));
}

static void stamp(void)
{
    time_t t = time(NULL);
    struct tm tm;
    char b[32];
    localtime_r(&t, &tm);
    strftime(b, sizeof(b), "%H:%M:%S", &tm);
    printf("[%s] ", b);
}

/* 執行 I2C_Write，回傳它的 exit code；-1 表示無法執行 */
static int run_i2c_write(char *const fwd[], int fwdCount)
{
    char prog[PATH_MAX];
    char *argvBuf[MAX_FWD_ARGS + 2];
    int i;

    snprintf(prog, sizeof(prog), "%s/%s", g_dir, CHILD_NAME);
    if (access(prog, X_OK) != 0) {
        fprintf(stderr, "[錯誤] 無法執行 %s: %s\n", prog, strerror(errno));
        return -1;
    }

    argvBuf[0] = (char *)CHILD_NAME;
    for (i = 0; i < fwdCount; i++)
        argvBuf[i + 1] = fwd[i];
    argvBuf[fwdCount + 1] = NULL;

    stamp();
    printf("執行 %s", CHILD_NAME);
    for (i = 0; i < fwdCount; i++) printf(" %s", fwd[i]);
    printf("\n");
    fflush(stdout);

    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return -1; }

    if (pid == 0) {
        /* 關鍵：I2C_Write 是用 -rpath,. build 的，
           必須把 cwd 切到它旁邊才找得到 libft4222.so */
        if (chdir(g_dir) != 0) perror("chdir");
        signal(SIGINT,  SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        execv(prog, argvBuf);
        perror("execv");
        _exit(127);
    }

    int st;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) { perror("waitpid"); return -1; }
    }

    if (WIFSIGNALED(st)) {
        fprintf(stderr, "[錯誤] %s 被 signal %d 終止\n",
                CHILD_NAME, WTERMSIG(st));
        return -1;
    }
    if (!WIFEXITED(st)) return -1;

    int rc = WEXITSTATUS(st);
    stamp();
    if (rc == 0)
        printf("燒錄成功\n");
    else if (rc == 0xFF)
        printf("失敗：參數錯誤或找不到 FT4222（rc=0xFF）\n");
    else if (rc == 127)
        printf("失敗：執行檔或動態庫載入失敗（rc=127，檢查 libft4222.so）\n");
    else {
        printf("失敗 bitmask=0x%02X →", rc);
        for (int b = 0; b < 8; b++)
            if (rc & (1 << b)) printf(" PANEL%d", b);
        printf("\n");
    }
    return rc;
}

/* 燒錄期間累積的邊緣事件全部丟掉，避免手抖連續觸發 */
static void drain_events(struct gpiod_line *line)
{
    struct timespec zero = { 0, 0 };
    struct gpiod_line_event ev;
    int dropped = 0;
    while (gpiod_line_event_wait(line, &zero) == 1) {
        if (gpiod_line_event_read(line, &ev) < 0) break;
        dropped++;
    }
    if (dropped) printf("[提示] 丟棄 %d 個排隊中的事件\n", dropped);
}

int main(int argc, char **argv)
{
    char *fwd[MAX_FWD_ARGS];
    int   fwdCount = 0;
    int   once = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--once")) { once = 1; continue; }
        if (fwdCount < MAX_FWD_ARGS) fwd[fwdCount++] = argv[i];
    }

    resolve_selfdir();

    if (geteuid() != 0)
        fprintf(stderr, "[警告] 未以 root 執行，GPIO 與 FT4222 可能開不起來\n");

    if (once)
        return run_i2c_write(fwd, fwdCount) == 0 ? 0 : 1;

    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);

    struct gpiod_chip *chip = gpiod_chip_open_by_name(GPIO_CHIP);
    if (!chip) { perror("開啟 gpiochip 失敗"); return 1; }

    struct gpiod_line *line = gpiod_chip_get_line(chip, GPIO_LINE);
    if (!line) { perror("取得 line 失敗"); gpiod_chip_close(chip); return 1; }

    if (gpiod_line_request_falling_edge_events(line, CONSUMER) < 0) {
        fprintf(stderr, "[錯誤] request line %d 失敗: %s%s\n",
                GPIO_LINE, strerror(errno),
                errno == EBUSY ? "（已被其他 driver 佔用，需改 device tree）" : "");
        gpiod_chip_close(chip);
        return 1;
    }

    printf("待命中：按下 %s line %d 開始燒錄（Ctrl+C 離開）\n",
           GPIO_CHIP, GPIO_LINE);

    while (g_run) {
        struct timespec ts = { 1, 0 };
        int r = gpiod_line_event_wait(line, &ts);

        if (r < 0) {
            if (errno == EINTR) continue;
            perror("event_wait");
            break;
        }
        if (r == 0) continue;

        struct gpiod_line_event ev;
        if (gpiod_line_event_read(line, &ev) < 0) { perror("event_read"); continue; }

        usleep(DEBOUNCE_US);
        if (gpiod_line_get_value(line) != 0) {
            printf("[提示] 彈跳雜訊，略過\n");
            continue;
        }

        printf("\n================ 觸發 ================\n");
        run_i2c_write(fwd, fwdCount);
        printf("======================================\n");

        drain_events(line);
        printf("待命中：等待下一次按鍵\n");
    }

    gpiod_line_release(line);
    gpiod_chip_close(chip);
    printf("結束\n");
    return 0;
}