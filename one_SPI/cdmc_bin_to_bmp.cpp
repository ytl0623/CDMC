// g++ -O3 -std=c++17 -fopenmp cdmc_bin_to_bmp.cpp -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. -o cdmc_bin_to_bmp
//
// 一般 BMP：  ./cdmc_bin_to_bmp test.bin ./bmp
//             sudo ./cdmc_bin_to_bmp --flash ./bmp
//
// ★ 直接顯示到螢幕 (framebuffer，最快) ★
//   單色：     sudo ./cdmc_bin_to_bmp --flash ./show --color R --gray 20 --fb
//   ★ [TAG:WHITE] 白畫面 (R+G+B 同一 gray 合併)：
//              sudo ./cdmc_bin_to_bmp --flash ./show --color W --gray 100 --fb
//   ★ [TAG:WHITE-RGB] 白畫面 (R/G/B 三色各自 gray 合併)：
//              sudo ./cdmc_bin_to_bmp --flash ./show --color W --gray-r 80 --gray-g 128 --gray-b 100 --fb
//   快取 bin 後讀 RAM 檔 (最快、不用每次讀 flash)：
//              sudo ./cdmc_bin_to_bmp --flash ./show --fb --color R --gray 20 --save-bin /dev/shm/cdmc.bin
//              ./cdmc_bin_to_bmp /dev/shm/cdmc.bin --fb --color G --gray 64
//   常駐服務 (flash 只讀一次)：
//              sudo ./cdmc_bin_to_bmp --flash ./show --serve
//                stdin 餵： "R 20" / "G 64" / "B 128" / "W 100" / "W 80 128 100" ... "q" 結束

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// framebuffer 直顯所需
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/kd.h>

#ifndef NO_FLASH
extern "C" {
#include "ftd2xx.h"
#include "libft4222.h"
}
#endif

namespace fs = std::filesystem;

static constexpr int INDEX_BITS_PER_VALUE = 14;
static constexpr int RULE_ROWS            = 16384;
static constexpr int RULE_COLS            = 21;
static constexpr int DEFAULT_INDEX_ROWS   = 660;   // 360 660
static constexpr int DEFAULT_INDEX_COLS   = 1036;  // 1092 1036

static constexpr int HARDCODED_HSIZE     = 1;
static constexpr int HARDCODED_VSIZE     = 1;
static constexpr int HARDCODED_LEVELS[7] = { 24, 32, 64, 96, 128, 192, 224 };

// Flash (對齊 SPI_read.c：QSPI 讀取 + 尾端 4-byte checksum)
#ifndef NO_FLASH
#define CMD_QUAD_READ_6B 0x6B           // 1-1-4 mode: 指令(1)+地址(3)+Dummy(1)
#define FLASH_SIZE       4621936        // 1036x660: 4621932(資料) + 4(checksum)
                                        // 1092x360 版本改成 3096072 + 4
#define CHUNK_SIZE       32768          // 每次讀取 32KB
#define CHECKSUM_BYTES   4              // 尾端 32-bit checksum
#endif

// ===================== IntTable (flat vector) =====================
struct IntTable {
    int rows = 0;
    int cols = 0;
    std::vector<int> data;

    void Init(int r, int c) {
        rows = r;
        cols = c;
        data.assign(static_cast<std::size_t>(r) * c, 0);
    }
    inline int  at (int r, int c) const { return data[static_cast<std::size_t>(r) * cols + c]; }
    inline void set(int r, int c, int v) { data[static_cast<std::size_t>(r) * cols + c] = v; }
};

// ===================== Layout =====================
struct Layout {
    int indexRows;
    int indexCols;
    int ruleRows = RULE_ROWS;
    int ruleCols = RULE_COLS;

    std::size_t IndexBytesPerColor() const {
        std::size_t totalBits = static_cast<std::size_t>(indexRows) *
                                static_cast<std::size_t>(indexCols) *
                                static_cast<std::size_t>(INDEX_BITS_PER_VALUE);
        return (totalBits + 7) / 8;
    }
    std::size_t RuleBytesPerColor() const {
        return static_cast<std::size_t>(ruleRows) * static_cast<std::size_t>(ruleCols);
    }
    std::size_t TotalBytes() const {
        return 3 * IndexBytesPerColor() + 3 * RuleBytesPerColor();
    }
};

// ===================== BIN 解析 =====================

// MSB-first bit reader (對齊 C# LoadIntTableFromBin14bit)
static int ReadBitsMsbFirst(const uint8_t* data, std::size_t totalBits,
                            std::size_t bitOffset, int width) {
    int value = 0;
    for (int i = 0; i < width; ++i) {
        std::size_t pos = bitOffset + i;
        if (pos >= totalBits) { value = (value << 1); continue; }
        std::size_t bytePos = pos >> 3;
        int bitInByte = 7 - static_cast<int>(pos & 0x07);
        int bit = (data[bytePos] >> bitInByte) & 0x01;
        value = (value << 1) | bit;
    }
    return value;
}

static bool Unpack14bitTable(const uint8_t* data, std::size_t dataBytes,
                             int rows, int cols, IntTable& out) {
    std::size_t totalBits = static_cast<std::size_t>(rows) *
                            static_cast<std::size_t>(cols) *
                            static_cast<std::size_t>(INDEX_BITS_PER_VALUE);
    std::size_t neededBytes = (totalBits + 7) / 8;
    if (dataBytes < neededBytes) {
        std::cerr << "[ERROR] 14-bit unpack: have " << dataBytes
                  << " bytes, need " << neededBytes << "\n";
        return false;
    }
    std::size_t availBits = dataBytes * 8u;
    out.Init(rows, cols);
    std::size_t bitPos = 0;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            int v = ReadBitsMsbFirst(data, availBits, bitPos, INDEX_BITS_PER_VALUE);
            out.set(r, c, v);
            bitPos += INDEX_BITS_PER_VALUE;
        }
    }
    return true;
}

static bool Unpack8bitTable(const uint8_t* data, std::size_t dataBytes,
                            int rows, int cols, IntTable& out) {
    std::size_t needed = static_cast<std::size_t>(rows) * static_cast<std::size_t>(cols);
    if (dataBytes < needed) {
        std::cerr << "[ERROR] 8-bit unpack: have " << dataBytes
                  << " bytes, need " << needed << "\n";
        return false;
    }
    out.Init(rows, cols);
    std::size_t idx = 0;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c)
            out.set(r, c, static_cast<int>(data[idx++]));
    return true;
}

static int CountNonZeroRows(const IntTable& t) {
    int lastNonZero = -1;
    for (int r = 0; r < t.rows; ++r)
        for (int c = 0; c < t.cols; ++c)
            if (t.at(r, c) != 0) { lastNonZero = r; break; }
    return lastNonZero + 1;
}

static bool SaveTableCsv(const IntTable& t, const fs::path& filePath, int rowLimit) {
    int outputRows = (rowLimit > 0 && rowLimit < t.rows) ? rowLimit : t.rows;
    if (outputRows <= 0) outputRows = 1;
    std::ofstream ofs(filePath, std::ios::out | std::ios::trunc);
    if (!ofs) {
        std::cerr << "[ERROR] Cannot open for write: " << filePath.string() << "\n";
        return false;
    }
    for (int r = 0; r < outputRows; ++r) {
        for (int c = 0; c < t.cols; ++c) {
            if (c > 0) ofs << ',';
            ofs << t.at(r, c);
        }
        ofs << '\n';
    }
    return true;
}

