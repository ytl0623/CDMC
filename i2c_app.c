/*
 * gcc -Wall -O2 i2c_app.c -o i2c_app -li2c
 * ./i2c_app        讀取一次目前段位
 * ./i2c_app -w     持續監看，位置改變時才輸出
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <i2c/smbus.h>

#define I2C_BUS      7
#define I2C_ADDR     0x20
#define KNOB_REG     0x00
#define KNOB_STEPS   12          /* 有效值 0 ~ 11 */
#define POLL_US      100000      /* 監看模式取樣週期 100ms */

static int g_fd = -1;
static volatile sig_atomic_t g_run = 1;

static void on_sigint(int sig) { (void)sig; g_run = 0; }

static int i2c_init(void)
{
    char dev[32];
    unsigned long funcs;

    snprintf(dev, sizeof(dev), "/dev/i2c-%d", I2C_BUS);

    g_fd = open(dev, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "open %s failed: %s (%d)\n", dev, strerror(errno), errno);
        return -1;
    }
    if (ioctl(g_fd, I2C_FUNCS, &funcs) < 0 ||
        !(funcs & I2C_FUNC_SMBUS_READ_BYTE_DATA)) {
        fprintf(stderr, "adapter 不支援 SMBus read byte data\n");
        goto err;
    }
    if (ioctl(g_fd, I2C_SLAVE, I2C_ADDR) < 0) {
        fprintf(stderr, "set slave 0x%02X failed: %s (%d)%s\n",
                I2C_ADDR, strerror(errno), errno,
                errno == EBUSY ? " — 位址已被 kernel driver 佔用" : "");
        goto err;
    }
    return 0;

err:
    close(g_fd);
    g_fd = -1;
    return -1;
}

static void i2c_deinit(void)
{
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
}

/* 讀取旋鈕段位，成功回傳 0 ~ 11，失敗回傳 -1 */
static int knob_read(void)
{
    __s32 v = i2c_smbus_read_byte_data(g_fd, KNOB_REG);

    if (v < 0) {
        fprintf(stderr, "read reg 0x%02X failed: %s (%d)\n",
                KNOB_REG, strerror(-v), -v);
        return -1;
    }
    if (v >= KNOB_STEPS) {
        fprintf(stderr, "unexpected value 0x%02X (超出 0~%d)\n",
                (unsigned)v, KNOB_STEPS - 1);
        return -1;
    }
    return (int)v;
}

int main(int argc, char *argv[])
{
    int watch = (argc > 1 && strcmp(argv[1], "-w") == 0);
    int pos, prev = -1;
    int ret = EXIT_SUCCESS;

    if (i2c_init() < 0)
        return EXIT_FAILURE;

    if (!watch) {
        pos = knob_read();
        if (pos < 0)
            ret = EXIT_FAILURE;
        else
            printf("旋鈕位置: 第 %d 段 (raw 0x%02X)\n", pos + 1, pos);
    } else {
        signal(SIGINT, on_sigint);

        while (g_run) {
            pos = knob_read();
            if (pos >= 0 && pos != prev) {
                printf("raw 0x%02X\n", pos);
                fflush(stdout);
                prev = pos;
            }
            usleep(POLL_US);
        }
    }

    i2c_deinit();
    return ret;
}