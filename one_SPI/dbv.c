/*
<<<<<<< HEAD

=======
>>>>>>> USA
 *    write(0xFE, 0x62)     切到 GOA page
 *    write(0x28, data0)    EM width
 *    write(0x29, data1)    EM width
 *
    gcc -Wall -O2 dbv.c -o dbv \
        -L. -li2c -lft4222 -lftd2xx \
        -lpthread -lrt -ldl -Wl,-rpath,.
 *
 *   sudo ./dbv                 常駐監看旋鈕，變動時套用亮度
 *   sudo ./dbv --once          讀一次旋鈕、套用後離開
<<<<<<< HEAD
 *   sudo ./dbv --set 5         強制套用第 5 段後離開（不看旋鈕）
 *   sudo ./dbv --nits 800      套用最接近 800nits 的那一段後離開
=======
 *   sudo ./dbv --set 128       強制套用 val=128 後離開（不看旋鈕）
>>>>>>> USA
 *   sudo ./dbv --table         印出亮度對照表後離開
 *   sudo ./dbv --list          列出偵測到的 FT4222
 *   sudo ./dbv --panel 0       只控制第 0 片
 *   sudo ./dbv -v              顯示每次讀值（除錯用）
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <i2c/smbus.h>

#include "ftd2xx.h"
#include "libft4222.h"

/* ================================================================== */
/* 旋鈕端設定 (Jetson 內建 I2C)                                        */
/* ================================================================== */
<<<<<<< HEAD
#define KNOB_I2C_BUS      7
=======
#define KNOB_I2C_BUS      1
>>>>>>> USA
#define KNOB_I2C_ADDR     0x20
#define KNOB_REG          0x00
#define KNOB_STEPS        256

/* ================================================================== */
/* 面板端設定 (FT4222)                                                 */
/* ================================================================== */
#define PANEL_ADDR_7BIT   0x40        /* 0x80 >> 1 */
<<<<<<< HEAD
#define PANEL_I2C_KBPS    100
=======
#define PANEL_I2C_KBPS    400
>>>>>>> USA
#define MAX_PANELS        8

#define REG_PAGE          0xFE        /* page 切換暫存器 */
#define PAGE_GOA          0x62        /* EM width 所在的 page */
<<<<<<< HEAD
#define REG_EM_DATA0      0x28        /* 2862h */
#define REG_EM_DATA1      0x29        /* 2962h */

/* ================================================================== */
/* EM width 亮度對照表                                                 */
/*                                                                    */
/* 依「旋鈕段位順序」排列：第 1 列 = 第 1 段，第 12 列 = 第 12 段。      */
/* 目前為第 1 段最暗、第 12 段最亮。                                    */
/* 若實機方向相反，把整張表上下顛倒即可。                               */
/* nits 僅為標籤，供顯示與 --nits 比對用，不參與寫入。                  */
/* ================================================================== */
typedef struct {
    uint8_t  data0;      /* 寫入 2862h */
    uint8_t  data1;      /* 寫入 2962h */
    uint16_t nits;       /* 標稱亮度 */
} EmWideEntry;

/* 第   1 ~ 147 段：data0 = 0xCC，data1 由 0x93 遞減到 0x01
 * 第 148 ~ 156 段：data1 = 0x01，data0 由 0xCD 遞增到 0xD5
 * 第 157 ~ 256 段：飽和於 0xD5 / 0x01
 * 有效階數 = 156
 */
