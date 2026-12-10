/*
 *
 gcc -O2 -Wall -o DG_Write DG_Write.c \
    -L. \
    -lft4222 -lftd2xx \
    -lpthread -lrt -ldl \
    -Wl,-rpath,.

 *   sudo ./DG_Write --list
 *   sudo ./DG_Write
 *   sudo ./DG_Write DG.bin
 *   sudo ./DG_Write --all DG.bin
 *   sudo ./DG_Write --panel 0 DG.bin
 *   sudo ./DG_Write --panel 1 DG.bin
 *   sudo ./DG_Write --usb 1-2.1 DG.bin
 *   sudo ./DG_Write --file0 a.bin --file1 b.bin
 *
 * Flow: Sector Erase of the write range (DG + checksum page; out-of-range data in
 *       the same sector is backed up and restored)
 *       -> Program DG.bin + checksum page -> Verify
 *
 * Options:
 *   --no-verify       Skip read-back verify (default: read back via Single SPI and compare checksum)
 *
 * Exit code: bitmask. bit0 = panel 0 failed, bit1 = panel 1 failed ... 0 = all passed.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <time.h>
#include <stdarg.h>

#include "ftd2xx.h"
#include "libft4222.h"
#include "ft4222_lock.h"

/* ======================================================================
   High-resolution timing helpers (CLOCK_MONOTONIC)
====================================================================== */
static inline struct timespec TimeNow(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts;
}

static inline double TimeDiffSec(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) +
           (double)(end.tv_nsec - start.tv_nsec) * 1e-9;
}

static inline double TimeDiffMs(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) * 1000.0 +
           (double)(end.tv_nsec - start.tv_nsec) * 1e-6;
}

/* ======================================================================
   Thread-safe logging helper
====================================================================== */
static pthread_mutex_t g_logMutex = PTHREAD_MUTEX_INITIALIZER;

static void LogMsg(const char *name, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&g_logMutex);
    if (name && name[0])
        printf("[%s] ", name);
    vprintf(fmt, ap);
    fflush(stdout);
    pthread_mutex_unlock(&g_logMutex);
    va_end(ap);
}

/* ======================================================================
   Panel map
   usb  : physical USB port path as shown by dmesg -w / lsusb -t, e.g. 1-2.1
   name : display name
   Table order is the panel index: row 0 = --panel 0 (LEFT), row 1 = --panel 1 (RIGHT)
====================================================================== */
typedef struct {
    const char *usb;
    const char *name;
} PanelMap;

static const PanelMap g_panelMap[] = {
    { "1-2.1", "LEFT"  },   /* J6 upper USB */
    { "1-2.3", "RIGHT" },   /* J7 upper USB */
};
#define PANEL_COUNT ((int)(sizeof(g_panelMap) / sizeof(g_panelMap[0])))

/* ---------------- Flash and SPI parameters ---------------- */
#define CMD_READ_ID        0x9F  // JEDEC ID
#define CMD_WREN           0x06
#define CMD_READ_STATUS    0x05
#define CMD_PAGE_PROG      0x02
#define CMD_CHIP_ERASE     0xC7  // [60] or [C7]
#define CMD_READ_DATA      0x03

#define PAGE_SIZE          256
#define FLASH_TOTAL_BYTES  (8 * 1024 * 1024)  // Flash capacity (8MB)
#define DG_START_PAGE      18055              // DG.bin start page (18055 * 256 = 4622080)
#define ERASED_BYTE        0x00               // Padding value
#define CMD_SECTOR_ERASE   0x20               // 4KB Sector Erase
#define SECTOR_SIZE        4096
#define READ_CHUNK         32768              // Bytes per continuous read (FT4222 SingleRead max 65535)
#define EXPECT_JEDEC_0     0x1C               // EN25QX64A JEDEC ID: 1C 71 17
#define EXPECT_JEDEC_1     0x71
#define EXPECT_JEDEC_2     0x17

#define MAX_CHIPS          8
#define ENUM_SETTLE_MS     1000
#define ENUM_STEP_MS       100

/* ======================================================================
   sysfs: find the physical USB port path of each FT4222
====================================================================== */
#define SYSFS_USB_DIR   "/sys/bus/usb/devices"
#define MAX_USB_NODES   64

typedef struct {
    char port[32];      /* 1-2.1 */
    int  busnum;
    int  devnum;
    char serial[32];
} UsbNode;

static UsbNode g_usb[MAX_USB_NODES];
static int     g_usbCount = 0;

static int SysReadStr(const char *dir, const char *attr, char *out, size_t n)
{
    char   path[512];
    FILE  *f;
    size_t len;

    snprintf(path, sizeof(path), "%s/%s/%s", SYSFS_USB_DIR, dir, attr);
    f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)n, f)) { fclose(f); return -1; }
    fclose(f);

    len = strlen(out);
    while (len && (out[len-1] == '\n' || out[len-1] == '\r' || out[len-1] == ' '))
        out[--len] = '\0';
    return 0;
}

static int SysReadInt(const char *dir, const char *attr)
{
    char buf[32];
    if (SysReadStr(dir, attr, buf, sizeof(buf)) != 0) return -1;
    return (int)strtol(buf, NULL, 10);
}