// ===================== Flash 讀取 (QSPI 1-1-4, 對齊 SPI_read.c) =====================
#ifndef NO_FLASH
// 讀取 [startAddr, startAddr+readBytes) 的「資料區」，
// 並額外讀取 flash 尾端 4-byte checksum 做驗證。
// outBuf 只會包含資料本體（不含 checksum）。
static bool ReadFlashViaFt4222(std::vector<uint8_t>& outBuf,
                               std::size_t readBytes,
                               uint32_t startAddr,
                               uint32_t& outChecksum) {
    FT_HANDLE ftHandle = nullptr;
    uint32 szTransferred = 0;          // MultiReadWrite 用 uint32
    FT4222_STATUS status;

    if (readBytes == 0 || startAddr + readBytes > FLASH_SIZE) {
        std::cerr << "[ERROR] Invalid flash read range: start=0x"
                  << std::hex << startAddr << ", len=0x" << readBytes
                  << std::dec << "\n";
        return false;
    }
    if (FT_Open(0, &ftHandle) != FT_OK) {
        std::cerr << "[ERROR] Cannot open FT4222 device.\n";
        return false;
    }

    // 1. 初始化 QSPI (對齊 SPI_read.c: SPI_IO_QUAD, CLK_DIV_4)
    status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_QUAD, CLK_DIV_4,
                                   CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        std::cerr << "[ERROR] SPI init failed, status=" << status << "\n";
        FT_Close(ftHandle);
        return false;
    }
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);

    std::cout << "--- Reading Flash via QSPI 1-1-4 (CMD 0x6B, 3-byte Addr + 1 Dummy) ---\n";
    std::printf("Start addr : 0x%06X\n", startAddr);
    std::printf("Read bytes : %zu (data, checksum 另計)\n", readBytes);
    std::cout << "Chunk Size : " << CHUNK_SIZE << " bytes\n";

    outBuf.resize(readBytes);
    outChecksum = 0;
    uint32_t checksumRD = 0;           // flash 尾端存的 checksum

    auto t0 = std::chrono::steady_clock::now();
    bool ok = true;
    uint8_t write_buf[5];

    // 是否需要順便讀 flash 尾端的 4-byte checksum
    //（只有從頭讀到資料區尾端時才驗證：startAddr==0 且 readBytes==FLASH_SIZE-4）
    const bool verifyChecksum =
        (startAddr == 0 && readBytes == (std::size_t)(FLASH_SIZE - CHECKSUM_BYTES));
    // 總共要從 flash 讀的 bytes（含 checksum）
    const std::size_t totalRead = verifyChecksum ? readBytes + CHECKSUM_BYTES
                                                 : readBytes;

    for (std::size_t off = 0; off < totalRead; off += CHUNK_SIZE) {
        std::size_t chunk = std::min<std::size_t>(CHUNK_SIZE, totalRead - off);
        uint32_t addr = startAddr + static_cast<uint32_t>(off);

        // 是否為最後一個 chunk（可能含 checksum）
        const bool finalFlag = verifyChecksum && (off + chunk >= totalRead);

        write_buf[0] = CMD_QUAD_READ_6B;
        write_buf[1] = static_cast<uint8_t>((addr >> 16) & 0xFF);
        write_buf[2] = static_cast<uint8_t>((addr >> 8)  & 0xFF);
        write_buf[3] = static_cast<uint8_t>( addr        & 0xFF);
        write_buf[4] = 0x00;   // Dummy Byte

        // 暫存 buffer：最後一個 chunk 可能包含 checksum，不能直接寫進 outBuf
        static std::vector<uint8_t> tmp;
        tmp.resize(chunk);

        status = FT4222_SPIMaster_MultiReadWrite(
            ftHandle,
            tmp.data(),                     // readBuffer
            write_buf,                      // writeBuffer
            5,                              // singleWriteLen: cmd+addr+dummy
            0,                              // multiWriteLen
            static_cast<uint16>(chunk),     // multiReadLen
            &szTransferred);

        if (status != FT4222_OK) {
            std::cerr << "\n[ERROR] Read failed at 0x"
                      << std::hex << addr << std::dec
                      << ", code=" << status << "\n";
            ok = false; break;
        }

        // --- 資料 / checksum 拆分與累加 (對齊 SPI_read.c) ---
        for (uint32 i = 0; i < szTransferred; ++i) {
            const std::size_t globalPos = off + i;
            if (globalPos < readBytes) {
                // 資料本體
                outBuf[globalPos] = tmp[i];
                outChecksum += tmp[i];
            } else if (finalFlag) {
                // 尾端 4 bytes: flash 內存的 checksum (big-endian)
                const std::size_t ckIdx = globalPos - readBytes;   // 0..3
                checksumRD |= static_cast<uint32_t>(tmp[i]) << (8 * (3 - ckIdx));
            }
        }

        if ((off & 0x7FFFF) == 0) {
            float progress = static_cast<float>(off) / totalRead * 100.0f;
            std::printf("\rReading: %.1f%% [Addr: 0x%06X]", progress, addr);
            std::fflush(stdout);
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    double sec = std::chrono::duration<double>(t1 - t0).count();

    std::cout << "\n\n--- Flash Read Result ---\n";
    if (ok) {
        std::cout << "Status     : 100.0% [Done]\n";
        std::cout << "File size  : " << readBytes << " bytes\n";
        std::printf("Total time : %.3f sec\n", sec);
        std::printf("Avg speed  : %.2f KB/s\n", (readBytes / 1024.0) / sec);
        std::printf("Checksum   : 0x%08X\n", outChecksum);
        if (verifyChecksum) {
            std::printf("Checksum_RD: 0x%08X\n", checksumRD);
            if (outChecksum != checksumRD) {
                std::cerr << "[WARN] Checksum mismatch! 資料可能有誤。\n";
                // 如要嚴格處理可改成 ok = false;
            } else {
                std::cout << "Checksum   : OK (match)\n";
            }
        }
    }
    std::cout << "-------------------------\n";

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return ok;
}
#endif // NO_FLASH

// ===================== CDMC 渲染 =====================

inline float CDMC_RuleAt(const IntTable& ruleTable, int cluster, int lvIdx, int outChannel) {
    if (cluster < 0 || cluster >= ruleTable.rows) return 0.0f;
    if (lvIdx < 0 || lvIdx >= 7) return 0.0f;
    const int col = lvIdx * 3 + outChannel;
    if (col < 0 || col >= ruleTable.cols) return 0.0f;
    return static_cast<float>(ruleTable.at(cluster, col));
}

float CDMC_RuleInterp10Seg(const IntTable& ruleTable, int cluster, int gray,
                           const int* levels, int outChannel) {
    const int n = 7;
    if (gray < 0)   return 0.0f;
    if (gray > 255) return 0.0f;

    if (gray < levels[0]) {
        const float r1 = CDMC_RuleAt(ruleTable, cluster, 0, outChannel);
        return r1 * static_cast<float>(gray) / static_cast<float>(levels[0]);
    }
    if (gray > levels[n - 1]) {
        const float rN1 = CDMC_RuleAt(ruleTable, cluster, n - 2, outChannel);
        const float rN  = CDMC_RuleAt(ruleTable, cluster, n - 1, outChannel);
        const int span  = levels[n - 1] - levels[n - 2];
        const float slope = (span == 0) ? 0.0f : (rN - rN1) / static_cast<float>(span);
        return rN + slope * static_cast<float>(gray - levels[n - 1]);
    }
    for (int i = 0; i < n - 1; i++) {
        if (gray >= levels[i] && gray <= levels[i + 1]) {
            const float vLo = CDMC_RuleAt(ruleTable, cluster, i,     outChannel);
            const float vHi = CDMC_RuleAt(ruleTable, cluster, i + 1, outChannel);
            const int span  = levels[i + 1] - levels[i];
            if (span == 0) return vLo;
            const float t = static_cast<float>(gray - levels[i]) / static_cast<float>(span);
            return vLo + (vHi - vLo) * t;
        }
    }
    return 0.0f;
}

struct ContribCache {
    std::vector<std::array<float, 3>> data;
    int maxId = 0;
};

ContribCache CDMC_BuildClusterContribCache(const IntTable& ruleTable,
                                           const IntTable& idxTable,
                                           int gray, const int* levels) {
    int maxId = 0;
    for (int y = 0; y < idxTable.rows; y++)
        for (int x = 0; x < idxTable.cols; x++)
            if (idxTable.at(y, x) > maxId) maxId = idxTable.at(y, x);
    if (maxId >= ruleTable.rows) maxId = ruleTable.rows - 1;

    ContribCache cache;
    cache.maxId = maxId;
    cache.data.assign(maxId + 1, { 0.0f, 0.0f, 0.0f });

    std::vector<uint8_t> used(maxId + 1, 0);
    for (int y = 0; y < idxTable.rows; y++)
        for (int x = 0; x < idxTable.cols; x++) {
            const int v = idxTable.at(y, x);
            if (v >= 0 && v <= maxId) used[v] = 1;
        }

    for (int c = 0; c <= maxId; c++) {
        if (!used[c]) continue;
        cache.data[c][0] = CDMC_RuleInterp10Seg(ruleTable, c, gray, levels, 0);
        cache.data[c][1] = CDMC_RuleInterp10Seg(ruleTable, c, gray, levels, 1);
        cache.data[c][2] = CDMC_RuleInterp10Seg(ruleTable, c, gray, levels, 2);
    }
    return cache;
}

inline int CDMC_Clamp8(int v) {
    if (v < 0)   return 0;
    if (v > 255) return 255;
    return v;
}

inline float CDMC_GetContrib(const ContribCache& cache, int id, int ch) {
    if (id < 0 || id > cache.maxId) return 0.0f;
    return cache.data[id][ch];
}

// ===================== Gamma (線性光合成) =====================
// 驅動碼經 gamma 曲線才變成亮度,所以「三個次像素同時點亮」要在
// 線性光空間相加,不能直接把碼相加。
static float CDMC_GAMMA = 2.2f;          // --gamma 可覆寫

struct CDMC_GammaLut {
    static constexpr int   N    = 8192;
    static constexpr float VMAX = 1024.0f;   // 涵蓋外插後的最大值
    std::vector<float> fwd;
    float g = 2.2f, inv = 1.0f / 2.2f;
    bool  ready = false;

    void Init(float gamma) {
        g = gamma; inv = 1.0f / gamma;
        fwd.resize(N + 1);
        for (int i = 0; i <= N; ++i)
            fwd[i] = std::pow((VMAX * i / N) / 255.0f, g);
        ready = true;
    }
    inline float Fwd(float v) const {          // 驅動碼 -> 線性光
        if (v <= 0.0f) return 0.0f;
        if (v >= VMAX) return std::pow(v / 255.0f, g);
        const float x = v * (N / VMAX);
        const int   i = static_cast<int>(x);
        return fwd[i] + (fwd[i + 1] - fwd[i]) * (x - i);
    }
    inline float Inv(float L) const {          // 線性光 -> 驅動碼
        return (L <= 0.0f) ? 0.0f : 255.0f * std::pow(L, inv);
    }
};

static CDMC_GammaLut g_gamma;

// 三個來源在線性光空間相加後還原成驅動碼。
// 只有一個來源非零時直接取值 (γ⁻¹(γ(x)) = x),避免無謂的浮點誤差。
inline float CDMC_LinearAdd3(float a, float b, float c)
{
    int nz = 0; float only = 0.0f;
    if (a > 0.0f) { ++nz; only = a; }
    if (b > 0.0f) { ++nz; only = b; }
    if (c > 0.0f) { ++nz; only = c; }
    if (nz <= 1) return only;
    return g_gamma.Inv(g_gamma.Fwd(a) + g_gamma.Fwd(b) + g_gamma.Fwd(c));
}

// ===================== Framebuffer 直顯 =====================
struct Framebuffer {
    int fd = -1;
    uint8_t* mem = nullptr;
    size_t   memlen = 0;
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    int sw = 0, sh = 0;     // 螢幕寬高 (px)
    int bpp = 0;            // bytes per pixel
    uint32_t stride = 0;    // bytes per line

    bool Open(const char* dev) {
        fd = ::open(dev, O_RDWR);
        if (fd < 0) {
            std::cerr << "[ERROR] open " << dev << ": " << std::strerror(errno) << "\n";
            return false;
        }
        if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 ||
            ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0) {
            std::cerr << "[ERROR] FBIOGET_*SCREENINFO failed: " << std::strerror(errno) << "\n";
            ::close(fd); fd = -1; return false;
        }
        sw     = var.xres;
        sh     = var.yres;
        bpp    = var.bits_per_pixel / 8;
        stride = fix.line_length;
        memlen = static_cast<size_t>(stride) * var.yres_virtual;
        mem = static_cast<uint8_t*>(
            mmap(nullptr, memlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
        if (mem == MAP_FAILED) {
            std::cerr << "[ERROR] mmap framebuffer failed: " << std::strerror(errno) << "\n";
            mem = nullptr; ::close(fd); fd = -1; return false;
        }
        std::printf("[FB] %dx%d  %dbpp  stride=%u  R[%u:%u] G[%u:%u] B[%u:%u]\n",
                    sw, sh, var.bits_per_pixel, stride,
                    var.red.offset,  var.red.length,
                    var.green.offset, var.green.length,
                    var.blue.offset,  var.blue.length);
        return true;
    }

    inline uint32_t Pack(uint8_t r, uint8_t g, uint8_t b) const {
        uint32_t R = (var.red.length   >= 8) ? r : (r >> (8 - var.red.length));
        uint32_t G = (var.green.length >= 8) ? g : (g >> (8 - var.green.length));
        uint32_t B = (var.blue.length  >= 8) ? b : (b >> (8 - var.blue.length));
        return (R << var.red.offset) | (G << var.green.offset) | (B << var.blue.offset);
    }

    // 把一個顏色填到 (sx0,sy0) 起算的 hSize x vSize 區塊
    inline void PutBlock(int sx0, int sy0, int hSize, int vSize, uint32_t px) {
        for (int vy = 0; vy < vSize; ++vy) {
            const int sy = sy0 + vy;
            if (sy < 0 || sy >= sh) continue;
            uint8_t* row = mem + static_cast<size_t>(sy) * stride
                               + static_cast<size_t>(sx0) * bpp;
            for (int vx = 0; vx < hSize; ++vx) {
                const int sx = sx0 + vx;
                if (sx < 0 || sx >= sw) { row += bpp; continue; }
                if      (bpp == 4) *reinterpret_cast<uint32_t*>(row) = px;
                else if (bpp == 2) *reinterpret_cast<uint16_t*>(row) = (uint16_t)px;
                else if (bpp == 3) { row[0]=(uint8_t)(px); row[1]=(uint8_t)(px>>8); row[2]=(uint8_t)(px>>16); }
                else               *row = (uint8_t)px;
                row += bpp;
            }
        }
    }

    void Clear(uint32_t packed = 0) {
        if (!mem) return;
        if (bpp == 4) {
            uint32_t* p = reinterpret_cast<uint32_t*>(mem);
            size_t n = memlen / 4;
            std::fill(p, p + n, packed);
        } else {
            std::memset(mem, 0, memlen);
        }
    }

    void Close() {
        if (mem) { munmap(mem, memlen); mem = nullptr; }
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
};

// 只渲染「單一顏色」直接寫進 framebuffer（最快：不存檔、不開 fbi、不算另外兩色）
void CDMC_RenderOneColorToFB(Framebuffer& fb,
                             int grayLevel, const int* levelArr,
                             int hSize, int vSize,
                             const IntTable& idx, const IntTable& rule)
{
    ContribCache cc = CDMC_BuildClusterContribCache(rule, idx, grayLevel, levelArr);

    const int idxRows = idx.rows;
    const int idxCols = idx.cols;
    const int imgW    = idxCols * hSize;
    const int imgH    = idxRows * vSize;

    const int offX = (fb.sw > imgW) ? (fb.sw - imgW) / 2 : 0;
    const int offY = (fb.sh > imgH) ? (fb.sh - imgH) / 2 : 0;

#ifdef _OPENMP
#pragma omp parallel for
#endif
    for (int by = 0; by < idxRows; ++by) {
        const int sy0 = offY + by * vSize;
        for (int bx = 0; bx < idxCols; ++bx) {
            const int c = idx.at(by, bx);
            const uint8_t r = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(cc, c, 0)));
            const uint8_t g = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(cc, c, 1)));
            const uint8_t b = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(cc, c, 2)));
            fb.PutBlock(offX + bx * hSize, sy0, hSize, vSize, fb.Pack(r, g, b));
        }
    }
}