static const EmWideEntry g_emWide[KNOB_STEPS] = {
    /* ================= 區段 A：調 data1 ================= */
    { 0xCC, 0x93 },  /*   1 */
    { 0xCC, 0x92 },  /*   2 */
    { 0xCC, 0x91 },  /*   3 */
    { 0xCC, 0x90 },  /*   4 */
    { 0xCC, 0x8F },  /*   5 */
    { 0xCC, 0x8E },  /*   6 */
    { 0xCC, 0x8D },  /*   7 */
    { 0xCC, 0x8C },  /*   8 */
    { 0xCC, 0x8B },  /*   9 */
    { 0xCC, 0x8A },  /*  10 */
    { 0xCC, 0x89 },  /*  11 */
    { 0xCC, 0x88 },  /*  12 */
    { 0xCC, 0x87 },  /*  13 */
    { 0xCC, 0x86 },  /*  14 */
    { 0xCC, 0x85 },  /*  15 */
    { 0xCC, 0x84 },  /*  16 */
    { 0xCC, 0x83 },  /*  17 */
    { 0xCC, 0x82 },  /*  18 */
    { 0xCC, 0x81 },  /*  19 */
    { 0xCC, 0x80 },  /*  20 */
    { 0xCC, 0x7F },  /*  21 */
    { 0xCC, 0x7E },  /*  22 */
    { 0xCC, 0x7D },  /*  23 */
    { 0xCC, 0x7C },  /*  24 */
    { 0xCC, 0x7B },  /*  25 */
    { 0xCC, 0x7A },  /*  26 */
    { 0xCC, 0x79 },  /*  27 */
    { 0xCC, 0x78 },  /*  28 */
    { 0xCC, 0x77 },  /*  29 */
    { 0xCC, 0x76 },  /*  30 */
    { 0xCC, 0x75 },  /*  31 */
    { 0xCC, 0x74 },  /*  32 */
    { 0xCC, 0x73 },  /*  33 */
    { 0xCC, 0x72 },  /*  34 */
    { 0xCC, 0x71 },  /*  35 */
    { 0xCC, 0x70 },  /*  36 */
    { 0xCC, 0x6F },  /*  37 */
    { 0xCC, 0x6E },  /*  38 */
    { 0xCC, 0x6D },  /*  39 */
    { 0xCC, 0x6C },  /*  40 */
    { 0xCC, 0x6B },  /*  41 */
    { 0xCC, 0x6A },  /*  42 */
    { 0xCC, 0x69 },  /*  43 */
    { 0xCC, 0x68 },  /*  44 */
    { 0xCC, 0x67 },  /*  45 */
    { 0xCC, 0x66 },  /*  46 */
    { 0xCC, 0x65 },  /*  47 */
    { 0xCC, 0x64 },  /*  48 */
    { 0xCC, 0x63 },  /*  49 */
    { 0xCC, 0x62 },  /*  50 */
    { 0xCC, 0x61 },  /*  51 */
    { 0xCC, 0x60 },  /*  52 */
    { 0xCC, 0x5F },  /*  53 */
    { 0xCC, 0x5E },  /*  54 */
    { 0xCC, 0x5D },  /*  55 */
    { 0xCC, 0x5C },  /*  56 */
    { 0xCC, 0x5B },  /*  57 */
    { 0xCC, 0x5A },  /*  58 */
    { 0xCC, 0x59 },  /*  59 */
    { 0xCC, 0x58 },  /*  60 */
    { 0xCC, 0x57 },  /*  61 */
    { 0xCC, 0x56 },  /*  62 */
    { 0xCC, 0x55 },  /*  63 */
    { 0xCC, 0x54 },  /*  64 */
    { 0xCC, 0x53 },  /*  65 */
    { 0xCC, 0x52 },  /*  66 */
    { 0xCC, 0x51 },  /*  67 */
    { 0xCC, 0x50 },  /*  68 */
    { 0xCC, 0x4F },  /*  69 */
    { 0xCC, 0x4E },  /*  70 */
    { 0xCC, 0x4D },  /*  71 */
    { 0xCC, 0x4C },  /*  72 */
    { 0xCC, 0x4B },  /*  73 */
    { 0xCC, 0x4A },  /*  74 */
    { 0xCC, 0x49 },  /*  75 */
    { 0xCC, 0x48 },  /*  76 */
    { 0xCC, 0x47 },  /*  77 */
    { 0xCC, 0x46 },  /*  78 */
    { 0xCC, 0x45 },  /*  79 */
    { 0xCC, 0x44 },  /*  80 */
    { 0xCC, 0x43 },  /*  81 */
    { 0xCC, 0x42 },  /*  82 */
    { 0xCC, 0x41 },  /*  83 */
    { 0xCC, 0x40 },  /*  84 */
    { 0xCC, 0x3F },  /*  85 */
    { 0xCC, 0x3E },  /*  86 */
    { 0xCC, 0x3D },  /*  87 */
    { 0xCC, 0x3C },  /*  88 */
    { 0xCC, 0x3B },  /*  89 */
    { 0xCC, 0x3A },  /*  90 */
    { 0xCC, 0x39 },  /*  91 */
    { 0xCC, 0x38 },  /*  92 */
    { 0xCC, 0x37 },  /*  93 */
    { 0xCC, 0x36 },  /*  94 */
    { 0xCC, 0x35 },  /*  95 */
    { 0xCC, 0x34 },  /*  96 */
    { 0xCC, 0x33 },  /*  97 */
    { 0xCC, 0x32 },  /*  98 */
    { 0xCC, 0x31 },  /*  99 */
    { 0xCC, 0x30 },  /* 100 */
    { 0xCC, 0x2F },  /* 101 */
    { 0xCC, 0x2E },  /* 102 */
    { 0xCC, 0x2D },  /* 103 */
    { 0xCC, 0x2C },  /* 104 */
    { 0xCC, 0x2B },  /* 105 */
    { 0xCC, 0x2A },  /* 106 */
    { 0xCC, 0x29 },  /* 107 */
    { 0xCC, 0x28 },  /* 108 */
    { 0xCC, 0x27 },  /* 109 */
    { 0xCC, 0x26 },  /* 110 */
    { 0xCC, 0x25 },  /* 111 */
    { 0xCC, 0x24 },  /* 112 */
    { 0xCC, 0x23 },  /* 113 */
    { 0xCC, 0x22 },  /* 114 */
    { 0xCC, 0x21 },  /* 115 */
    { 0xCC, 0x20 },  /* 116 */
    { 0xCC, 0x1F },  /* 117 */
    { 0xCC, 0x1E },  /* 118 */
    { 0xCC, 0x1D },  /* 119 */
    { 0xCC, 0x1C },  /* 120 */
    { 0xCC, 0x1B },  /* 121 */
    { 0xCC, 0x1A },  /* 122 */
    { 0xCC, 0x19 },  /* 123 */
    { 0xCC, 0x18 },  /* 124 */
    { 0xCC, 0x17 },  /* 125 */
    { 0xCC, 0x16 },  /* 126 */
    { 0xCC, 0x15 },  /* 127 */
    { 0xCC, 0x14 },  /* 128 */
    { 0xCC, 0x13 },  /* 129 */
    { 0xCC, 0x12 },  /* 130 */
    { 0xCC, 0x11 },  /* 131 */
    { 0xCC, 0x10 },  /* 132 */
    { 0xCC, 0x0F },  /* 133 */
    { 0xCC, 0x0E },  /* 134 */
    { 0xCC, 0x0D },  /* 135 */
    { 0xCC, 0x0C },  /* 136 */
    { 0xCC, 0x0B },  /* 137 */
    { 0xCC, 0x0A },  /* 138 */
    { 0xCC, 0x09 },  /* 139 */
    { 0xCC, 0x08 },  /* 140 */
    { 0xCC, 0x07 },  /* 141 */
    { 0xCC, 0x06 },  /* 142 */
    { 0xCC, 0x05 },  /* 143 */
    { 0xCC, 0x04 },  /* 144 */
    { 0xCC, 0x03 },  /* 145 */
    { 0xCC, 0x02 },  /* 146 */
    { 0xCC, 0x01 },  /* 147 */

    /* ================= 區段 B：調 data0 ================= */
    { 0xCD, 0x01 },  /* 148 */
    { 0xCE, 0x01 },  /* 149 */
    { 0xCF, 0x01 },  /* 150 */
    { 0xD0, 0x01 },  /* 151 */
    { 0xD1, 0x01 },  /* 152 */
    { 0xD2, 0x01 },  /* 153 */
    { 0xD3, 0x01 },  /* 154 */
    { 0xD4, 0x01 },  /* 155 */
    { 0xD5, 0x01 },  /* 156 */

    /* ================= 區段 C：飽和於第 156 段 ================= */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 157 ~ 160 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 161 ~ 164 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 165 ~ 168 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 169 ~ 172 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 173 ~ 176 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 177 ~ 180 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 181 ~ 184 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 185 ~ 188 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 189 ~ 192 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 193 ~ 196 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 197 ~ 200 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 201 ~ 204 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 205 ~ 208 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 209 ~ 212 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 213 ~ 216 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 217 ~ 220 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 221 ~ 224 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 225 ~ 228 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 229 ~ 232 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 233 ~ 236 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 237 ~ 240 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 241 ~ 244 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 245 ~ 248 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 249 ~ 252 */
    { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 }, { 0xD5, 0x01 },  /* 253 ~ 256 */
};
=======
#define REG_PWCK5EM_DATA0 0x4E
#define REG_PWCK5EM_DATA1 0x4F
#define REG_EM_DATA0      0x28        /* 2862h */
#define REG_EM_DATA1      0x29        /* 2962h */