static void ScanUsbNodes(void)
{
    DIR           *d;
    struct dirent *e;

    g_usbCount = 0;
    d = opendir(SYSFS_USB_DIR);
    if (!d)
    {
        LogMsg(NULL, "[WARN] Cannot open %s, USB port mapping disabled\n", SYSFS_USB_DIR);
        return;
    }

    while ((e = readdir(d)) != NULL)
    {
        char     vid[16], pid[16], prod[64];
        UsbNode *u;

        if (e->d_name[0] == '.')                continue;
        if (strchr(e->d_name, ':'))             continue;   /* interface node */
        if (strncmp(e->d_name, "usb", 3) == 0)  continue;   /* root hub */

        if (SysReadStr(e->d_name, "idVendor",  vid, sizeof(vid)) != 0) continue;
        if (SysReadStr(e->d_name, "idProduct", pid, sizeof(pid)) != 0) continue;
        if (strcasecmp(vid, "0403") != 0) continue;

        prod[0] = '\0';
        SysReadStr(e->d_name, "product", prod, sizeof(prod));
        if (strcasecmp(pid, "601c") != 0 && strstr(prod, "FT4222") == NULL)
            continue;

        if (g_usbCount >= MAX_USB_NODES) break;
        u = &g_usb[g_usbCount++];
        memset(u, 0, sizeof(*u));
        snprintf(u->port, sizeof(u->port), "%s", e->d_name);
        u->busnum = SysReadInt(e->d_name, "busnum");
        u->devnum = SysReadInt(e->d_name, "devnum");
        SysReadStr(e->d_name, "serial", u->serial, sizeof(u->serial));
    }
    closedir(d);
}

/* locId -> physical port path: 3-stage match: serial -> bus/dev -> locId nibble topology */
static const char *ResolveUsbPath(DWORD locId, const char *serial)
{
    int i;

    if (serial && serial[0])
    {
        size_t l = strlen(serial);
        for (i = 0; i < g_usbCount; i++)
        {
            if (g_usb[i].serial[0] == '\0') continue;
            if (strcmp(g_usb[i].serial, serial) == 0)
                return g_usb[i].port;
            /* D2XX appends interface letter A/B to the chip serial */
            if (l > 1 && strlen(g_usb[i].serial) == l - 1
                && strncmp(g_usb[i].serial, serial, l - 1) == 0)
                return g_usb[i].port;
        }
    }

    {   /* locId = (bus<<12) | (devnum<<4) | interface */
        int bus = (int)((locId >> 12) & 0xF);
        int dev = (int)((locId >> 4)  & 0xFF);
        for (i = 0; i < g_usbCount; i++)
            if (g_usb[i].busnum == bus && g_usb[i].devnum == dev)
                return g_usb[i].port;
    }

    {   /* nibble topology: 0x1211 -> "1-2.1" */
        char  path[32];
        int   tmp[16], n = 0, k, len;
        DWORD v = locId >> 4;

        while (v && n < 16) { tmp[n++] = (int)(v & 0xF); v >>= 4; }
        if (n >= 2)
        {
            len = snprintf(path, sizeof(path), "%d-%d", tmp[n-1], tmp[n-2]);
            for (k = n - 3; k >= 0 && len < (int)sizeof(path) - 4; k--)
                len += snprintf(path + len, sizeof(path) - len, ".%d", tmp[k]);
            for (i = 0; i < g_usbCount; i++)
                if (strcmp(g_usb[i].port, path) == 0)
                    return g_usb[i].port;
        }
    }
    return NULL;
}

/* ======================================================================
   FT4222 chip enumeration
====================================================================== */
typedef struct {
    DWORD locBase;
    DWORD locA, locB;
    bool  hasA, hasB;
    char  usbPath[32];
} Chip;

static Chip g_chip[MAX_CHIPS];
static int  g_chipCount = 0;

static int FindOrAddChip(DWORD base)
{
    int i;
    for (i = 0; i < g_chipCount; i++)
        if (g_chip[i].locBase == base)
            return i;

    if (g_chipCount >= MAX_CHIPS)
        return -1;

    memset(&g_chip[g_chipCount], 0, sizeof(Chip));
    g_chip[g_chipCount].locBase = base;
    return g_chipCount++;
}

static int EnumerateChips(void)
{
    DWORD     n = 0, i;
    FT_STATUS st;

    g_chipCount = 0;
    ScanUsbNodes();

    st = FT_CreateDeviceInfoList(&n);
    if (st != FT_OK)
    {
        LogMsg(NULL, "[ERROR] FT_CreateDeviceInfoList failed, status=%d\n", (int)st);
        return -1;
    }
    if (n == 0)
    {
        LogMsg(NULL, "[ERROR] No FTDI device found (check USB connection and run with sudo)\n");
        return -1;
    }

    for (i = 0; i < n; i++)
    {
        DWORD     flags = 0, type = 0, id = 0, locId = 0;
        char      serial[16] = {0};
        char      desc[64]   = {0};
        FT_HANDLE h = NULL;
        DWORD     base;
        int       idx;

        if (FT_GetDeviceInfoDetail(i, &flags, &type, &id, &locId,
                                   serial, desc, &h) != FT_OK)
            continue;

        if (strstr(desc, "FT4222") == NULL)
            continue;

        base = locId & 0xFFFFFFF0u;
        idx  = FindOrAddChip(base);
        if (idx < 0)
            continue;

        if (g_chip[idx].usbPath[0] == '\0')
        {
            const char *up = ResolveUsbPath(locId, serial);
            if (up)
                snprintf(g_chip[idx].usbPath,
                         sizeof(g_chip[idx].usbPath), "%s", up);
        }

        if (strstr(desc, "FT4222 A") != NULL || (locId & 0xF) == 1)
        {
            g_chip[idx].locA = locId;
            g_chip[idx].hasA = true;
        }
        else if (strstr(desc, "FT4222 B") != NULL || (locId & 0xF) == 2)
        {
            g_chip[idx].locB = locId;
            g_chip[idx].hasB = true;
        }
    }

    return g_chipCount;
}