// >>>>>>>>>>>>>>>>>>>>>>>>>>>>>> [TAG:WHITE] >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>
// White 合併：把 R / G / B 三個 index 的貢獻在「線性光空間」相加後還原成驅動碼。
//   物理意義 = R、G、B 三個次像素同時點亮 → 整體呈現白色。
//   ★ 注意：亮度可以相加，驅動碼不行。驅動碼要先經 ^gamma 轉成光、
//     相加、再 ^(1/gamma) 轉回來。直接把碼相加會高估 25~35%。
//   [TAG:WHITE-RGB] 三色可各自指定不同的 gray (gR / gG / gB)。
inline void CDMC_WhitePixel(const ContribCache& rC,
                            const ContribCache& gC,
                            const ContribCache& bC,
                            int rId, int gId, int bId,
                            uint8_t& oR, uint8_t& oG, uint8_t& oB)
{
    const float fr = CDMC_LinearAdd3(CDMC_GetContrib(rC, rId, 0),
                                     CDMC_GetContrib(gC, gId, 0),
                                     CDMC_GetContrib(bC, bId, 0));
    const float fg = CDMC_LinearAdd3(CDMC_GetContrib(rC, rId, 1),
                                     CDMC_GetContrib(gC, gId, 1),
                                     CDMC_GetContrib(bC, bId, 1));
    const float fb = CDMC_LinearAdd3(CDMC_GetContrib(rC, rId, 2),
                                     CDMC_GetContrib(gC, gId, 2),
                                     CDMC_GetContrib(bC, bId, 2));
    oR = (uint8_t)CDMC_Clamp8((int)std::lround(fr));
    oG = (uint8_t)CDMC_Clamp8((int)std::lround(fg));
    oB = (uint8_t)CDMC_Clamp8((int)std::lround(fb));
}