/* ==================================================================
 * EM width 亮度對照表（開機時由 BuildEmWideTable() 產生）
 *
 *   val   0 ~ 206 : data0 固定 0xD6，data1 由 0x04 遞增到 0xD2
 *   val 207 ~ 255 : data1 固定 0xD2，data0 由 0xD6 遞減到 0xA7
 *
 *   區段 A 共 207 階，對應 data1 的 207 個值 (0x04~0xD2)，1:1 不需內插。
 *   區段 B 共 49 階，但 data0 只有 48 個間隔 (0xD6~0xA7)，
 *   故用四捨五入內插，會有一組相鄰值重複，屬正常。
 *
 *   若實機轉向相反（轉到底反而變暗），在 BuildEmWideTable() 內
 *   把索引改成 KNOB_STEPS-1-v 即可整張反轉。
 * ================================================================== */
#define SEG_A_END         206
#define A_DATA0           0xD6
#define A_DATA1_MIN       0x04
#define A_DATA1_MAX       0xD2

#define SEG_B_START       207
#define B_DATA1           0xD2
#define B_DATA0_MAX       0xD6
#define B_DATA0_MIN       0xA6

typedef struct {
    uint8_t  data0;      /* 寫入 2862h */
    uint8_t  data1;      /* 寫入 2962h */
} EmWideEntry;

static EmWideEntry g_emWide[KNOB_STEPS];   /* 非 const，開機時產生 */

static void BuildEmWideTable(void)
{
    const int bSpan = (KNOB_STEPS - 1) - SEG_B_START;   /* 48 */
    const int bDrop = B_DATA0_MAX - B_DATA0_MIN;        /* 47 */
    int v;

    /* ---- 區段 A：data0 固定，調 data1 ---- */
    for (v = 0; v <= SEG_A_END; v++) {
        g_emWide[v].data0 = A_DATA0;
        g_emWide[v].data1 = (uint8_t)(A_DATA1_MIN + v);
    }

    /* ---- 區段 B：data1 固定，調 data0 ---- */
    for (v = SEG_B_START; v < KNOB_STEPS; v++) {
        int k = v - SEG_B_START;

        g_emWide[v].data0 = (uint8_t)(B_DATA0_MAX - k*2);
        g_emWide[v].data1 = B_DATA1;
    }
}
>>>>>>> USA