static int FindChipByUsb(const char *usb)
{
    int i;
    for (i = 0; i < g_chipCount; i++)
        if (g_chip[i].usbPath[0] && strcmp(g_chip[i].usbPath, usb) == 0)
            return i;
    return -1;
}

static bool AllMappedReady(const bool *selected)
{
    int i;
    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (selected && !selected[i])
            continue;
        int c = FindChipByUsb(g_panelMap[i].usb);
        if (c < 0 || !g_chip[c].hasA)
            return false;
    }
    return true;
}

static int EnumerateChipsStable(const bool *selected)
{
    int  waited = 0, n;
    bool warned = false;

    for (;;)
    {
        n = EnumerateChips();

        if (n > 0 && AllMappedReady(selected))
        {
            if (waited > 0)
                LogMsg(NULL, "[INFO] USB enumeration completed after %d ms (%d chips)\n", waited, n);
            return n;
        }

        if (waited >= ENUM_SETTLE_MS)
            break;

        if (!warned)
        {
            LogMsg(NULL, "[INFO] USB enumeration not complete, waiting...\n");
            warned = true;
        }

        usleep(ENUM_STEP_MS * 1000);
        waited += ENUM_STEP_MS;
    }

    if (n <= 0)
        LogMsg(NULL, "[ERROR] No FT4222 found after waiting %d ms\n", ENUM_SETTLE_MS);
    else
        LogMsg(NULL, "[WARN] Some mapped ports still incomplete after %d ms, continuing\n",
               ENUM_SETTLE_MS);
    return n;
}

static void ListPanels(void)
{
    int i;

    LogMsg(NULL, "\n=== Panel Map (built-in port table) ===\n");
    for (i = 0; i < PANEL_COUNT; i++)
    {
        int c = FindChipByUsb(g_panelMap[i].usb);
        printf("  [%d] %-6s usb=%-9s ", i, g_panelMap[i].name, g_panelMap[i].usb);
        if (c < 0)
            printf("not connected\n");
        else
            printf("base=0x%08X A=0x%08X B=0x%08X %s\n",
                   (unsigned)g_chip[c].locBase,
                   (unsigned)g_chip[c].locA, (unsigned)g_chip[c].locB,
                   (g_chip[c].hasA) ? "OK" : "interface A missing");
    }

    LogMsg(NULL, "\n--- Detected FT4222 ---\n");
    if (g_chipCount == 0)
        LogMsg(NULL, "  (none)\n");
    for (i = 0; i < g_chipCount; i++)
    {
        int j, mapped = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (g_chip[i].usbPath[0]
                && strcmp(g_chip[i].usbPath, g_panelMap[j].usb) == 0)
            { mapped = 1; break; }

        printf("  usb=%-9s base=0x%08X A=%c B=%c %s\n",
               g_chip[i].usbPath[0] ? g_chip[i].usbPath : "?",
               (unsigned)g_chip[i].locBase,
               g_chip[i].hasA ? 'Y' : '-',
               g_chip[i].hasB ? 'Y' : '-',
               mapped ? "" : "<- not in panel map");
    }
    printf("\n");
}

/* ======================================================================
   SPI Flash operation helpers
===================================================================== */
static bool wait_flash_ready(FT_HANDLE ftHandle, int timeout_ms)
{
    uint8_t cmd = CMD_READ_STATUS;
    uint8_t status = 0;
    uint16_t sz;
    int elapsed = 0;

    do {
        FT4222_SPIMaster_SingleWrite(ftHandle, &cmd, 1, &sz, FALSE);
        FT4222_SPIMaster_SingleRead(ftHandle, &status, 1, &sz, TRUE);
        if (!(status & 0x01)) return true;
        usleep(500);
        elapsed++;
        if (timeout_ms > 0 && elapsed > timeout_ms * 2) {
            return false;
        }
    } while (status & 0x01);

    return true;
}

/* Continuous Flash read: read len bytes from addr into buf (in READ_CHUNK pieces) */
static bool flash_read(FT_HANDLE ftHandle, uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint16 sz = 0;

    while (len > 0)
    {
        uint32_t n = (len > READ_CHUNK) ? READ_CHUNK : len;
        uint8_t  read_cmd[4] = {
            CMD_READ_DATA,
            (uint8_t)((addr >> 16) & 0xFF),
            (uint8_t)((addr >> 8) & 0xFF),
            (uint8_t)(addr & 0xFF)
        };

        if (FT4222_SPIMaster_SingleWrite(ftHandle, read_cmd, 4, &sz, FALSE) != FT4222_OK)
            return false;
        if (FT4222_SPIMaster_SingleRead(ftHandle, buf, (uint16)n, &sz, TRUE) != FT4222_OK
            || sz != n)
            return false;

        addr += n;
        buf  += n;
        len  -= n;
    }
    return true;
}