// [TAG:WHITE][TAG:WHITE-RGB] 直接把白畫面寫進 framebuffer
//   gR / gG / gB = R / G / B 三色各自的灰階 (要同灰階就三個傳一樣)
void CDMC_RenderWhiteToFB(Framebuffer& fb,
                          int gR, int gG, int gB, const int* levelArr,
                          int hSize, int vSize,
                          const IntTable& R_Index, const IntTable& G_Index, const IntTable& B_Index,
                          const IntTable& R_Rule,  const IntTable& G_Rule,  const IntTable& B_Rule)
{
    ContribCache rC = CDMC_BuildClusterContribCache(R_Rule, R_Index, gR, levelArr);
    ContribCache gC = CDMC_BuildClusterContribCache(G_Rule, G_Index, gG, levelArr);
    ContribCache bC = CDMC_BuildClusterContribCache(B_Rule, B_Index, gB, levelArr);

    const int idxRows = R_Index.rows;
    const int idxCols = R_Index.cols;
    const int imgW    = idxCols * hSize;
    const int imgH    = idxRows * vSize;

    const int offX = (fb.sw > imgW) ? (fb.sw - imgW) / 2 : 0;
    const int offY = (fb.sh > imgH) ? (fb.sh - imgH) / 2 : 0;

#ifdef _OPENMP
#pragma omp parallel for
#endif
    for (int by = 0; by < idxRows; ++by) {
        const int sy0 = offY + by * vSize;
        for (int bx = 0; bx < idxCols; ++bx) {
            uint8_t r, g, b;
            CDMC_WhitePixel(rC, gC, bC,
                            R_Index.at(by, bx), G_Index.at(by, bx), B_Index.at(by, bx),
                            r, g, b);
            fb.PutBlock(offX + bx * hSize, sy0, hSize, vSize, fb.Pack(r, g, b));
        }
    }
}
// <<<<<<<<<<<<<<<<<<<<<<<<<<<<<< [TAG:WHITE] <<<<<<<<<<<<<<<<<<<<<<<<<<<<<<

// ===================== BMP 24bpp writer =====================
#pragma pack(push, 1)
struct BMPFileHeader {
    uint16_t bfType{ 0x4D42 };
    uint32_t bfSize{ 0 };
    uint16_t bfReserved1{ 0 };
    uint16_t bfReserved2{ 0 };
    uint32_t bfOffBits{ 54 };
};
struct BMPInfoHeader {
    uint32_t biSize{ 40 };
    int32_t  biWidth{ 0 };
    int32_t  biHeight{ 0 };
    uint16_t biPlanes{ 1 };
    uint16_t biBitCount{ 24 };
    uint32_t biCompression{ 0 };
    uint32_t biSizeImage{ 0 };
    int32_t  biXPelsPerMeter{ 2835 };
    int32_t  biYPelsPerMeter{ 2835 };
    uint32_t biClrUsed{ 0 };
    uint32_t biClrImportant{ 0 };
};
#pragma pack(pop)

void WriteBMP24(const std::string& path, int width, int height,
                const std::vector<uint8_t>& pixelsTopDownBGR) {
    const int rowSize = ((width * 3 + 3) / 4) * 4;
    const int padding = rowSize - width * 3;

    BMPFileHeader fh;
    BMPInfoHeader ih;
    ih.biWidth  = width;
    ih.biHeight = height;
    fh.bfSize   = 54 + static_cast<uint32_t>(rowSize) * static_cast<uint32_t>(height);

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) throw std::runtime_error("Cannot write BMP: " + path);

    ofs.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    ofs.write(reinterpret_cast<const char*>(&ih), sizeof(ih));

    const uint8_t pad[3] = { 0, 0, 0 };
    for (int y = height - 1; y >= 0; y--) {
        ofs.write(reinterpret_cast<const char*>(
                      &pixelsTopDownBGR[static_cast<size_t>(y) * width * 3]),
                  static_cast<std::streamsize>(width) * 3);
        if (padding) ofs.write(reinterpret_cast<const char*>(pad), padding);
    }
}

// ===================== 單灰階渲染 (3 色,給 BMP 用) =====================
void CDMC_RenderOneGraySplitted(
    int grayLevel, const int* levelArr,
    int hSize, int vSize,
    const IntTable& R_Index, const IntTable& G_Index, const IntTable& B_Index,
    const IntTable& R_Rule,  const IntTable& G_Rule,  const IntTable& B_Rule,
    std::vector<uint8_t>& outR,
    std::vector<uint8_t>& outG,
    std::vector<uint8_t>& outB,
    int& outWidth, int& outHeight)
{
    const int idxRows = R_Index.rows;
    const int idxCols = R_Index.cols;
    const int width   = idxCols * hSize;
    const int height  = idxRows * vSize;

    outWidth  = width;
    outHeight = height;

    ContribCache rContrib = CDMC_BuildClusterContribCache(R_Rule, R_Index, grayLevel, levelArr);
    ContribCache gContrib = CDMC_BuildClusterContribCache(G_Rule, G_Index, grayLevel, levelArr);
    ContribCache bContrib = CDMC_BuildClusterContribCache(B_Rule, B_Index, grayLevel, levelArr);

    outR.assign(static_cast<size_t>(width) * height * 3, 0);
    outG.assign(static_cast<size_t>(width) * height * 3, 0);
    outB.assign(static_cast<size_t>(width) * height * 3, 0);

#ifdef _OPENMP
#pragma omp parallel for
#endif
    for (int by = 0; by < idxRows; by++)
    {
        const int y0 = by * vSize;
        const int y1 = std::min(y0 + vSize, height);

        for (int bx = 0; bx < idxCols; bx++)
        {
            const int rC = R_Index.at(by, bx);
            const int gC = G_Index.at(by, bx);
            const int bC = B_Index.at(by, bx);

            const uint8_t rrOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(rContrib, rC, 0)));
            const uint8_t rgOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(rContrib, rC, 1)));
            const uint8_t rbOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(rContrib, rC, 2)));

            const uint8_t grOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(gContrib, gC, 0)));
            const uint8_t ggOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(gContrib, gC, 1)));
            const uint8_t gbOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(gContrib, gC, 2)));

            const uint8_t brOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(bContrib, bC, 0)));
            const uint8_t bgOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(bContrib, bC, 1)));
            const uint8_t bbOut = (uint8_t)CDMC_Clamp8((int)std::lround(CDMC_GetContrib(bContrib, bC, 2)));

            const int x0 = bx * hSize;
            const int x1 = std::min(x0 + hSize, width);

            for (int y = y0; y < y1; y++) {
                size_t rowBase = (static_cast<size_t>(y) * width + x0) * 3;
                for (int x = x0; x < x1; x++) {
                    outR[rowBase + 0] = rbOut; outR[rowBase + 1] = rgOut; outR[rowBase + 2] = rrOut;
                    outG[rowBase + 0] = gbOut; outG[rowBase + 1] = ggOut; outG[rowBase + 2] = grOut;
                    outB[rowBase + 0] = bbOut; outB[rowBase + 1] = bgOut; outB[rowBase + 2] = brOut;
                    rowBase += 3;
                }
            }
        }
    }
}

// >>>>>>>>>>>>>>>>>>>>>>>>>>>>>> [TAG:WHITE] >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>
// [TAG:WHITE][TAG:WHITE-RGB] 白畫面渲染成單張 BGR buffer (給 --color W 寫 BMP 用)
//   gR / gG / gB = R / G / B 三色各自的灰階
void CDMC_RenderWhiteSplitted(
    int gR, int gG, int gB, const int* levelArr,
    int hSize, int vSize,
    const IntTable& R_Index, const IntTable& G_Index, const IntTable& B_Index,
    const IntTable& R_Rule,  const IntTable& G_Rule,  const IntTable& B_Rule,
    std::vector<uint8_t>& outW, int& outWidth, int& outHeight)
{
    const int idxRows = R_Index.rows;
    const int idxCols = R_Index.cols;
    const int width   = idxCols * hSize;
    const int height  = idxRows * vSize;
    outWidth  = width;
    outHeight = height;

    ContribCache rC = CDMC_BuildClusterContribCache(R_Rule, R_Index, gR, levelArr);
    ContribCache gC = CDMC_BuildClusterContribCache(G_Rule, G_Index, gG, levelArr);
    ContribCache bC = CDMC_BuildClusterContribCache(B_Rule, B_Index, gB, levelArr);

    outW.assign(static_cast<size_t>(width) * height * 3, 0);

#ifdef _OPENMP
#pragma omp parallel for
#endif
    for (int by = 0; by < idxRows; by++) {
        const int y0 = by * vSize;
        const int y1 = std::min(y0 + vSize, height);
        for (int bx = 0; bx < idxCols; bx++) {
            uint8_t r, g, b;
            CDMC_WhitePixel(rC, gC, bC,
                            R_Index.at(by, bx), G_Index.at(by, bx), B_Index.at(by, bx),
                            r, g, b);
            const int x0 = bx * hSize;
            const int x1 = std::min(x0 + hSize, width);
            for (int y = y0; y < y1; y++) {
                size_t rowBase = (static_cast<size_t>(y) * width + x0) * 3;
                for (int x = x0; x < x1; x++) {
                    outW[rowBase + 0] = b;   // BGR
                    outW[rowBase + 1] = g;
                    outW[rowBase + 2] = r;
                    rowBase += 3;
                }
            }
        }
    }
}
// <<<<<<<<<<<<<<<<<<<<<<<<<<<<<< [TAG:WHITE] <<<<<<<<<<<<<<<<<<<<<<<<<<<<<<