/* ================================================================== */
/* 輪詢與防彈跳                                                        */
/* ================================================================== */
<<<<<<< HEAD
#define POLL_US           1       /* 取樣週期 30ms */
#define STABLE_COUNT      1           /* 連續幾次相同才視為有效 */
#define WRITE_RETRY       3           /* 單筆寫入重試次數 */
#define REOPEN_FAILS      5           /* 連續失敗幾次就重新列舉 USB */
#define CMD_GAP_US        1000        /* 同一組指令之間的間隔 */
=======
#define POLL_US           60000           /* 取樣週期 */
#define STABLE_COUNT      2          /* 連續幾次相同才視為有效 */
#define WRITE_RETRY       3           /* 單筆寫入重試次數 */
#define REOPEN_FAILS      5           /* 連續失敗幾次就重新列舉 USB */
#define CMD_GAP_US        200        /* 同一組指令之間的間隔 */
>>>>>>> USA

#define ENUM_SETTLE_MS    3000
#define ENUM_STEP_MS      200

/* ================================================================== */
/* 全域狀態                                                            */
/* ================================================================== */
typedef struct {
    DWORD     locBase;        /* locId & 0xFFFFFFF0 */
    DWORD     locA;           /* I2C interface */
    bool      hasA;
    bool      selected;
    char      name[32];
    FT_HANDLE h;              /* 常駐 handle，NULL = 未開啟 */
    int       failCount;      /* 連續寫入失敗次數 */
} Panel;

static Panel g_panel[MAX_PANELS];
static int   g_panelCount = 0;

static int   g_knobFd = -1;
static volatile sig_atomic_t g_run = 1;

static bool  g_verbose = false;
static int   g_pollUs  = POLL_US;

static void on_signal(int sig) { (void)sig; g_run = 0; }

/* ================================================================== */
/* 旋鈕：Jetson I2C                                                    */
/* ================================================================== */
static int KnobInit(void)
{
    char dev[32];
    unsigned long funcs;

    snprintf(dev, sizeof(dev), "/dev/i2c-%d", KNOB_I2C_BUS);

    g_knobFd = open(dev, O_RDWR);
    if (g_knobFd < 0) {
        fprintf(stderr, "[錯誤] 開啟 %s 失敗: %s (%d)\n",
                dev, strerror(errno), errno);
        return -1;
    }

    if (ioctl(g_knobFd, I2C_FUNCS, &funcs) < 0 ||
        !(funcs & I2C_FUNC_SMBUS_READ_BYTE_DATA)) {
        fprintf(stderr, "[錯誤] %s 不支援 SMBus read byte data\n", dev);
        goto err;
    }

    if (ioctl(g_knobFd, I2C_SLAVE, KNOB_I2C_ADDR) < 0) {
        fprintf(stderr, "[錯誤] 設定 slave 0x%02X 失敗: %s (%d)%s\n",
                KNOB_I2C_ADDR, strerror(errno), errno,
                errno == EBUSY ? " — 位址已被 kernel driver 佔用" : "");
        goto err;
    }

    printf("[旋鈕] %s addr=0x%02X reg=0x%02X 就緒\n",
           dev, KNOB_I2C_ADDR, KNOB_REG);
    return 0;

err:
    close(g_knobFd);
    g_knobFd = -1;
    return -1;
}

static void KnobDeinit(void)
{
    if (g_knobFd >= 0) {
        close(g_knobFd);
        g_knobFd = -1;
    }
}

/*
<<<<<<< HEAD
 * 讀取旋鈕段位。
 * 回傳 0 ~ 11 = 有效段位
 *      -1     = 讀取失敗或值超出範圍（轉動中的暫態，靜默處理）
=======
 * 讀取旋鈕數值。
 * 回傳 0 ~ 255 = 有效值
 *      -1      = 讀取失敗（轉動中的暫態，靜默處理）
>>>>>>> USA
 */
static int KnobRead(void)
{
    __s32 v = i2c_smbus_read_byte_data(g_knobFd, KNOB_REG);

    if (v < 0) {
        if (g_verbose)
            fprintf(stderr, "[旋鈕] 讀取失敗: %s (%d)\n", strerror(-v), -v);
        return -1;
    }

    if (v >= KNOB_STEPS) {
        if (g_verbose)
            fprintf(stderr, "[旋鈕] 暫態值 0x%02X（超出 0~%d）\n",
                    (unsigned)v, KNOB_STEPS - 1);
        return -1;
    }

    return (int)v;
}

/* ================================================================== */
/* FT4222 列舉                                                         */
/* ================================================================== */
static int FindOrAddChip(DWORD base)
{
    int i;
    for (i = 0; i < g_panelCount; i++)
        if (g_panel[i].locBase == base)
            return i;

    if (g_panelCount >= MAX_PANELS)
        return -1;

    memset(&g_panel[g_panelCount], 0, sizeof(Panel));
    g_panel[g_panelCount].locBase = base;
    return g_panelCount++;
}