/* Program one page (WREN + PP + wait for WIP) */
static bool flash_page_prog(FT_HANDLE ftHandle, uint32_t addr, const uint8_t *data)
{
    uint8_t  tx_buf[4 + PAGE_SIZE];
    uint8_t  wren = CMD_WREN;
    uint16   sz = 0;

    tx_buf[0] = CMD_PAGE_PROG;
    tx_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
    tx_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
    tx_buf[3] = (uint8_t)(addr & 0xFF);
    memcpy(&tx_buf[4], data, PAGE_SIZE);

    FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
    if (FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + PAGE_SIZE, &sz, TRUE) != FT4222_OK)
        return false;
    return wait_flash_ready(ftHandle, 1000);
}

static bool page_is_blank(const uint8_t *data)
{
    for (int i = 0; i < PAGE_SIZE; i++)
        if (data[i] != 0xFF) return false;
    return true;
}

/* Erase all sectors covered by [start, end);
   partially covered sectors are backed up first, then out-of-range pages are
   restored after erase and verified by read-back */
static bool EraseRangePreserve(FT_HANDLE ftHandle, const char *name,
                               uint32_t start, uint32_t end,
                               uint32_t *preserved_pages)
{
    uint8_t  backup_data[SECTOR_SIZE];
    uint8_t  verify_buf[SECTOR_SIZE];
    uint8_t  wren = CMD_WREN;
    uint16   sz = 0;
    uint32_t sec;

    *preserved_pages = 0;

    for (sec = start & ~(uint32_t)(SECTOR_SIZE - 1); sec < end; sec += SECTOR_SIZE)
    {
        bool partial = (sec < start) || (sec + SECTOR_SIZE > end);

        /* 1. Back up partially covered sector */
        if (partial && !flash_read(ftHandle, sec, backup_data, SECTOR_SIZE))
        {
            LogMsg(name, "[ERROR] Sector 0x%06X backup read failed (Flash unchanged)\n", sec);
            return false;
        }

        /* 2. Sector Erase */
        uint8_t se_cmd[4] = {
            CMD_SECTOR_ERASE,
            (uint8_t)((sec >> 16) & 0xFF),
            (uint8_t)((sec >> 8) & 0xFF),
            (uint8_t)(sec & 0xFF)
        };
        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
        if (FT4222_SPIMaster_SingleWrite(ftHandle, se_cmd, 4, &sz, TRUE) != FT4222_OK
            || !wait_flash_ready(ftHandle, 1000))        /* tSE max 0.3s */
        {
            LogMsg(name, "[ERROR] Sector 0x%06X erase failed or timed out\n", sec);
            return false;
        }

        if (!partial)
            continue;

        /* 3. Restore out-of-range pages (skip all-0xFF pages) */
        for (uint32_t off = 0; off < SECTOR_SIZE; off += PAGE_SIZE)
        {
            uint32_t addr = sec + off;
            if (addr >= start && addr < end)
                continue;
            if (page_is_blank(&backup_data[off]))
                continue;
            if (!flash_page_prog(ftHandle, addr, &backup_data[off]))
            {
                LogMsg(name, "[ERROR] Restore Page %u (0x%06X) failed\n", addr / PAGE_SIZE, addr);
                return false;
            }
            (*preserved_pages)++;
        }

        /* 4. Read back and compare out-of-range pages */
        if (!flash_read(ftHandle, sec, verify_buf, SECTOR_SIZE))
        {
            LogMsg(name, "[ERROR] Sector 0x%06X read-back after restore failed\n", sec);
            return false;
        }
        for (uint32_t off = 0; off < SECTOR_SIZE; off++)
        {
            uint32_t addr = sec + off;
            if (addr >= start && addr < end)
                continue;
            if (verify_buf[off] != backup_data[off])
            {
                LogMsg(name, "[ERROR] Preserved data mismatch @0x%06X (wrote %02X, read %02X)\n",
                       addr, backup_data[off], verify_buf[off]);
                return false;
            }
        }
        LogMsg(name, "Sector 0x%06X: out-of-range data preserved\n", sec);
    }
    return true;
}

