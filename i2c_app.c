/*
 * gcc -Wall -O2 i2c_app.c -o i2c_app -li2c
 * ./i2c_app
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <i2c/smbus.h>


#define I2C_BUS   7
#define I2C_ADDR  0x20
#define I2C_REG   0x00


static int g_fd = -1;

static int i2c_init(void)
{
    char dev[32];
    snprintf(dev, sizeof(dev), "/dev/i2c-%d", I2C_BUS);

    g_fd = open(dev, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "open %s failed: %s (errno %d)\n",
                dev, strerror(errno), errno);
        return -1;
    }
    if (ioctl(g_fd, I2C_SLAVE, I2C_ADDR) < 0) {
        fprintf(stderr, "set slave 0x%02X failed: %s (errno %d)\n",
                I2C_ADDR, strerror(errno), errno);
        close(g_fd);
        g_fd = -1;
        return -1;
    }
    printf("開啟 %s, addr 0x%02X, reg 0x%02X\n\n", dev, I2C_ADDR, I2C_REG);
    return 0;
}

static void i2c_deinit(void)
{
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
}

static int read_u8(uint8_t reg, uint8_t *out)
{
    __s32 v = i2c_smbus_read_byte_data(g_fd, reg);
    if (v < 0) {
        fprintf(stderr, "read 0x%02X failed: %s (errno %d)\n",
                reg, strerror(errno), errno);
        return -1;
    }
    *out = (uint8_t)v;
    return 0;
}

static int read_u16(uint8_t reg, uint16_t *out)   /* 大端序 */
{
    __s32 v = i2c_smbus_read_word_data(g_fd, reg);
    if (v < 0) {
        fprintf(stderr, "read 0x%02X failed: %s (errno %d)\n",
                reg, strerror(errno), errno);
        return -1;
    }
    *out = (uint16_t)(((v & 0xFF) << 8) | ((v >> 8) & 0xFF));
    return 0;
}

static int read_block(uint8_t reg, uint8_t *buf, uint8_t len)
{
    __s32 n = i2c_smbus_read_i2c_block_data(g_fd, reg, len, buf);
    if (n < 0) {
        fprintf(stderr, "read block 0x%02X failed: %s (errno %d)\n",
                reg, strerror(errno), errno);
        return -1;
    }
    return n;
}

static int write_u8(uint8_t reg, uint8_t val)
{
    if (i2c_smbus_write_byte_data(g_fd, reg, val) < 0) {
        fprintf(stderr, "write 0x%02X = 0x%02X failed: %s (errno %d)\n",
                reg, val, strerror(errno), errno);
        return -1;
    }
    return 0;
}

static int write_u16(uint8_t reg, uint16_t val)   /* 大端序 */
{
    uint16_t sw = (uint16_t)((val << 8) | (val >> 8));
    if (i2c_smbus_write_word_data(g_fd, reg, sw) < 0) {
        fprintf(stderr, "write 0x%02X = 0x%04X failed: %s (errno %d)\n",
                reg, val, strerror(errno), errno);
        return -1;
    }
    return 0;
}

int main(void)
{
    if (i2c_init() < 0) return EXIT_FAILURE;

    uint8_t val;

    // R
    if (read_u8(I2C_REG, &val) == 0)
        printf("read  reg 0x%02X = 0x%02X\n", I2C_REG, val);

    // W
    if (write_u8(I2C_REG, 0x80) == 0)
        printf("write reg 0x%02X = 0x80\n", I2C_REG);
    
    if (read_u8(I2C_REG, &val) == 0)
        printf("read  reg 0x%02X = 0x%02X\n", I2C_REG, val);

    i2c_deinit();
    return EXIT_SUCCESS;
}