static int EnumerateChips(void)
{
    DWORD n = 0, i;
    FT_STATUS st;
    int a, b;

    /* 保留先前的 selected 設定 */
    bool  keepSel[MAX_PANELS];
    DWORD keepBase[MAX_PANELS];
    int   keepCount = g_panelCount;

    for (a = 0; a < g_panelCount; a++) {
        keepSel[a]  = g_panel[a].selected;
        keepBase[a] = g_panel[a].locBase;
    }

    g_panelCount = 0;

    st = FT_CreateDeviceInfoList(&n);
    if (st != FT_OK) {
        fprintf(stderr, "[錯誤] FT_CreateDeviceInfoList 失敗 (status=%d)\n",
                (int)st);
        return -1;
    }
    if (n == 0)
        return 0;

    for (i = 0; i < n; i++) {
        DWORD flags = 0, type = 0, id = 0, locId = 0;
        char  serial[16] = {0};
        char  desc[64]   = {0};
        FT_HANDLE tmp = NULL;
        DWORD base;
        int   idx;

        if (FT_GetDeviceInfoDetail(i, &flags, &type, &id, &locId,
                                   serial, desc, &tmp) != FT_OK)
            continue;

        if (strstr(desc, "FT4222") == NULL)
            continue;

        base = locId & 0xFFFFFFF0u;
        idx  = FindOrAddChip(base);
        if (idx < 0)
            continue;

        /* 只需要 A interface（I2C），B 是 GPIO，本程式不做 reset */
        if (strstr(desc, "FT4222 A") != NULL || (locId & 0xFu) == 1) {
            g_panel[idx].locA = locId;
            g_panel[idx].hasA = true;
        }
    }

    /* 依 locBase 排序，確保 PANEL 編號穩定 */
    for (a = 1; a < g_panelCount; a++) {
        Panel t = g_panel[a];
        for (b = a - 1; b >= 0 && g_panel[b].locBase > t.locBase; b--)
            g_panel[b + 1] = g_panel[b];
        g_panel[b + 1] = t;
    }

    /* 命名 + 還原 selected */
    for (a = 0; a < g_panelCount; a++) {
        snprintf(g_panel[a].name, sizeof(g_panel[a].name), "PANEL%d", a);
        g_panel[a].h         = NULL;
        g_panel[a].failCount = 0;
        g_panel[a].selected  = (keepCount == 0);

        for (b = 0; b < keepCount; b++)
            if (keepBase[b] == g_panel[a].locBase)
                g_panel[a].selected = keepSel[b];
    }

    return g_panelCount;
}

static bool AllChipsReady(void)
{
    int i;
    if (g_panelCount == 0)
        return false;
    for (i = 0; i < g_panelCount; i++)
        if (!g_panel[i].hasA)
            return false;
    return true;
}

static int EnumerateChipsStable(void)
{
    int  waited = 0, n = 0;
    bool warned = false;

    for (;;) {
        n = EnumerateChips();

        if (n > 0 && AllChipsReady()) {
            if (waited > 0)
                printf("[提示] 等待 %d ms 後 USB 列舉完成 (%d 顆)\n", waited, n);
            return n;
        }

        if (waited >= ENUM_SETTLE_MS)
            break;

        if (!warned) {
            printf("[提示] USB 列舉尚未完成，等待中...\n");
            warned = true;
        }

        usleep(ENUM_STEP_MS * 1000);
        waited += ENUM_STEP_MS;
    }

    if (n <= 0)
        fprintf(stderr, "[錯誤] 等待 %d ms 後仍找不到 FT4222"
                        "（請確認 USB 連接並以 sudo 執行）\n", ENUM_SETTLE_MS);
    else
        fprintf(stderr, "[警告] 等待 %d ms 後仍有晶片 A interface 缺失\n",
                ENUM_SETTLE_MS);
    return n;
}

static void ListPanels(void)
{
    int i;
    printf("\n=== FT4222 / Panel 對照 ===\n");
    if (g_panelCount == 0) {
        printf("  (未偵測到任何 FT4222)\n\n");
        return;
    }
    for (i = 0; i < g_panelCount; i++)
        printf("  [%d] %-8s base=0x%08X  A=0x%08X  %s  %s\n",
               i, g_panel[i].name,
               (unsigned)g_panel[i].locBase, (unsigned)g_panel[i].locA,
               g_panel[i].hasA ? "OK      " : "缺 A介面",
               g_panel[i].selected ? "[選取]" : "");
    printf("\n");
}

/* ================================================================== */
/* 面板 handle 開關                                                    */
/* ================================================================== */
static int PanelOpen(Panel *p)
{
    FT_STATUS     ftStatus;
    FT4222_STATUS ft4222Status;

    if (p->h != NULL)
        return 0;
    if (!p->hasA)
        return -1;

    ftStatus = FT_OpenEx((PVOID)(uintptr_t)p->locA,
                         FT_OPEN_BY_LOCATION, &p->h);
    if (ftStatus != FT_OK) {
        fprintf(stderr, "[%s][錯誤] 開啟 I2C 裝置失敗 loc=0x%08X (code=%d)\n",
                p->name, (unsigned)p->locA, (int)ftStatus);
        p->h = NULL;
        return -1;
    }

    ft4222Status = FT4222_I2CMaster_Init(p->h, PANEL_I2C_KBPS);
    if (ft4222Status != FT4222_OK) {
        fprintf(stderr, "[%s][錯誤] I2C Master 初始化失敗 (%d)\n",
                p->name, ft4222Status);
        FT_Close(p->h);
        p->h = NULL;
        return -1;
    }

    FT4222_I2CMaster_Reset(p->h);
    usleep(10000);

    p->failCount = 0;
    printf("[%s] I2C Master 就緒 (loc=0x%08X, %d kbps, slave=0x%02X)\n",
           p->name, (unsigned)p->locA, PANEL_I2C_KBPS, PANEL_ADDR_7BIT);
    return 0;
}

static void PanelClose(Panel *p)
{
    if (p->h != NULL) {
        FT4222_UnInitialize(p->h);
        FT_Close(p->h);
        p->h = NULL;
    }
}