// ===================== BIN → 6 張表 =====================
static bool ParseBinToTables(const std::vector<uint8_t>& raw, const Layout& layout,
                             IntTable& R_Index, IntTable& G_Index, IntTable& B_Index,
                             IntTable& R_Rule,  IntTable& G_Rule,  IntTable& B_Rule,
                             int dumpHexBytes)
{
    std::size_t expected = layout.TotalBytes();
    std::cout << "================ Layout ================\n"
              << "Index size : " << layout.indexRows << " x " << layout.indexCols
              << "  (14-bit packed, " << layout.IndexBytesPerColor()
              << " bytes per color)\n"
              << "Rule  size : " << layout.ruleRows << " x " << layout.ruleCols
              << "  (8-bit, "    << layout.RuleBytesPerColor()
              << " bytes per color)\n"
              << "Expected   : " << expected   << " bytes\n"
              << "Got        : " << raw.size() << " bytes\n";

    if (raw.size() < expected) {
        std::cerr << "[ERROR] Data too small. Got " << raw.size()
                  << ", need " << expected
                  << ". 請確認 --rows / --cols 是否正確。\n";
        return false;
    }

    if (dumpHexBytes > 0) {
        int n = std::min<int>(dumpHexBytes, static_cast<int>(raw.size()));
        std::cout << "-- First " << n << " bytes (hex) --\n";
        for (int i = 0; i < n; ++i) {
            std::printf("%02X ", raw[i]);
            if ((i & 0x0F) == 0x0F) std::printf("\n");
        }
        if (n & 0x0F) std::printf("\n");
    }

    std::size_t off = 0;
    const uint8_t* p = raw.data();
    std::size_t idxBytes  = layout.IndexBytesPerColor();
    std::size_t ruleBytes = layout.RuleBytesPerColor();

    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, R_Index)) return false;
    off += idxBytes;
    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, G_Index)) return false;
    off += idxBytes;
    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, B_Index)) return false;
    off += idxBytes;
    if (!Unpack8bitTable (p + off, ruleBytes, layout.ruleRows,  layout.ruleCols,  R_Rule )) return false;
    off += ruleBytes;
    if (!Unpack8bitTable (p + off, ruleBytes, layout.ruleRows,  layout.ruleCols,  G_Rule )) return false;
    off += ruleBytes;
    if (!Unpack8bitTable (p + off, ruleBytes, layout.ruleRows,  layout.ruleCols,  B_Rule )) return false;
    return true;
}

// >>>>>>>>>>>>>>>>>>>>>>>>>>>>>> [TAG:ORI] >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>
// 第一次拍攝 (原始)：不查 rule、不做線性內插，直接把指定灰階當「純色」填滿。
//   gR / gG / gB = R / G / B 三通道的灰階 (0 = 該通道不亮)。
//   例：gR=gG=gB=20 => 整片 RGB(20,20,20) 的 gray20 白畫面。
//   幾何沿用 index 維度 (idxRows x vSize, idxCols x hSize) 置中，方便跟校正後對齊。
void CDMC_RenderOriToFB(Framebuffer& fb,
                        int gR, int gG, int gB,
                        int hSize, int vSize,
                        const IntTable& refIndex)
{
    const int imgW = refIndex.cols * hSize;
    const int imgH = refIndex.rows * vSize;
    const int offX = (fb.sw > imgW) ? (fb.sw - imgW) / 2 : 0;
    const int offY = (fb.sh > imgH) ? (fb.sh - imgH) / 2 : 0;

    const uint8_t r = (uint8_t)CDMC_Clamp8(gR);
    const uint8_t g = (uint8_t)CDMC_Clamp8(gG);
    const uint8_t b = (uint8_t)CDMC_Clamp8(gB);
    fb.PutBlock(offX, offY, imgW, imgH, fb.Pack(r, g, b));
}

// [TAG:ORI] 純色填滿成 BGR buffer (給 --also-bmp / 非 --fb 寫檔用)
void CDMC_RenderOriSplitted(int gR, int gG, int gB,
                            int hSize, int vSize,
                            const IntTable& refIndex,
                            std::vector<uint8_t>& outW, int& outWidth, int& outHeight)
{
    const int width  = refIndex.cols * hSize;
    const int height = refIndex.rows * vSize;
    outWidth  = width;
    outHeight = height;

    const uint8_t r = (uint8_t)CDMC_Clamp8(gR);
    const uint8_t g = (uint8_t)CDMC_Clamp8(gG);
    const uint8_t b = (uint8_t)CDMC_Clamp8(gB);

    outW.assign(static_cast<size_t>(width) * height * 3, 0);
    for (size_t i = 0; i + 2 < outW.size(); i += 3) {
        outW[i + 0] = b;   // BGR
        outW[i + 1] = g;
        outW[i + 2] = r;
    }
}
// <<<<<<<<<<<<<<<<<<<<<<<<<<<<<< [TAG:ORI] <<<<<<<<<<<<<<<<<<<<<<<<<<<<

// ===================== Main =====================
static void PrintUsage(const char* exe)
{
    std::cerr <<
        "Usage:\n"
        "  Read file :  " << exe << " <bin_path> <outFolder>\n"
#ifndef NO_FLASH
        "  Read flash:  sudo " << exe << " --flash <outFolder>\n"
#endif
        "\n"
        "★ 直接顯示到螢幕 (framebuffer):\n"
        "  sudo " << exe << " --flash ./show --color R --gray 20 --fb\n"
        "  sudo " << exe << " --flash ./show --color W --gray 100 --fb            [TAG:WHITE] 白(同灰階)\n"
        "  sudo " << exe << " --flash ./show --color W --gray-r 80 --gray-g 128 --gray-b 100 --fb  [TAG:WHITE-RGB] 白(各自灰階)\n"
        "  sudo " << exe << " --flash ./show --serve     (常駐: stdin \"R 20\"/\"W 100\"/\"W 80 128 100\")\n"
        "\n"
        "Hardcoded (寫死):\n"
        "  hSize  = " << HARDCODED_HSIZE << "\n"
        "  vSize  = " << HARDCODED_VSIZE << "\n"
        "  Levels = { ";
    for (int i = 0; i < 7; ++i) {
        std::cerr << HARDCODED_LEVELS[i];
        if (i < 6) std::cerr << ", ";
    }
    std::cerr <<
        " }\n"
        "\nOptions:\n"
        "  --fb              直接渲染到 framebuffer 顯示 (預設不再寫 BMP)\n"
        "  --serve           常駐模式: flash/bin 只讀一次, stdin 每行即時顯示\n"
        "  --fbdev <path>    framebuffer 裝置 (預設 /dev/fb0)\n"
        "  --vt              顯示前把 console 切到圖形模式 (避免游標/訊息蓋住畫面)\n"
        "  --also-bmp        --fb 時順便輸出 BMP 檔到 outFolder\n"
        "  --color R/G/B/W/all  選擇顏色 (W=白, R+G+B合併; --fb 時請給單一色)\n"  // [TAG:WHITE]
        "  --gray N          指定灰階 1..255 (--fb 預設 128)\n"
        "  --gray-r N        [TAG:WHITE-RGB] W 合併時 R 通道灰階 0..255 (0=該色不亮)\n"
        "  --gray-g N        [TAG:WHITE-RGB] W 合併時 G 通道灰階 0..255\n"
        "  --gray-b N        [TAG:WHITE-RGB] W 合併時 B 通道灰階 0..255\n"
        "  --gamma G         [TAG:WHITE] 線性光合成的 gamma (預設 2.2, 1.0 = 舊的碼直接相加)\n"
        "  --rows N          Index 行數 (預設 " << DEFAULT_INDEX_ROWS << ")\n"
        "  --cols N          Index 欄數 (預設 " << DEFAULT_INDEX_COLS << ")\n"
        "  --save-csv        另外輸出 6 張中間 CSV\n"
        "  --full-csv        --save-csv 時 Rule 輸出完整 16384 列\n"
        "  --no-trim-index   --save-csv 時不修剪 Index CSV 尾端全零列\n"
        "  --dump-hex N      印出 BIN 前 N bytes 的 hex (除錯用)\n"
#ifndef NO_FLASH
        "  --flash           從 FT4222 SPI Flash 讀取\n"
        "  --flash-offset O  Flash 起始位址 (預設 0)\n"
        "  --save-bin <p>    讀 Flash 時順便 dump bin (可存到 /dev/shm 當快取)\n"
#endif
        ;
}