/* ======================================================================
   Single-panel DG.bin program and verify flow
   Returns 0 = success, 1 = failure
====================================================================== */
static int ProcessWriteDGPanel(int panelIdx, const char *binFilename, bool doVerify)
{
    struct timespec tPanelStart = TimeNow();
    const PanelMap *m = &g_panelMap[panelIdx];
    FT_HANDLE       ftHandle = NULL;
    FT_STATUS       ftStatus;
    FT4222_STATUS   ft4222Status;
    const Chip     *c;
    int             chipIdx;
    uint16          sz = 0;
    uint8_t         wren = CMD_WREN;
    uint32_t        write_checksum = 0;
    uint32_t        read_checksum = 0;

    LogMsg(m->name, "Start writing DG data: usb=%s (file: %s)\n", m->usb, binFilename);

    /* Check the corresponding FT4222 chip */
    chipIdx = FindChipByUsb(m->usb);
    if (chipIdx < 0)
    {
        LogMsg(m->name, "[ERROR] No FT4222 found on usb=%s\n", m->usb);
        return 1;
    }

    c = &g_chip[chipIdx];
    if (!c->hasA)
    {
        LogMsg(m->name, "[ERROR] FT4222 Interface A (SPI Master) missing\n");
        return 1;
    }

    /* Read BIN file */
    FILE *fp = fopen(binFilename, "rb");
    if (!fp)
    {
        LogMsg(m->name, "[ERROR] Cannot open file: %s\n", binFilename);
        return 1;
    }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (file_size <= 0)
    {
        LogMsg(m->name, "[ERROR] File is empty or size read failed!\n");
        fclose(fp);
        return 1;
    }
    /* Reserve one page for checksum so the address cannot exceed 8MB and roll over to 0x000000 */
    if (file_size > (long)(FLASH_TOTAL_BYTES - (DG_START_PAGE * PAGE_SIZE) - PAGE_SIZE))
    {
        LogMsg(m->name, "[ERROR] File size (%ld bytes) exceeds remaining Flash capacity!\n", file_size);
        fclose(fp);
        return 1;
    }

    /* Compute page count (pad the last partial page) */
    uint32_t total_pages = (uint32_t)((file_size + PAGE_SIZE - 1) / PAGE_SIZE);
    uint32_t total_bytes = total_pages * (uint32_t)PAGE_SIZE;

    uint8_t *file_data = (uint8_t *)calloc(total_bytes, 1);
    if (!file_data)
    {
        LogMsg(m->name, "[ERROR] Memory allocation failed!\n");
        fclose(fp);
        return 1;
    }

    if (fread(file_data, 1, (size_t)file_size, fp) != (size_t)file_size)
    {
        LogMsg(m->name, "[ERROR] Failed to read file content!\n");
        free(file_data);
        fclose(fp);
        return 1;
    }
    fclose(fp);

    LogMsg(m->name, "DG file size: %ld bytes (%.2f KB), pages: %u (padded: %u bytes), start page: %u (Addr: 0x%06X)\n",
           file_size, file_size / 1024.0, total_pages, total_bytes, DG_START_PAGE, DG_START_PAGE * PAGE_SIZE);

    /* Open FT4222 device */
    ftStatus = FT_OpenEx((PVOID)(uintptr_t)c->locA, FT_OPEN_BY_LOCATION, &ftHandle);
    if (ftStatus != FT_OK)
    {
        LogMsg(m->name, "[ERROR] Cannot open SPI device loc=0x%08X (code=%d)\n",
               (unsigned)c->locA, (int)ftStatus);
        free(file_data);
        return 1;
    }

    FT_SetLatencyTimer(ftHandle, 2);
    FT_SetUSBParameters(ftHandle, 4096, 4096);

    /* Initialize SPI Master (Single SPI, CLK_DIV_8) */
    ft4222Status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_8,
                                         CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (ft4222Status != FT4222_OK)
    {
        LogMsg(m->name, "[ERROR] SPI Master init failed (code=%d)\n", ft4222Status);
        free(file_data);
        FT_Close(ftHandle);
        return 1;
    }

    /* Read Flash JEDEC ID */
    uint8_t id_cmd = CMD_READ_ID;
    uint8_t id_buf[3] = {0};
    for (int ii = 0; ii < 3; ii++) {
        FT4222_SPIMaster_SingleWrite(ftHandle, &id_cmd, 1, &sz, FALSE);
        FT4222_SPIMaster_SingleRead(ftHandle, id_buf, 3, &sz, TRUE);
    }
    LogMsg(m->name, "Flash JEDEC ID: %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);

    /* Must confirm the correct Flash before erasing, otherwise abort */
    if (id_buf[0] != EXPECT_JEDEC_0 || id_buf[1] != EXPECT_JEDEC_1 || id_buf[2] != EXPECT_JEDEC_2)
    {
        LogMsg(m->name, "[ERROR] JEDEC ID mismatch (expected %02X %02X %02X), abort\n",
               EXPECT_JEDEC_0, EXPECT_JEDEC_1, EXPECT_JEDEC_2);
        free(file_data);
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }

    /* Write Status Register 2 (0x31 0x02) */
    FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
    uint8_t cmd_wrsr2[2] = {0x31, (uint8_t)(0x02)};
    FT4222_SPIMaster_SingleWrite(ftHandle, cmd_wrsr2, 2, &sz, TRUE);
    wait_flash_ready(ftHandle, 100);    /* tW max 50ms; other commands are ignored during this time */

    /* STEP 0: Erase only the write range (DG data + checksum page), preserving out-of-range data in the same sectors */
    uint32_t erase_start = DG_START_PAGE * PAGE_SIZE;
    uint32_t erase_end   = (total_pages + DG_START_PAGE + 1) * PAGE_SIZE;   /* +1 = checksum page */
    uint32_t preserved_pages = 0;

    LogMsg(m->name, "Erasing write range 0x%06X ~ 0x%06X (Sector 0x%06X ~ 0x%06X)...\n",
           erase_start, erase_end - 1,
           erase_start & ~(uint32_t)(SECTOR_SIZE - 1),
           ((erase_end - 1) & ~(uint32_t)(SECTOR_SIZE - 1)) + SECTOR_SIZE - 1);
    struct timespec tEraseStart = TimeNow();

    if (!EraseRangePreserve(ftHandle, m->name, erase_start, erase_end, &preserved_pages))
    {
        free(file_data);
        FT4222_UnInitialize(ftHandle);
        FT_Close(ftHandle);
        return 1;
    }

    double erase_time = TimeDiffSec(tEraseStart, TimeNow());
    LogMsg(m->name, "Erase done (%u preserved pages restored), time: %.2f s\n", preserved_pages, erase_time);

    /* STEP 1: Program DG data */
    LogMsg(m->name, "Programming DG data (%u pages)...\n", total_pages);
    struct timespec tProgStart = TimeNow();
    int write_ok = 1;

    for (uint32_t p = DG_START_PAGE; p < (total_pages + DG_START_PAGE); p++)
    {
        uint8_t tx_buf[4 + PAGE_SIZE];
        uint32_t addr = p * PAGE_SIZE;

        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);

        tx_buf[0] = CMD_PAGE_PROG;
        tx_buf[1] = (uint8_t)((addr >> 16) & 0xFF);
        tx_buf[2] = (uint8_t)((addr >> 8) & 0xFF);
        tx_buf[3] = (uint8_t)(addr & 0xFF);

        for (int i = 0; i < PAGE_SIZE; i++)
        {
            uint8_t data = file_data[addr + i - (DG_START_PAGE * PAGE_SIZE)];
            tx_buf[4 + i] = data;
            write_checksum += data;
        }

        ft4222Status = FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf, 4 + PAGE_SIZE, &sz, TRUE);
        if (ft4222Status != FT4222_OK)
        {
            LogMsg(m->name, "[ERROR] Write failed, Page %u (code=%d)\n", p, ft4222Status);
            write_ok = 0;
            break;
        }

        if (!wait_flash_ready(ftHandle, 1000))
        {
            LogMsg(m->name, "[ERROR] Page %u program wait timed out\n", p);
            write_ok = 0;
            break;
        }
    }

    /* STEP 2: Program checksum page (immediately after data area) */
    if (write_ok)
    {
        uint8_t tx_buf2[4 + PAGE_SIZE];
        memset(tx_buf2, 0, sizeof(tx_buf2));
        uint32_t addr2 = (total_pages + DG_START_PAGE) * PAGE_SIZE;

        tx_buf2[0] = CMD_PAGE_PROG;
        tx_buf2[1] = (uint8_t)((addr2 >> 16) & 0xFF);
        tx_buf2[2] = (uint8_t)((addr2 >> 8) & 0xFF);
        tx_buf2[3] = (uint8_t)(addr2 & 0xFF);

        tx_buf2[4] = (uint8_t)((write_checksum >> 24) & 0xFF);
        tx_buf2[5] = (uint8_t)((write_checksum >> 16) & 0xFF);
        tx_buf2[6] = (uint8_t)((write_checksum >> 8) & 0xFF);
        tx_buf2[7] = (uint8_t)(write_checksum & 0xFF);

        FT4222_SPIMaster_SingleWrite(ftHandle, &wren, 1, &sz, TRUE);
        ft4222Status = FT4222_SPIMaster_SingleWrite(ftHandle, tx_buf2, 4 + PAGE_SIZE, &sz, TRUE);
        if (ft4222Status != FT4222_OK || !wait_flash_ready(ftHandle, 1000))
        {
            LogMsg(m->name, "[ERROR] Checksum page write failed or timed out\n");
            write_ok = 0;
        }
    }

    struct timespec tProgEnd = TimeNow();
    double write_time = TimeDiffSec(tProgStart, tProgEnd);
    LogMsg(m->name, "Programming done, time: %.2f s (avg %.2f KB/s)\n",
           write_time, (total_bytes / 1024.0) / (write_time > 0 ? write_time : 1));

    /* STEP 3: Read back and verify */
    int total_match = 1;
    uint32_t first_mismatch = 0xFFFFFFFF;
    uint32_t tail_checksum_RD = 0;
    double read_time = 0.0;
    if (write_ok && doVerify)
    {
        LogMsg(m->name, "Reading back and verifying DG data via Single SPI (%u pages)...\n", total_pages);
        struct timespec tVerifyStart = TimeNow();

        for (uint32_t p = DG_START_PAGE; p < (total_pages + DG_START_PAGE); p++)
        {
            uint32_t addr = p * PAGE_SIZE;
            uint8_t read_cmd[4] = {
                CMD_READ_DATA,
                (uint8_t)((addr >> 16) & 0xFF),
                (uint8_t)((addr >> 8) & 0xFF),
                (uint8_t)(addr & 0xFF)
            };
            uint8_t rx_buf[PAGE_SIZE];
            memset(rx_buf, 0, sizeof(rx_buf));

            FT4222_SPIMaster_SingleWrite(ftHandle, read_cmd, 4, &sz, FALSE);
            FT4222_SPIMaster_SingleRead(ftHandle, rx_buf, PAGE_SIZE, &sz, TRUE);

            for (int i = 0; i < PAGE_SIZE; i++)
            {
                read_checksum += rx_buf[i];
                uint8_t expected = file_data[addr + i - (DG_START_PAGE * PAGE_SIZE)];
                if (rx_buf[i] != expected)
                {
                    total_match = 0;
                    if (first_mismatch == 0xFFFFFFFF)
                        first_mismatch = addr + i;
                }
            }
        }

        /* Read checksum page */
        uint32_t addr2 = (total_pages + DG_START_PAGE) * PAGE_SIZE;
        uint8_t read_chk_cmd[4] = {
            CMD_READ_DATA,
            (uint8_t)((addr2 >> 16) & 0xFF),
            (uint8_t)((addr2 >> 8) & 0xFF),
            (uint8_t)(addr2 & 0xFF)
        };
        uint8_t chk_rx[4] = {0};
        FT4222_SPIMaster_SingleWrite(ftHandle, read_chk_cmd, 4, &sz, FALSE);
        FT4222_SPIMaster_SingleRead(ftHandle, chk_rx, 4, &sz, TRUE);
        tail_checksum_RD = ((uint32_t)chk_rx[0] << 24) |
                           ((uint32_t)chk_rx[1] << 16) |
                           ((uint32_t)chk_rx[2] << 8)  |
                           ((uint32_t)chk_rx[3]);

        struct timespec tVerifyEnd = TimeNow();
        read_time = TimeDiffSec(tVerifyStart, tVerifyEnd);
        LogMsg(m->name, "Single SPI verify read done, time: %.2f s\n", read_time);
    }

    /* Release resources */
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_HIGH);
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    free(file_data);

    struct timespec tPanelEnd = TimeNow();
    double totalSec = TimeDiffSec(tPanelStart, tPanelEnd);

    bool pass = write_ok && (!doVerify || (total_match && (write_checksum == read_checksum) && (tail_checksum_RD == write_checksum)));

    LogMsg(m->name, "--------------- Summary ---------------\n");
    LogMsg(m->name, "Flash ID      : %02X %02X %02X\n", id_buf[0], id_buf[1], id_buf[2]);
    LogMsg(m->name, "Write Checksum: 0x%08X\n", write_checksum);
    if (doVerify)
        LogMsg(m->name, "Read Checksum : 0x%08X (stored in Flash: 0x%08X %s)\n",
               read_checksum, tail_checksum_RD,
               (tail_checksum_RD == write_checksum ? "OK" : "MISMATCH"));
    LogMsg(m->name, "Program time  : %.2f s (%.2f KB/s)\n",
           write_time, (total_bytes / 1024.0) / (write_time > 0 ? write_time : 1));
    if (doVerify)
        LogMsg(m->name, "Verify time   : %.2f s\n", read_time);
    LogMsg(m->name, "Total time    : %.2f s\n", totalSec);

    if (pass)
    {
        LogMsg(m->name, "Result        : [ PASS ]\n");
        LogMsg(m->name, "--------------------------------------\n");
        return 0;
    }
    else
    {
        LogMsg(m->name, "Result        : [ FAIL ]");
        if (first_mismatch != 0xFFFFFFFF)
            printf(" (first mismatch at: 0x%06X)", first_mismatch);
        printf("\n");
        LogMsg(m->name, "--------------------------------------\n");
        return 1;
    }
}