static void CloseAllPanels(void)
{
    int i;
    for (i = 0; i < g_panelCount; i++)
        PanelClose(&g_panel[i]);
}

static int OpenSelectedPanels(void)
{
    int i, ok = 0;
    for (i = 0; i < g_panelCount; i++) {
        if (!g_panel[i].selected)
            continue;
        if (PanelOpen(&g_panel[i]) == 0)
            ok++;
    }
    return ok;
}

/* USB 拔插後重新建立連線 */
static int ReopenAll(void)
{
    printf("[提示] 重新列舉 FT4222...\n");
    CloseAllPanels();
    if (EnumerateChipsStable() <= 0)
        return -1;
    return (OpenSelectedPanels() > 0) ? 0 : -1;
}

/* ================================================================== */
/* 面板 I2C 寫入                                                       */
/* ================================================================== */
static int PanelWriteRaw(Panel *p, uint8 reg, uint8 val)
{
    uint8         buf[2] = { reg, val };
    uint16        xfer   = 0;
    FT4222_STATUS st;

    st = FT4222_I2CMaster_Write(p->h, PANEL_ADDR_7BIT,
                                buf, sizeof(buf), &xfer);
    if (st != FT4222_OK || xfer != sizeof(buf))
        return -1;
    return 0;
}

static int PanelWriteReg(Panel *p, uint8 reg, uint8 val)
{
    int r;

    if (PanelWriteRaw(p, reg, val) == 0)
        return 0;

    for (r = 0; r < WRITE_RETRY; r++) {
        FT4222_I2CMaster_Reset(p->h);
        usleep(1000);
        if (PanelWriteRaw(p, reg, val) == 0) {
            if (g_verbose)
                printf("[%s] reg 0x%02X 重試 %d 次後成功\n",
                       p->name, reg, r + 1);
            return 0;
        }
    }

    fprintf(stderr, "[%s][錯誤] 寫入 reg 0x%02X = 0x%02X 失敗\n",
            p->name, reg, val);
    return -1;
}

/*
 * 套用 EM width 亮度。
 * 每次都完整送出 page 切換 + 兩筆資料，不依賴前一次的 page 狀態。
 *   write(0xFE, 0x62)
 *   write(0x28, data0)
 *   write(0x29, data1)
 */
static int PanelSetEmWide(Panel *p, const EmWideEntry *e)
{
    if (p->h == NULL)
        return -1;

    if (PanelWriteReg(p, REG_PAGE, PAGE_GOA) != 0) {
        fprintf(stderr, "[%s][錯誤] 切換 page 0x%02X 失敗\n",
                p->name, PAGE_GOA);
        return -1;
    }
    usleep(CMD_GAP_US);

<<<<<<< HEAD
=======
    if (PanelWriteReg(p, REG_PWCK5EM_DATA0, e->data0) != 0)
    return -1;
    usleep(CMD_GAP_US);

    if (PanelWriteReg(p, REG_PWCK5EM_DATA1, e->data1) != 0)
        return -1;
    usleep(CMD_GAP_US);

>>>>>>> USA
    if (PanelWriteReg(p, REG_EM_DATA0, e->data0) != 0)
        return -1;
    usleep(CMD_GAP_US);

    if (PanelWriteReg(p, REG_EM_DATA1, e->data1) != 0)
        return -1;
    usleep(CMD_GAP_US);

    return 0;
}

/*
<<<<<<< HEAD
 * 對所有選取的面板套用某一段位的亮度。
=======
 * 對所有選取的面板套用某個旋鈕值的亮度。
 * val 0~255 直接對應 g_emWide[] 索引，不再做縮放。
>>>>>>> USA
 * 回傳成功的面板數量。
 */
static int ApplyStep(int step)
{
    const EmWideEntry *e;
    int i, ok = 0, needReopen = 0;
<<<<<<< HEAD
    step = (step * 155) / 255;

    if (step <= 0 )
    {
        step=0;
    }
    else if (step >= 156)
    {
        step=156;
    }

   // if (step < 0 || step >= KNOB_STEPS)
      //  return 0;
=======

    if (step < 0)
        step = 0;
    else if (step >= KNOB_STEPS)
        step = KNOB_STEPS - 1;
>>>>>>> USA

    e = &g_emWide[step];

    for (i = 0; i < g_panelCount; i++) {
        Panel *p = &g_panel[i];

        if (!p->selected)
            continue;

        if (p->h == NULL) {
            needReopen = 1;
            continue;
        }

        if (PanelSetEmWide(p, e) == 0) {
            p->failCount = 0;
            ok++;
        } else {
            p->failCount++;
            if (p->failCount >= REOPEN_FAILS) {
                fprintf(stderr, "[%s][錯誤] 連續 %d 次失敗，標記重新連線\n",
                        p->name, p->failCount);
                PanelClose(p);
                needReopen = 1;
            }
        }
    }

    if (ok > 0)
<<<<<<< HEAD
        printf("第 %2d 段  →  2862h=0x%02X  2962h=0x%02X  (%u nits)  [%d 片]\n",
               step + 1, e->data0, e->data1, e->nits, ok);
=======
        printf("val=%3d  →  2862h=0x%02X  2962h=0x%02X  [%d 片]\n",
               step, e->data0, e->data1, ok);
>>>>>>> USA

    if (needReopen)
        ReopenAll();

    return ok;
}