int main(int argc, char* argv[])
{
    try
    {
        if (argc < 2) { PrintUsage(argv[0]); return 1; }

        // --- 旗標 ---
        bool fromFlash    = false;
        bool saveCsv      = false;
        bool trimRule     = true;
        bool trimIndex    = true;
        int  dumpHexBytes = 0;
        int  indexRows    = DEFAULT_INDEX_ROWS;
        int  indexCols    = DEFAULT_INDEX_COLS;
        uint32_t flashOffset = 0;
        fs::path saveBinPath;

        int  singleGray = 0;                       // >0 表示只渲染這個灰階
        bool renderR = true, renderG = true, renderB = true;  // --color 控制
        bool colorExplicit = false;
        bool wantWhite = false;                    // [TAG:WHITE] --color W
        bool oriMode = false;                      // [TAG:ORI] 第一次拍攝, 純色不內插
        int  grayR = -1, grayG = -1, grayB = -1;   // [TAG:WHITE-RGB] 三色各自 gray (-1=未指定)

        // framebuffer 直顯
        bool fbMode    = false;
        bool serveMode = false;
        bool alsoBmp   = false;
        bool vtGraphics = false;
        std::string fbDev = "/dev/fb0";
        float gammaVal = 2.2f;                     // 線性光合成用的 gamma

        // --- 位置參數 ---
        std::vector<std::string> positional;

        auto readIntArg = [&](int& i, int& dst, const char* name) -> bool {
            if (++i >= argc) {
                std::cerr << "[ERROR] " << name << " needs a number.\n";
                return false;
            }
            dst = std::atoi(argv[i]);
            if (dst <= 0) {
                std::cerr << "[ERROR] " << name << " must be positive.\n";
                return false;
            }
            return true;
        };
        // [TAG:WHITE-RGB] 讀 0..255 的灰階參數
        auto readGrayArg = [&](int& i, int& dst, const char* name) -> bool {
            if (++i >= argc) { std::cerr << "[ERROR] " << name << " needs a number.\n"; return false; }
            dst = std::atoi(argv[i]);
            if (dst < 0 || dst > 255) { std::cerr << "[ERROR] " << name << " must be 0..255.\n"; return false; }
            return true;
        };

        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if      (a == "--flash")          { fromFlash = true; }
            else if (a == "--save-csv")       { saveCsv   = true; }
            else if (a == "--full-csv")       { trimRule  = false; }
            else if (a == "--no-trim-index")  { trimIndex = false; }
            else if (a == "--fb")             { fbMode = true; }
            else if (a == "--serve")          { serveMode = true; fbMode = true; }
            else if (a == "--also-bmp")       { alsoBmp = true; }
            else if (a == "--vt")             { vtGraphics = true; }
            else if (a == "--fbdev")          { if (++i >= argc) { std::cerr << "[ERROR] --fbdev needs a path.\n"; return 1; } fbDev = argv[i]; }
            else if (a == "--gamma") {
                if (++i >= argc) { std::cerr << "[ERROR] --gamma needs a number.\n"; return 1; }
                gammaVal = static_cast<float>(std::atof(argv[i]));
                if (gammaVal <= 0.0f) { std::cerr << "[ERROR] --gamma must be > 0.\n"; return 1; }
            }
            else if (a == "--rows")           { if (!readIntArg(i, indexRows, "--rows")) return 1; }
            else if (a == "--cols")           { if (!readIntArg(i, indexCols, "--cols")) return 1; }
            else if (a == "--dump-hex")       { if (!readIntArg(i, dumpHexBytes, "--dump-hex")) return 1; }
            // [TAG:WHITE-RGB] 三色各自灰階；給了任一個就視為要做 White 合併
            else if (a == "--gray-r")         { if (!readGrayArg(i, grayR, "--gray-r")) return 1; wantWhite = true; colorExplicit = true; }
            else if (a == "--gray-g")         { if (!readGrayArg(i, grayG, "--gray-g")) return 1; wantWhite = true; colorExplicit = true; }
            else if (a == "--gray-b")         { if (!readGrayArg(i, grayB, "--gray-b")) return 1; wantWhite = true; colorExplicit = true; }
            else if (a == "--ori")            { oriMode = true; }
            else if (a == "-r")               { if (!readGrayArg(i, grayR, "-r")) return 1; oriMode = true; }
            else if (a == "-g")               { if (!readGrayArg(i, grayG, "-g")) return 1; oriMode = true; }
            else if (a == "-b")               { if (!readGrayArg(i, grayB, "-b")) return 1; oriMode = true; }
            else if (a == "--flash-offset") {
                if (++i >= argc) { std::cerr << "[ERROR] --flash-offset needs a number.\n"; return 1; }
                flashOffset = static_cast<uint32_t>(std::strtoul(argv[i], nullptr, 0));
            }
            else if (a == "--save-bin") {
                if (++i >= argc) { std::cerr << "[ERROR] --save-bin needs a path.\n"; return 1; }
                saveBinPath = argv[i];
            }
            else if (a == "--gray") {
                if (++i >= argc) { std::cerr << "[ERROR] --gray needs a number.\n"; return 1; }
                singleGray = std::atoi(argv[i]);
                if (singleGray < 1 || singleGray > 255) {
                    std::cerr << "[ERROR] --gray must be 1..255.\n"; return 1;
                }
            }
            else if (a == "--color") {
                if (++i >= argc) { std::cerr << "[ERROR] --color needs R/G/B/W/all.\n"; return 1; }
                std::string c = argv[i];
                renderR = renderG = renderB = false;
                wantWhite = false;
                colorExplicit = true;
                if      (c == "R" || c == "r") renderR = true;
                else if (c == "G" || c == "g") renderG = true;
                else if (c == "B" || c == "b") renderB = true;
                else if (c == "W" || c == "w") { wantWhite = true; }   // [TAG:WHITE]
                else if (c == "all" || c == "ALL" || c == "All") { renderR = renderG = renderB = true; }
                else { std::cerr << "[ERROR] --color must be R/G/B/W/all.\n"; return 1; }
            }
            else { positional.push_back(a); }
        }

        // --- 解析位置參數 ---
        // 一般: file=<bin> <out> (2) / flash=<out> (1)
        // fb/serve: out 變成可選 (file 仍需 bin)
        size_t expected;
        if (fromFlash) expected = (fbMode || serveMode) ? 0 : 1;
        else           expected = (fbMode || serveMode) ? 1 : 2;
        if (positional.size() < expected) {
            std::cerr << "[ERROR] Need " << expected << " positional args, got "
                      << positional.size() << "\n\n";
            PrintUsage(argv[0]);
            return 1;
        }

        size_t pi = 0;
        fs::path binPath;
        if (!fromFlash) binPath = positional[pi++];
        fs::path outFolder = (pi < positional.size()) ? fs::path(positional[pi++]) : fs::path(".");

        // --- 使用寫死的渲染參數 ---
        const int hSize = HARDCODED_HSIZE;
        const int vSize = HARDCODED_VSIZE;
        int levels[7];
        for (int i = 0; i < 7; ++i) levels[i] = HARDCODED_LEVELS[i];

        if (hSize <= 0 || vSize <= 0)
            throw std::runtime_error("hSize / vSize must be > 0");
        for (int i = 1; i < 7; ++i)
            if (levels[i] <= levels[i - 1])
                throw std::runtime_error("Levels must be strictly increasing.");

        CDMC_GAMMA = gammaVal;
        g_gamma.Init(CDMC_GAMMA);
        std::printf("[GAMMA] %.4f (White 走線性光相加)\n", CDMC_GAMMA);
        Layout layout{ indexRows, indexCols, RULE_ROWS, RULE_COLS };

        // --- 1. 取得 raw bin ---
        std::vector<uint8_t> raw;
        std::string baseName;

        if (fromFlash) {
        #ifdef NO_FLASH
            std::cerr << "[ERROR] Flash mode disabled at compile time (NO_FLASH).\n";
            return 30;
        #else
            uint32_t checksum = 0;
            // 資料區 = FLASH_SIZE - 4 (尾端 4 bytes 為 checksum)
            std::size_t dataBytes = static_cast<std::size_t>(FLASH_SIZE)
                                    - CHECKSUM_BYTES - flashOffset;
            if (!ReadFlashViaFt4222(raw, dataBytes, flashOffset, checksum))
                return 31;
            if (!saveBinPath.empty()) {
                std::ofstream ofs(saveBinPath, std::ios::binary | std::ios::trunc);
                if (!ofs) {
                    std::cerr << "[WARN] Cannot save raw bin to " << saveBinPath.string() << "\n";
                } else {
                    ofs.write(reinterpret_cast<const char*>(raw.data()),
                              static_cast<std::streamsize>(raw.size()));
                    std::cout << "Raw bin saved: " << saveBinPath.string() << "\n";
                }
            }
        #endif
        } else {
            if (!fs::exists(binPath)) {
                std::cerr << "[ERROR] File not found: " << binPath.string() << "\n";
                return 2;
            }
            std::ifstream ifs(binPath, std::ios::binary | std::ios::ate);
            if (!ifs) {
                std::cerr << "[ERROR] Cannot open: " << binPath.string() << "\n";
                return 3;
            }
            std::streamsize fileSize = ifs.tellg();
            ifs.seekg(0, std::ios::beg);
            raw.resize(static_cast<std::size_t>(fileSize));
            if (!ifs.read(reinterpret_cast<char*>(raw.data()), fileSize)) {
                std::cerr << "[ERROR] Failed to read file.\n";
                return 5;
            }
            baseName = binPath.stem().string();
            std::cout << "Reading from file: " << binPath.string()
                      << " (" << fileSize << " bytes)\n";
        }

        // --- 2. 解析 6 張表 ---
        IntTable R_Index, G_Index, B_Index;
        IntTable R_Rule,  G_Rule,  B_Rule;
        if (!ParseBinToTables(raw, layout,
                              R_Index, G_Index, B_Index,
                              R_Rule,  G_Rule,  B_Rule, dumpHexBytes)) {
            return 20;
        }

        if (R_Rule.cols != 21 || G_Rule.cols != 21 || B_Rule.cols != 21)
            throw std::runtime_error("Rule 欄數必須為 21");

        std::cout << "----------------- Decoded -----------------\n"
                  << "R_Index = " << R_Index.rows << " x " << R_Index.cols << "\n"
                  << "G_Index = " << G_Index.rows << " x " << G_Index.cols << "\n"
                  << "B_Index = " << B_Index.rows << " x " << B_Index.cols << "\n"
                  << "R_Rule  = " << R_Rule.rows  << " x " << R_Rule.cols
                  << "  (valid: "  << CountNonZeroRows(R_Rule)  << ")\n"
                  << "G_Rule  = " << G_Rule.rows  << " x " << G_Rule.cols
                  << "  (valid: "  << CountNonZeroRows(G_Rule)  << ")\n"
                  << "B_Rule  = " << B_Rule.rows  << " x " << B_Rule.cols
                  << "  (valid: "  << CountNonZeroRows(B_Rule)  << ")\n";

        // 顏色 → 表 的小工具
        auto pickIdx  = [&](char col) -> const IntTable& {
            return (col == 'R') ? R_Index : (col == 'G') ? G_Index : B_Index;
        };
        auto pickRule = [&](char col) -> const IntTable& {
            return (col == 'R') ? R_Rule  : (col == 'G') ? G_Rule  : B_Rule;
        };

        // [TAG:WHITE-RGB] 把「未指定的通道」補成預設灰階 (預設用 --gray，否則 128)
        const int gWhiteDef = (singleGray > 0) ? singleGray : 128;
        const bool perChWhite = (grayR >= 0 || grayG >= 0 || grayB >= 0);
        const int gWR = (grayR >= 0) ? grayR : gWhiteDef;
        const int gWG = (grayG >= 0) ? grayG : gWhiteDef;
        const int gWB = (grayB >= 0) ? grayB : gWhiteDef;
        // [TAG:ORI] 純色: 未指定的通道 = 0 (該色不亮)
        const int gOR = (grayR >= 0) ? grayR : 0;
        const int gOG = (grayG >= 0) ? grayG : 0;
        const int gOB = (grayB >= 0) ? grayB : 0;

        // --- 3. (可選) 輸出 CSV / 建立輸出資料夾 (僅在要寫檔時) ---
        std::error_code ec;
        bool willWriteFiles = saveCsv || alsoBmp || (!fbMode && !serveMode);
        if (willWriteFiles) {
            fs::create_directories(outFolder, ec);
            if (ec) {
                std::cerr << "[ERROR] Cannot create output dir: " << outFolder.string()
                          << " (" << ec.message() << ")\n";
                return 11;
            }
        }

        if (saveCsv) {
            int rRuleValid = CountNonZeroRows(R_Rule);
            int gRuleValid = CountNonZeroRows(G_Rule);
            int bRuleValid = CountNonZeroRows(B_Rule);

            int rIdxValid = R_Index.rows, gIdxValid = G_Index.rows, bIdxValid = B_Index.rows;
            if (trimIndex) {
                int nzMax = std::max({ CountNonZeroRows(R_Index),
                                       CountNonZeroRows(G_Index),
                                       CountNonZeroRows(B_Index) });
                if (nzMax > 0 && nzMax < R_Index.rows)
                    rIdxValid = gIdxValid = bIdxValid = nzMax;
            }

            std::string b = baseName + "_Decoded";
            bool ok = true;
            ok &= SaveTableCsv(R_Index, outFolder / (b + "_R_Index.csv"), rIdxValid);
            ok &= SaveTableCsv(G_Index, outFolder / (b + "_G_Index.csv"), gIdxValid);
            ok &= SaveTableCsv(B_Index, outFolder / (b + "_B_Index.csv"), bIdxValid);
            ok &= SaveTableCsv(R_Rule,  outFolder / (b + "_R_Rule.csv"),  trimRule ? rRuleValid : -1);
            ok &= SaveTableCsv(G_Rule,  outFolder / (b + "_G_Rule.csv"),  trimRule ? gRuleValid : -1);
            ok &= SaveTableCsv(B_Rule,  outFolder / (b + "_B_Rule.csv"),  trimRule ? bRuleValid : -1);
            if (!ok) std::cerr << "[WARN] Some CSV writes failed.\n";
            else     std::cout << "Saved 6 CSVs to: " << outFolder.string() << "\n";
        }

        // ============================================================
        // ★ Framebuffer 直顯 / 常駐服務 ★
        // ============================================================
        if (fbMode || serveMode) {
            Framebuffer fb;
            if (!fb.Open(fbDev.c_str())) return 40;

            int ttyfd = -1;
            if (vtGraphics) {
                ttyfd = ::open("/dev/tty0", O_RDWR);
                if (ttyfd >= 0) ioctl(ttyfd, KDSETMODE, KD_GRAPHICS);
                else std::cerr << "[WARN] --vt: cannot open /dev/tty0 (跳過)\n";
            }

            fb.Clear(0);  // 先清成黑底

            if (serveMode) {
                std::cerr << "[SERVE] ready. \"<R|G|B> <gray>\" 或 \"W <gray>\" 或 \"W <gR> <gG> <gB>\", 'q' 離開。\n";
                std::cout << "READY" << std::endl;
                std::string line;
                while (std::getline(std::cin, line)) {
                    std::istringstream iss(line);
                    std::string ctok;
                    if (!(iss >> ctok)) continue;
                    if (ctok == "q" || ctok == "quit" || ctok == "exit") break;
                    char col = (char)std::toupper((unsigned char)ctok[0]);

                    auto t0 = std::chrono::steady_clock::now();

                    if (col == 'W') {   // [TAG:WHITE][TAG:WHITE-RGB]
                        int a = 0, b = 0, c = 0;
                        if (!(iss >> a)) { std::cout << "ERR parse" << std::endl; continue; }
                        int gr, gg, gb;
                        if (iss >> b >> c) { gr = a; gg = b; gb = c; }  // "W gR gG gB"
                        else               { gr = gg = gb = a;       }  // "W gray"
                        if (gr < 0 || gr > 255 || gg < 0 || gg > 255 || gb < 0 || gb > 255) {
                            std::cout << "ERR gray" << std::endl; continue;
                        }
                        CDMC_RenderWhiteToFB(fb, gr, gg, gb, levels, hSize, vSize,
                                             R_Index, G_Index, B_Index,
                                             R_Rule,  G_Rule,  B_Rule);
                        auto t1 = std::chrono::steady_clock::now();
                        long us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
                        std::cout << "OK W " << gr << " " << gg << " " << gb
                                  << " (" << us / 1000.0 << " ms)" << std::endl;
                    } else if (col == 'R' || col == 'G' || col == 'B') {
                        int g = 0;
                        if (!(iss >> g)) { std::cout << "ERR parse" << std::endl; continue; }
                        if (g < 1 || g > 255) { std::cout << "ERR gray" << std::endl; continue; }
                        CDMC_RenderOneColorToFB(fb, g, levels, hSize, vSize,
                                                pickIdx(col), pickRule(col));
                        auto t1 = std::chrono::steady_clock::now();
                        long us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
                        std::cout << "OK " << col << " " << g
                                  << " (" << us / 1000.0 << " ms)" << std::endl;
                    } else {
                        std::cout << "ERR color" << std::endl;
                    }
                }
                if (ttyfd >= 0) { ioctl(ttyfd, KDSETMODE, KD_TEXT); ::close(ttyfd); }
            } else {
                if (oriMode) {                       // [TAG:ORI] 第一次拍攝: 純色, 不內插
                    if (gOR == 0 && gOG == 0 && gOB == 0)
                        std::cerr << "[WARN] --ori 三通道皆 0,畫面為全黑\n";

                    auto t0 = std::chrono::steady_clock::now();
                    CDMC_RenderOriToFB(fb, gOR, gOG, gOB, hSize, vSize, R_Index);
                    auto t1 = std::chrono::steady_clock::now();
                    long us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
                    std::cout << "[FB] shown ORI r=" << gOR << " g=" << gOG << " b=" << gOB
                              << " in " << us / 1000.0 << " ms\n";

                    if (alsoBmp) {
                        std::vector<uint8_t> bW; int w = 0, h = 0;
                        CDMC_RenderOriSplitted(gOR, gOG, gOB, hSize, vSize, R_Index, bW, w, h);
                        char name[80];
                        std::snprintf(name, sizeof(name), "CDMC_ori_r%03d_g%03d_b%03d.bmp", gOR, gOG, gOB);
                        WriteBMP24((outFolder / name).string(), w, h, bW);
                        std::cout << "[FB] also wrote " << name << "\n";
                    }
                }
                // 單張顯示
                else if (wantWhite) {   // [TAG:WHITE] / [TAG:WHITE-RGB]
                    if (!perChWhite && singleGray <= 0)
                        std::cerr << "[WARN] White 未指定灰階,預設 128\n";

                    auto t0 = std::chrono::steady_clock::now();
                    CDMC_RenderWhiteToFB(fb, gWR, gWG, gWB, levels, hSize, vSize,
                                         R_Index, G_Index, B_Index,
                                         R_Rule,  G_Rule,  B_Rule);
                    auto t1 = std::chrono::steady_clock::now();
                    long us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
                    std::cout << "[FB] shown W r=" << gWR << " g=" << gWG << " b=" << gWB
                              << " in " << us / 1000.0 << " ms\n";

                    if (alsoBmp) {
                        std::vector<uint8_t> bW; int w = 0, h = 0;
                        CDMC_RenderWhiteSplitted(gWR, gWG, gWB, levels, hSize, vSize,
                            R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule, bW, w, h);
                        char name[80];
                        std::snprintf(name, sizeof(name), "Wr%03dg%03db%03d.bmp", gWR, gWG, gWB);
                        WriteBMP24((outFolder / name).string(), w, h, bW);
                        std::cout << "[FB] also wrote " << name << "\n";
                    }
                } else {
                    int g = (singleGray > 0) ? singleGray : 128;
                    if (singleGray <= 0) std::cerr << "[WARN] 未指定 --gray,預設 128\n";

                    char col;
                    if (colorExplicit) {
                        int n = (renderR?1:0)+(renderG?1:0)+(renderB?1:0);
                        if (n != 1) { std::cerr << "[WARN] --fb 請給單一 --color R/G/B/W,改用 R\n"; col = 'R'; }
                        else col = renderR ? 'R' : (renderG ? 'G' : 'B');
                    } else {
                        std::cerr << "[WARN] 未指定 --color,預設 R\n"; col = 'R';
                    }

                    auto t0 = std::chrono::steady_clock::now();
                    CDMC_RenderOneColorToFB(fb, g, levels, hSize, vSize,
                                            pickIdx(col), pickRule(col));
                    auto t1 = std::chrono::steady_clock::now();
                    long us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
                    std::cout << "[FB] shown " << col << " gray=" << g
                              << " in " << us / 1000.0 << " ms\n";

                    if (alsoBmp) {
                        std::vector<uint8_t> bR, bG, bB; int w = 0, h = 0;
                        CDMC_RenderOneGraySplitted(g, levels, hSize, vSize,
                            R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule,
                            bR, bG, bB, w, h);
                        const std::vector<uint8_t>& src = (col=='R')?bR:(col=='G')?bG:bB;
                        char name[64];
                         std::snprintf(name, sizeof(name), "%c%03d.bmp", col, g);
                        WriteBMP24((outFolder / name).string(), w, h, src);
                        std::cout << "[FB] also wrote " << name << "\n";
                    }
                }
                // 注意: 單張模式 --vt 時刻意「不」還原 KD_TEXT,讓畫面留在螢幕上。
                if (ttyfd >= 0) ::close(ttyfd);
            }

            // munmap/close 不會清掉畫面內容,影像會留在螢幕上
            fb.Close();
            return 0;
        }

        // ============================================================
        // --- 4. 渲染 BMP ---
        // ============================================================
        
        // [TAG:ORI] 第一次拍攝: 純色, 不內插 => 直接輸出一張 BMP
        if (oriMode) {
            std::vector<uint8_t> bufW; int w = 0, h = 0;
            CDMC_RenderOriSplitted(gOR, gOG, gOB, hSize, vSize, R_Index, bufW, w, h);
            char name[80];
            std::snprintf(name, sizeof(name), "CDMC_ori_r%03d_g%03d_b%03d.bmp", gOR, gOG, gOB);
            WriteBMP24((outFolder / name).string(), w, h, bufW);
            std::cout << "[Done] ORI BMP: " << (outFolder / name).string()
                      << " (" << w << " x " << h << ")\n";
            return 0;
        }

        // [TAG:WHITE-RGB] White + 三色各自灰階 => 只輸出一張合併 BMP
        if (wantWhite && perChWhite) {
            std::vector<uint8_t> bufW; int w = 0, h = 0;
            CDMC_RenderWhiteSplitted(gWR, gWG, gWB, levels, hSize, vSize,
                R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule, bufW, w, h);
            char name[80];
            std::snprintf(name, sizeof(name), "CDMC_render_W_r%03d_g%03d_b%03d.bmp", gWR, gWG, gWB);
            WriteBMP24((outFolder / name).string(), w, h, bufW);
            std::cout << "[Done] White(per-channel) BMP: " << (outFolder / name).string()
                      << " (" << w << " x " << h << ")\n";
            return 0;
        }

        // 其餘 (單色 R/G/B、或 White 同灰階掃描) 走灰階列表
        std::vector<int> grayLevels;
        if (singleGray > 0) grayLevels = { singleGray };
        else                grayLevels = { 24, 32, 64, 96, 128, 192, 224 };

        std::cout << "----------------- Render -----------------\n"
                  << "[Levels] ";
        for (int i = 0; i < 7; i++) std::cout << levels[i] << (i < 6 ? "," : "\n");
        std::cout << "[Block ] " << hSize << " x " << vSize << "\n";
        std::cout << "[Color ] "
                  << (renderR ? "R " : "") << (renderG ? "G " : "") << (renderB ? "B " : "")
                  << (wantWhite ? "W " : "")                                  // [TAG:WHITE]
                  << "\n[Grays ] ";
        for (size_t i = 0; i < grayLevels.size(); ++i)
            std::cout << grayLevels[i] << (i + 1 < grayLevels.size() ? "," : "\n");

        auto t0 = std::chrono::steady_clock::now();

        for (int gl : grayLevels)
        {
            std::cout << "[Render] gray = " << gl << " ... " << std::flush;

            char name[64];

            // [TAG:WHITE] 白畫面 (同灰階) BMP
            if (wantWhite) {
                std::vector<uint8_t> bufW; int w = 0, h = 0;
                CDMC_RenderWhiteSplitted(gl, gl, gl, levels, hSize, vSize,
                    R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule, bufW, w, h);
                std::snprintf(name, sizeof(name), "W%03d.bmp", gl);
                WriteBMP24((outFolder / name).string(), w, h, bufW);
                std::cout << "done W (" << w << " x " << h << ")\n";
                continue;
            }

            std::vector<uint8_t> bufR, bufG, bufB;
            int w = 0, h = 0;

            CDMC_RenderOneGraySplitted(
                gl, levels, hSize, vSize,
                R_Index, G_Index, B_Index,
                R_Rule,  G_Rule,  B_Rule,
                bufR, bufG, bufB, w, h);

            if (renderR) {
                std::snprintf(name, sizeof(name), "R%03d.bmp", gl);
                WriteBMP24((outFolder / name).string(), w, h, bufR);
            }
            if (renderG) {
                std::snprintf(name, sizeof(name), "G%03d.bmp", gl);
                WriteBMP24((outFolder / name).string(), w, h, bufG);
            }
            if (renderB) {
                std::snprintf(name, sizeof(name), "B%03d.bmp", gl);
                WriteBMP24((outFolder / name).string(), w, h, bufB);
            }

            std::cout << "done (" << w << " x " << h << ")\n";
        }

        auto t1 = std::chrono::steady_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

        std::cout << "\n[Done] Total render: " << ms << " ms\n"
                  << "[Out ] " << outFolder.string() << "\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "[ERROR] " << ex.what() << "\n";
        return 2;
    }
}