/* ======================================================================
   pthread parallel processing (two threads)
====================================================================== */
typedef struct {
    int         panelIdx;
    char        binFilename[512];
    bool        doVerify;
    int         result;
} WriteDGThreadArg;

static void *DGWritePanelThread(void *arg)
{
    WriteDGThreadArg *p = (WriteDGThreadArg *)arg;
    p->result = ProcessWriteDGPanel(p->panelIdx, p->binFilename, p->doVerify);
    return NULL;
}

/* ====================================================================== */
static void Usage(const char *prog)
{
    int i;

    printf(
        "Usage: sudo %s [options] [file.bin]\n"
        "\n"
        "  --list            Show panel map and detected devices, then exit\n"
        "  --all             Program all panels (default)\n"
        "  --panel <N>       Program panel N only (0~%d, repeatable)\n"
        "  --usb <X-Y.Z>     Select by physical USB port path (repeatable)\n"
        "  --no-verify       Skip read-back verify (verify enabled by default)\n"
        "  --file0 <file>    Bin file for panel0 (LEFT)\n"
        "  --file1 <file>    Bin file for panel1 (RIGHT)\n"
        "  [file.bin]        Input file (default: DG.bin)\n"
        "\n"
        "Built-in panel map:\n",
        prog, PANEL_COUNT - 1);

    for (i = 0; i < PANEL_COUNT; i++)
        printf("  panel%d  usb=%-9s name=%s\n",
               i, g_panelMap[i].usb, g_panelMap[i].name);

    printf("\nExit code is a bitmask: bit0 = panel 0 failed, bit1 = panel 1 failed ... 0 = all passed\n");
}