/* ================================================================== */
/* 對照表輸出                                                          */
/* ================================================================== */
static void DumpTable(void)
{
    int i;

    printf("\n=== EM width 亮度對照表 ===\n");
<<<<<<< HEAD
    printf("寫入方式: 0xFE=0x62 → 0x28=data0 → 0x29=data1\n\n");
    printf("旋鈕段位   2862h   2962h    nits\n");
    printf("--------   -----   -----   -----\n");

    for (i = 0; i < KNOB_STEPS; i++)
        printf("   %2d       0x%02X    0x%02X   %5u\n",
               i + 1, g_emWide[i].data0, g_emWide[i].data1, g_emWide[i].nits);
    printf("\n");
}

/* 找出最接近指定 nits 的段位 */
static int FindStepByNits(int nits)
{
    int i, best = 0, bestDiff = -1;

    for (i = 0; i < KNOB_STEPS; i++) {
        int diff = (int)g_emWide[i].nits - nits;
        if (diff < 0) diff = -diff;

        if (bestDiff < 0 || diff < bestDiff) {
            best     = i;
            bestDiff = diff;
        }
    }
    return best;
}

=======
    printf("寫入方式: 0xFE=0x62 → 0x28=data0 → 0x29=data1\n");
    printf("val   0~%d : data0=0x%02X, data1 0x%02X→0x%02X\n",
           SEG_A_END, A_DATA0, A_DATA1_MIN, A_DATA1_MAX);
    printf("val %d~%d : data1=0x%02X, data0 0x%02X→0x%02X\n\n",
           SEG_B_START, KNOB_STEPS - 1, B_DATA1, B_DATA0_MAX, B_DATA0_MIN);

    printf("旋鈕 val   2862h   2962h\n");
    printf("--------   -----   -----\n");

    for (i = 0; i < KNOB_STEPS; i++)
        printf("  %3d       0x%02X    0x%02X\n",
               i, g_emWide[i].data0, g_emWide[i].data1);
    printf("\n");
}

>>>>>>> USA
/* ================================================================== */
/* 用法                                                                */
/* ================================================================== */
static void Usage(const char *prog)
{
    printf(
        "用法: sudo %s [選項]\n"
        "\n"
<<<<<<< HEAD
        "  (無參數)          常駐監看旋鈕，段位變動時套用亮度\n"
        "  --once            讀一次旋鈕、套用亮度後離開\n"
        "  --set <1-%d>      強制套用指定段位後離開（不讀旋鈕）\n"
        "  --nits <N>        套用最接近 N nits 的那一段後離開\n"
        "  --table           印出亮度對照表後離開\n"
        "  --list            列出偵測到的 FT4222 後離開\n"
        "  --panel <N>       只控制第 N 片（可重複指定，預設全部）\n"
        "  --interval <ms>   旋鈕取樣週期，預設 %d ms\n"
=======
        "  (無參數)          常駐監看旋鈕，數值變動時套用亮度\n"
        "  --once            讀一次旋鈕、套用亮度後離開\n"
        "  --set <0-%d>     強制套用指定旋鈕值後離開（不讀旋鈕）\n"
        "  --table           印出亮度對照表後離開\n"
        "  --list            列出偵測到的 FT4222 後離開\n"
        "  --panel <N>       只控制第 N 片（可重複指定，預設全部）\n"
        "  --interval <ms>   旋鈕取樣週期\n"
>>>>>>> USA
        "  -v, --verbose     顯示旋鈕讀值與重試訊息\n"
        "  -h, --help        顯示本說明\n"
        "\n"
        "注意：本程式僅控制亮度，不做 reset、不送初始化表。\n"
        "      請先以 I2C_Write 完成面板初始化。\n",
<<<<<<< HEAD
        prog, KNOB_STEPS, POLL_US / 1000);
=======
        prog, KNOB_STEPS - 1);
>>>>>>> USA
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */
int main(int argc, char *argv[])
{
    bool doList  = false;
    bool doTable = false;
    bool doOnce  = false;
    int  setStep = -1;
<<<<<<< HEAD
    int  setNits = -1;
=======
>>>>>>> USA
    bool selAll  = true;
    bool wantPanel[MAX_PANELS];
    int  i;
    int  ret = EXIT_SUCCESS;

<<<<<<< HEAD
=======
    BuildEmWideTable();

>>>>>>> USA
    memset(wantPanel, 0, sizeof(wantPanel));

    /* ---------- 解析參數 ---------- */
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            Usage(argv[0]);
            return 0;
        } else if (!strcmp(a, "--list")) {
            doList = true;
        } else if (!strcmp(a, "--table")) {
            doTable = true;
        } else if (!strcmp(a, "--once")) {
            doOnce = true;
        } else if (!strcmp(a, "--set") && i + 1 < argc) {
<<<<<<< HEAD
            setStep = atoi(argv[++i]) - 1;
            if (setStep < 0 || setStep >= KNOB_STEPS) {
                fprintf(stderr, "[錯誤] --set 需為 1 ~ %d\n", KNOB_STEPS);
                return EXIT_FAILURE;
            }
        } else if (!strcmp(a, "--nits") && i + 1 < argc) {
            setNits = atoi(argv[++i]);
            if (setNits < 0) {
                fprintf(stderr, "[錯誤] --nits 需為正整數\n");
=======
            setStep = atoi(argv[++i]);
            if (setStep < 0 || setStep >= KNOB_STEPS) {
                fprintf(stderr, "[錯誤] --set 需為 0 ~ %d\n", KNOB_STEPS - 1);
>>>>>>> USA
                return EXIT_FAILURE;
            }
        } else if (!strcmp(a, "--panel") && i + 1 < argc) {
            int idx = atoi(argv[++i]);
            if (idx < 0 || idx >= MAX_PANELS) {
                fprintf(stderr, "[錯誤] --panel %d 超出範圍\n", idx);
                return EXIT_FAILURE;
            }
            wantPanel[idx] = true;
            selAll = false;
        } else if (!strcmp(a, "--interval") && i + 1 < argc) {
            int ms = atoi(argv[++i]);
            if (ms < 5) ms = 5;
            g_pollUs = ms * 1000;
        } else if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) {
            g_verbose = true;
        } else {
            fprintf(stderr, "[錯誤] 未知參數: %s\n\n", a);
            Usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

<<<<<<< HEAD
    /* --nits 換算成段位 */
    if (setNits >= 0) {
        setStep = FindStepByNits(setNits);
        printf("[提示] %d nits → 第 %d 段 (%u nits)\n",
               setNits, setStep + 1, g_emWide[setStep].nits);
    }

=======
>>>>>>> USA
    if (doTable) {
        DumpTable();
        return 0;
    }

    /* ---------- 列舉 FT4222 ---------- */
    if (EnumerateChipsStable() <= 0)
        return EXIT_FAILURE;

    for (i = 0; i < g_panelCount; i++)
        g_panel[i].selected = selAll ? true : wantPanel[i];

    if (doList) {
        ListPanels();
        return 0;
    }

    ListPanels();

    /* ---------- 開啟面板 I2C ---------- */
    if (OpenSelectedPanels() <= 0) {
        fprintf(stderr, "[錯誤] 沒有任何面板成功開啟\n");
        return EXIT_FAILURE;
    }

<<<<<<< HEAD
    /* ---------- --set / --nits：不讀旋鈕，直接套用 ---------- */
=======
    /* ---------- --set：不讀旋鈕，直接套用 ---------- */
>>>>>>> USA
    if (setStep >= 0) {
        ret = (ApplyStep(setStep) > 0) ? EXIT_SUCCESS : EXIT_FAILURE;
        CloseAllPanels();
        return ret;
    }

    /* ---------- 開啟旋鈕 ---------- */
    if (KnobInit() < 0) {
        CloseAllPanels();
        return EXIT_FAILURE;
    }

    /* ---------- --once：讀一次就走 ---------- */
    if (doOnce) {
        int pos = -1, tries;

        for (tries = 0; tries < 10 && pos < 0; tries++) {
            pos = KnobRead();
            if (pos < 0)
                usleep(20000);
        }

        if (pos < 0) {
<<<<<<< HEAD
            fprintf(stderr, "[錯誤] 無法讀到有效旋鈕段位\n");
=======
            fprintf(stderr, "[錯誤] 無法讀到有效旋鈕值\n");
>>>>>>> USA
            ret = EXIT_FAILURE;
        } else {
            ret = (ApplyStep(pos) > 0) ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        KnobDeinit();
        CloseAllPanels();
        return ret;
    }

    /* ---------- 常駐監看 ---------- */
    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);

<<<<<<< HEAD
    printf("\n監看中（取樣 %d ms，連續 %d 次相同才套用），Ctrl-C 離開\n\n",
           g_pollUs / 1000, STABLE_COUNT);

    {
        int  applied = -1;   /* 已成功套用的段位 */
        int  candid  = -1;   /* 候選段位 */
=======
    printf("\n監看中（取樣 %d us，連續 %d 次相同才套用），Ctrl-C 離開\n\n",
           g_pollUs, STABLE_COUNT);

    {
        int  applied = -1;   /* 已成功套用的值 */
        int  candid  = -1;   /* 候選值 */
>>>>>>> USA
        int  candCnt = 0;    /* 候選連續次數 */
        bool firstOk = false;

        while (g_run) {
            int pos = KnobRead();

            if (pos < 0) {
                /* 轉動中的暫態，重置候選計數，不當錯誤 */
                candid  = -1;
                candCnt = 0;
                usleep(g_pollUs);
                continue;
            }

            if (pos == candid) {
                if (candCnt < STABLE_COUNT)
                    candCnt++;
            } else {
                candid  = pos;
                candCnt = 1;
            }

            if (g_verbose)
                printf("[旋鈕] raw=0x%02X  候選=%d  次數=%d  已套用=%d\n",
                       pos, candid, candCnt, applied);

            /* 穩定且與目前狀態不同 → 套用；開機第一次一律套用 */
            if (candCnt >= STABLE_COUNT && (!firstOk || candid != applied)) {
                if (ApplyStep(candid) > 0) {
                    applied = candid;
                    firstOk = true;
                }
                /* 失敗就不更新 applied，下個迴圈會自動重試 */
            }

            usleep(g_pollUs);
        }
    }

    printf("\n收到結束訊號，關閉中...\n");
    KnobDeinit();
    CloseAllPanels();
    printf("已關閉。\n");

    return ret;
<<<<<<< HEAD
}
=======
}
>>>>>>> USA