int main(int argc, char *argv[])
{
    struct timespec tStartMain = TimeNow();
    bool        doList        = false;
    bool        selectAll     = true;
    bool        doVerify      = true;
    bool        selected[PANEL_COUNT];
    const char *wantUsb[PANEL_COUNT];
    int         wantUsbCount = 0;
    char        panelFile[PANEL_COUNT][512];
    const char *defaultFile = NULL;
    int         result = 0;
    int         i;

    memset(selected, 0, sizeof(selected));
    for (i = 0; i < PANEL_COUNT; i++)
        panelFile[i][0] = '\0';

    /* ---------- Parse arguments ---------- */
    for (i = 1; i < argc; i++)
    {
        const char *a = argv[i];

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)
        {
            Usage(argv[0]);
            return 0;
        }
        else if (strcmp(a, "--list") == 0)      doList = true;
        else if (strcmp(a, "--all") == 0)       selectAll = true;
        else if (strcmp(a, "--no-verify") == 0) doVerify = false;
        else if (strcmp(a, "--panel") == 0 && i + 1 < argc)
        {
            int idx = atoi(argv[++i]);
            if (idx < 0 || idx >= PANEL_COUNT)
            {
                LogMsg(NULL, "[ERROR] --panel %d out of range (0~%d)\n",
                       idx, PANEL_COUNT - 1);
                return 0xFF;
            }
            selected[idx] = true;
            selectAll = false;
        }
        else if (strcmp(a, "--usb") == 0 && i + 1 < argc)
        {
            if (wantUsbCount < PANEL_COUNT)
                wantUsb[wantUsbCount++] = argv[++i];
            else
                i++;
            selectAll = false;
        }
        else if (strcmp(a, "--file0") == 0 && i + 1 < argc)
        {
            snprintf(panelFile[0], sizeof(panelFile[0]), "%s", argv[++i]);
        }
        else if (strcmp(a, "--file1") == 0 && i + 1 < argc)
        {
            snprintf(panelFile[1], sizeof(panelFile[1]), "%s", argv[++i]);
        }
        else if (a[0] != '-')
        {
            defaultFile = a;
        }
        else
        {
            LogMsg(NULL, "[ERROR] Unknown argument: %s\n\n", a);
            Usage(argv[0]);
            return 0xFF;
        }
    }

    /* If no per-panel file is given, use the positional argument or default DG.bin */
    if (!defaultFile)
        defaultFile = "DG.bin";

    for (i = 0; i < PANEL_COUNT; i++)
    {
        if (panelFile[i][0] == '\0')
            snprintf(panelFile[i], sizeof(panelFile[i]), "%s", defaultFile);
    }

    /* ---------- Convert --usb and --all to indices ---------- */
    for (i = 0; i < wantUsbCount; i++)
    {
        int j, hit = 0;
        for (j = 0; j < PANEL_COUNT; j++)
            if (strcmp(g_panelMap[j].usb, wantUsb[i]) == 0)
            { selected[j] = true; hit = 1; break; }
        if (!hit)
            LogMsg(NULL, "[WARN] usb=%s is not in the built-in panel map\n", wantUsb[i]);
    }

    if (selectAll)
        for (i = 0; i < PANEL_COUNT; i++)
            selected[i] = true;

    /* ---------- Enumerate devices ---------- */
    int ft_lock_fd = ft4222_lock_acquire("DG_Write");
    if (EnumerateChipsStable(selectAll ? NULL : selected) <= 0)
    {
        ft4222_lock_release(ft_lock_fd);
        return 0xFF;
    }

    if (doList)
    {
        ListPanels();
        ft4222_lock_release(ft_lock_fd);
        return 0;
    }

    ListPanels();

    /* ---------- Parallel execution with pthreads ---------- */
    {
        int chosen = 0;
        pthread_t threads[PANEL_COUNT];
        WriteDGThreadArg threadArgs[PANEL_COUNT];
        bool threadStarted[PANEL_COUNT];
        memset(threadStarted, 0, sizeof(threadStarted));

        for (i = 0; i < PANEL_COUNT; i++)
            if (selected[i]) chosen++;

        if (chosen == 0)
        {
            LogMsg(NULL, "[ERROR] No panel selected\n");
            ft4222_lock_release(ft_lock_fd);
            return 0xFF;
        }

        struct timespec tBurnStart = TimeNow();
        LogMsg(NULL, "\n=== Start parallel DG programming (%d Flash in parallel) ===\n", chosen);

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (!selected[i])
                continue;

            threadArgs[i].panelIdx = i;
            snprintf(threadArgs[i].binFilename, sizeof(threadArgs[i].binFilename),
                     "%s", panelFile[i]);
            threadArgs[i].doVerify = doVerify;
            threadArgs[i].result   = 0;

            if (pthread_create(&threads[i], NULL, DGWritePanelThread, &threadArgs[i]) != 0)
            {
                LogMsg(g_panelMap[i].name, "[WARN] Failed to create pthread, running directly\n");
                threadArgs[i].result = ProcessWriteDGPanel(i, threadArgs[i].binFilename, doVerify);
            }
            else
            {
                threadStarted[i] = true;
            }
        }

        for (i = 0; i < PANEL_COUNT; i++)
        {
            if (threadStarted[i])
            {
                pthread_join(threads[i], NULL);
            }
            if (selected[i] && threadArgs[i].result != 0)
            {
                result |= (1 << i);
            }
        }

        struct timespec tBurnEnd = TimeNow();
        LogMsg(NULL, "\n=== Parallel DG programming done, total time: %.6f s (%.3f ms) ===\n",
               TimeDiffSec(tBurnStart, tBurnEnd), TimeDiffMs(tBurnStart, tBurnEnd));
    }

    LogMsg(NULL, "\n==============================================\n");
    if (result == 0)
    {
        LogMsg(NULL, "All panels DG programmed and verified successfully.\n");
    }
    else
    {
        LogMsg(NULL, "DG programming failed on some panels, bitmask = 0x%02X:", result);
        for (i = 0; i < PANEL_COUNT; i++)
            if (result & (1 << i))
                printf(" %s", g_panelMap[i].name);
        printf("\n");
    }

    ft4222_lock_release(ft_lock_fd);

    struct timespec tMainEnd = TimeNow();
    LogMsg(NULL, "Operation complete, devices closed, total run time: %.6f s (%.3f ms).\n",
           TimeDiffSec(tStartMain, tMainEnd), TimeDiffMs(tStartMain, tMainEnd));

    return result;
}