// cdmc_bin_to_bmp.cpp
//
// 編譯:
//   g++ -O3 -std=c++17 -fopenmp cdmc_bin_to_bmp.cpp -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. -o cdmc_bin_to_bmp
//
//   若只需要 BMP / 純顯示功能 (不接 FT4222), 可免掉 ft4222 相依:
//   g++ -O3 -std=c++17 -fopenmp -DNO_FLASH cdmc_bin_to_bmp.cpp -lpthread -o cdmc_bin_to_bmp
//
// 輸出 BMP:
//   ./cdmc_bin_to_bmp test.bin ./out --color all              21 張補償圖
//   ./cdmc_bin_to_bmp test.bin ./out --color B --gray 192     單張
//   ./cdmc_bin_to_bmp test.bin ./out --color W --gray 224     白畫面 (線性光合成)
//   ./cdmc_bin_to_bmp test.bin ./out --in auo.bmp             任意影像逐像素補償
//   ./cdmc_bin_to_bmp test.bin ./out --ori -r 24 -g 24 -b 24  純色不補償 (校正前基準)
//
// 直接顯示到螢幕 (framebuffer):
//   ./cdmc_bin_to_bmp test.bin --fb --color R --gray 224
//   ./cdmc_bin_to_bmp test.bin --fb --in ./test/auo.bmp
//
// 純顯示 BMP (不做色補, 不需要 bin / flash):
//   ./cdmc_bin_to_bmp --fb --show ./pics/logo.bmp
//   ./cdmc_bin_to_bmp --fb --dir ./pics --show logo.bmp
//   ./cdmc_bin_to_bmp --fb --dir ./pics --delay 3000          整個資料夾輪播

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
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
#include <thread>
#include <vector>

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

// ===================== 規格常數 =====================
static constexpr int INDEX_BITS_PER_VALUE = 14;
static constexpr int RULE_ROWS            = 16384;
static constexpr int RULE_COLS            = 21;     // 7 levels x 3 channels
static constexpr int DEFAULT_INDEX_ROWS   = 660;
static constexpr int DEFAULT_INDEX_COLS   = 1036;

static constexpr int HARDCODED_HSIZE     = 1;
static constexpr int HARDCODED_VSIZE     = 1;
static constexpr int HARDCODED_LEVELS[7] = { 24, 32, 64, 96, 128, 192, 224 };

#ifndef NO_FLASH
#define CMD_QUAD_READ_6B 0x6B       // 1-1-4: cmd(1) + addr(3) + dummy(1)
#define CHUNK_SIZE       32768
#endif
#define CHECKSUM_BYTES   4          // flash 尾端 32-bit checksum

// ===================== IntTable =====================
struct IntTable {
    int rows = 0, cols = 0;
    std::vector<int> data;

    void Init(int r, int c) {
        rows = r; cols = c;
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
        const std::size_t bits = static_cast<std::size_t>(indexRows) *
                                 static_cast<std::size_t>(indexCols) *
                                 static_cast<std::size_t>(INDEX_BITS_PER_VALUE);
        return (bits + 7) / 8;
    }
    std::size_t RuleBytesPerColor() const {
        return static_cast<std::size_t>(ruleRows) * static_cast<std::size_t>(ruleCols);
    }
    std::size_t TotalBytes() const {
        return 3 * IndexBytesPerColor() + 3 * RuleBytesPerColor();
    }
};

// ===================== BIN 解析 =====================
static int ReadBitsMsbFirst(const uint8_t* data, std::size_t totalBits,
                            std::size_t bitOffset, int width) {
    int value = 0;
    for (int i = 0; i < width; ++i) {
        const std::size_t pos = bitOffset + i;
        if (pos >= totalBits) { value = (value << 1); continue; }
        const std::size_t bytePos = pos >> 3;
        const int bitInByte = 7 - static_cast<int>(pos & 0x07);
        const int bit = (data[bytePos] >> bitInByte) & 0x01;
        value = (value << 1) | bit;
    }
    return value;
}

static bool Unpack14bitTable(const uint8_t* data, std::size_t dataBytes,
                             int rows, int cols, IntTable& out) {
    const std::size_t totalBits = static_cast<std::size_t>(rows) *
                                  static_cast<std::size_t>(cols) *
                                  static_cast<std::size_t>(INDEX_BITS_PER_VALUE);
    const std::size_t needed = (totalBits + 7) / 8;
    if (dataBytes < needed) {
        std::cerr << "[ERROR] 14-bit unpack: have " << dataBytes
                  << " bytes, need " << needed << "\n";
        return false;
    }
    const std::size_t availBits = dataBytes * 8u;
    out.Init(rows, cols);
    std::size_t bitPos = 0;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            out.set(r, c, ReadBitsMsbFirst(data, availBits, bitPos, INDEX_BITS_PER_VALUE));
            bitPos += INDEX_BITS_PER_VALUE;
        }
    return true;
}

static bool Unpack8bitTable(const uint8_t* data, std::size_t dataBytes,
                            int rows, int cols, IntTable& out) {
    const std::size_t needed = static_cast<std::size_t>(rows) * static_cast<std::size_t>(cols);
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
        std::cerr << "[ERROR] Cannot write: " << filePath.string() << "\n";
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

// ===================== Flash 讀取 (QSPI 1-1-4) =====================
#ifndef NO_FLASH
static bool ReadFlashViaFt4222(std::vector<uint8_t>& outBuf,
                               std::size_t readBytes,
                               uint32_t startAddr,
                               std::size_t flashSize,
                               uint32_t& outChecksum) {
    FT_HANDLE ftHandle = nullptr;
    uint32 szTransferred = 0;
    FT4222_STATUS status;

    if (readBytes == 0 || startAddr + readBytes > flashSize) {
        std::cerr << "[ERROR] Invalid flash read range: start=0x"
                  << std::hex << startAddr << ", len=0x" << readBytes
                  << std::dec << "\n";
        return false;
    }
    if (FT_Open(0, &ftHandle) != FT_OK) {
        std::cerr << "[ERROR] Cannot open FT4222 device.\n";
        return false;
    }

    status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_QUAD, CLK_DIV_4,
                                   CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        std::cerr << "[ERROR] SPI init failed, status=" << status << "\n";
        FT_Close(ftHandle);
        return false;
    }
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);

    std::cout << "--- Reading Flash via QSPI 1-1-4 (CMD 0x6B) ---\n";
    std::printf("Start addr : 0x%06X\n", startAddr);
    std::printf("Read bytes : %zu (data)\n", readBytes);
    std::printf("Flash size : %zu\n", flashSize);

    outBuf.resize(readBytes);
    outChecksum = 0;
    uint32_t checksumRD = 0;

    const auto t0 = std::chrono::steady_clock::now();
    bool ok = true;
    uint8_t write_buf[5];

    // 只有從頭讀滿資料區時才驗證尾端 checksum
    const bool verifyChecksum =
        (startAddr == 0 && readBytes == flashSize - CHECKSUM_BYTES);
    const std::size_t totalRead = verifyChecksum ? readBytes + CHECKSUM_BYTES : readBytes;

    std::vector<uint8_t> tmp;
    for (std::size_t off = 0; off < totalRead; off += CHUNK_SIZE) {
        const std::size_t chunk = std::min<std::size_t>(CHUNK_SIZE, totalRead - off);
        const uint32_t addr = startAddr + static_cast<uint32_t>(off);
        const bool finalFlag = verifyChecksum && (off + chunk >= totalRead);

        write_buf[0] = CMD_QUAD_READ_6B;
        write_buf[1] = static_cast<uint8_t>((addr >> 16) & 0xFF);
        write_buf[2] = static_cast<uint8_t>((addr >> 8)  & 0xFF);
        write_buf[3] = static_cast<uint8_t>( addr        & 0xFF);
        write_buf[4] = 0x00;

        tmp.resize(chunk);
        status = FT4222_SPIMaster_MultiReadWrite(
            ftHandle, tmp.data(), write_buf, 5, 0,
            static_cast<uint16>(chunk), &szTransferred);

        if (status != FT4222_OK) {
            std::cerr << "\n[ERROR] Read failed at 0x" << std::hex << addr
                      << std::dec << ", code=" << status << "\n";
            ok = false; break;
        }

        for (uint32 i = 0; i < szTransferred; ++i) {
            const std::size_t globalPos = off + i;
            if (globalPos < readBytes) {
                outBuf[globalPos] = tmp[i];
                outChecksum += tmp[i];
            } else if (finalFlag) {
                const std::size_t ckIdx = globalPos - readBytes;
                checksumRD |= static_cast<uint32_t>(tmp[i]) << (8 * (3 - ckIdx));
            }
        }

        if ((off & 0x7FFFF) == 0) {
            std::printf("\rReading: %.1f%% [0x%06X]",
                        static_cast<float>(off) / totalRead * 100.0f, addr);
            std::fflush(stdout);
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double sec = std::chrono::duration<double>(t1 - t0).count();

    std::cout << "\n\n--- Flash Read Result ---\n";
    if (ok) {
        std::printf("File size  : %zu bytes\n", readBytes);
        std::printf("Total time : %.3f sec\n", sec);
        std::printf("Avg speed  : %.2f KB/s\n", (readBytes / 1024.0) / sec);
        std::printf("Checksum   : 0x%08X\n", outChecksum);
        if (verifyChecksum) {
            std::printf("Checksum_RD: 0x%08X\n", checksumRD);
            if (outChecksum != checksumRD)
                std::cerr << "[WARN] Checksum mismatch! 資料可能有誤。\n";
            else
                std::cout << "Checksum   : OK (match)\n";
        }
    }
    std::cout << "-------------------------\n";

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return ok;
}
#endif

// ===================== Rule 內插 =====================
inline float CDMC_RuleAt(const IntTable& rule, int cluster, int lvIdx, int ch) {
    if (cluster < 0 || cluster >= rule.rows) return 0.0f;
    if (lvIdx < 0 || lvIdx >= 7)             return 0.0f;
    const int col = lvIdx * 3 + ch;
    if (col < 0 || col >= rule.cols)         return 0.0f;
    return static_cast<float>(rule.at(cluster, col));
}

static float CDMC_RuleInterp10Seg(const IntTable& rule, int cluster, int gray,
                                  const int* levels, int ch) {
    const int n = 7;
    if (gray < 0 || gray > 255) return 0.0f;

    if (gray < levels[0]) {
        const float r1 = CDMC_RuleAt(rule, cluster, 0, ch);
        return r1 * static_cast<float>(gray) / static_cast<float>(levels[0]);
    }
    if (gray > levels[n - 1]) {
        const float rN1 = CDMC_RuleAt(rule, cluster, n - 2, ch);
        const float rN  = CDMC_RuleAt(rule, cluster, n - 1, ch);
        const int span  = levels[n - 1] - levels[n - 2];
        const float slope = (span == 0) ? 0.0f : (rN - rN1) / static_cast<float>(span);
        return rN + slope * static_cast<float>(gray - levels[n - 1]);
    }
    for (int i = 0; i < n - 1; ++i) {
        if (gray >= levels[i] && gray <= levels[i + 1]) {
            const float vLo = CDMC_RuleAt(rule, cluster, i,     ch);
            const float vHi = CDMC_RuleAt(rule, cluster, i + 1, ch);
            const int span  = levels[i + 1] - levels[i];
            if (span == 0) return vLo;
            const float t = static_cast<float>(gray - levels[i]) / static_cast<float>(span);
            return vLo + (vHi - vLo) * t;
        }
    }
    return 0.0f;
}

// Index 表的固定屬性 (與灰階無關, 全程只需算一次)
struct IndexMeta {
    int maxId = 0;
    std::vector<uint8_t> used;
};

static IndexMeta BuildIndexMeta(const IntTable& idx, int ruleRows) {
    IndexMeta m;
    int maxId = 0;
    for (std::size_t i = 0; i < idx.data.size(); ++i)
        if (idx.data[i] > maxId) maxId = idx.data[i];
    if (maxId >= ruleRows) maxId = ruleRows - 1;
    m.maxId = maxId;
    m.used.assign(static_cast<std::size_t>(maxId) + 1, 0);
    for (std::size_t i = 0; i < idx.data.size(); ++i) {
        const int v = idx.data[i];
        if (v >= 0 && v <= maxId) m.used[v] = 1;
    }
    return m;
}

struct ContribCache {
    std::vector<std::array<float, 3>> data;
    int maxId = 0;
};

static ContribCache BuildContribCache(const IntTable& rule, const IndexMeta& meta,
                                      int gray, const int* levels) {
    ContribCache cache;
    cache.maxId = meta.maxId;
    cache.data.assign(static_cast<std::size_t>(meta.maxId) + 1, { 0.0f, 0.0f, 0.0f });
    for (int c = 0; c <= meta.maxId; ++c) {
        if (c >= static_cast<int>(meta.used.size()) || !meta.used[c]) continue;
        cache.data[c][0] = CDMC_RuleInterp10Seg(rule, c, gray, levels, 0);
        cache.data[c][1] = CDMC_RuleInterp10Seg(rule, c, gray, levels, 1);
        cache.data[c][2] = CDMC_RuleInterp10Seg(rule, c, gray, levels, 2);
    }
    return cache;
}

inline int CDMC_Clamp8(int v) { return (v < 0) ? 0 : ((v > 255) ? 255 : v); }

inline float CDMC_GetContrib(const ContribCache& c, int id, int ch) {
    if (id < 0 || id > c.maxId) return 0.0f;
    return c.data[id][ch];
}

// ===================== Blend LUT (輸入 0..255 只有 256 種) =====================
struct Blend {
    int   a = 0, b = 0;
    float t = 0.0f;
    bool  fromZero = false;
};

static Blend PickBlend(int gray, const int* lv) {
    Blend bl;
    if (gray <= 0) {
        bl.a = bl.b = 0; bl.t = 0.0f; bl.fromZero = true;
    } else if (gray < lv[0]) {
        bl.a = bl.b = 0; bl.t = float(gray) / float(lv[0]); bl.fromZero = true;
    } else {
        bl.a = 5; bl.b = 6;                    // gray > lv[6]: 外插
        for (int i = 0; i < 6; ++i)
            if (gray <= lv[i + 1]) { bl.a = i; bl.b = i + 1; break; }
        bl.t = float(gray - lv[bl.a]) / float(lv[bl.b] - lv[bl.a]);
    }
    return bl;
}

static Blend g_blend[256];
static void InitBlendLut(const int* lv) {
    for (int i = 0; i < 256; ++i) g_blend[i] = PickBlend(i, lv);
}

// rule 表直查 + lerp。GL 點上直接取值, 不做算術。
inline float RuleMix(const IntTable& rule, int cluster, int d, const Blend& bl) {
    if (cluster < 0 || cluster >= rule.rows) return 0.0f;
    const int* row = rule.data.data() + static_cast<std::size_t>(cluster) * rule.cols;
    const float va = static_cast<float>(row[bl.a * 3 + d]);
    if (bl.fromZero)  return va * bl.t;
    if (bl.t == 0.0f) return va;
    const float vb = static_cast<float>(row[bl.b * 3 + d]);
    if (bl.t == 1.0f) return vb;
    return va + (vb - va) * bl.t;
}

// float -> 8bit, 截斷 (與上游 BMP 產生方式一致)
inline uint8_t Q8(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(static_cast<int>(v));
}

// ===================== Gamma (線性光合成) =====================
// 驅動碼經 gamma 曲線才變成亮度。光可以相加, 碼不行。
// 直接把三個來源的碼相加會高估 25~35%。
static float CDMC_GAMMA = 2.2f;

struct CDMC_GammaLut {
    static constexpr int   N    = 8192;
    static constexpr float VMAX = 1024.0f;
    std::vector<float> fwd;
    float g = 2.2f, inv = 1.0f / 2.2f;

    void Init(float gamma) {
        g = gamma; inv = 1.0f / gamma;
        fwd.resize(N + 1);
        for (int i = 0; i <= N; ++i)
            fwd[i] = std::pow((VMAX * i / N) / 255.0f, g);
    }
    inline float Fwd(float v) const {            // 驅動碼 -> 線性光
        if (v <= 0.0f) return 0.0f;
        if (v >= VMAX) return std::pow(v / 255.0f, g);
        const float x = v * (N / VMAX);
        const int   i = static_cast<int>(x);
        return fwd[i] + (fwd[i + 1] - fwd[i]) * (x - i);
    }
    inline float Inv(float L) const {            // 線性光 -> 驅動碼
        return (L <= 0.0f) ? 0.0f : 255.0f * std::pow(L, inv);
    }
};

static CDMC_GammaLut g_gamma;

// 只有一個來源非零時直接取值 (γ⁻¹(γ(x)) = x), 保證純色路徑逐 byte 精確
inline float CDMC_LinearAdd3(float a, float b, float c) {
    int nz = 0; float only = 0.0f;
    if (a > 0.0f) { ++nz; only = a; }
    if (b > 0.0f) { ++nz; only = b; }
    if (c > 0.0f) { ++nz; only = c; }
    if (nz <= 1) return only;
    return g_gamma.Inv(g_gamma.Fwd(a) + g_gamma.Fwd(b) + g_gamma.Fwd(c));
}

// ===================== Framebuffer =====================
struct Framebuffer {
    int fd = -1;
    uint8_t* mem = nullptr;
    std::size_t memlen = 0;
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    int sw = 0, sh = 0, bpp = 0;
    uint32_t stride = 0;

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
        sw = var.xres; sh = var.yres;
        bpp = var.bits_per_pixel / 8;
        stride = fix.line_length;
        memlen = static_cast<std::size_t>(stride) * var.yres_virtual;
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
        if (var.red.length < 8 || var.green.length < 8 || var.blue.length < 8)
            std::cerr << "[WARN] 每通道不足 8 bit, 補償的細微差異會在此被截掉\n";
        return true;
    }

    inline uint32_t Pack(uint8_t r, uint8_t g, uint8_t b) const {
        const uint32_t R = (var.red.length   >= 8) ? r : (r >> (8 - var.red.length));
        const uint32_t G = (var.green.length >= 8) ? g : (g >> (8 - var.green.length));
        const uint32_t B = (var.blue.length  >= 8) ? b : (b >> (8 - var.blue.length));
        return (R << var.red.offset) | (G << var.green.offset) | (B << var.blue.offset);
    }

    // BGR top-down buffer -> 螢幕置中
    void Blit(const std::vector<uint8_t>& bgr, int w, int h) {
        if (!mem || w <= 0 || h <= 0) return;
        const int offX = (sw > w) ? (sw - w) / 2 : 0;
        const int offY = (sh > h) ? (sh - h) / 2 : 0;
        const int cw = std::min(w, sw - offX);
        const int ch = std::min(h, sh - offY);
        if (cw <= 0 || ch <= 0) return;
#ifdef _OPENMP
#pragma omp parallel for
#endif
        for (int y = 0; y < ch; ++y) {
            const uint8_t* s = bgr.data() + static_cast<std::size_t>(y) * w * 3;
            uint8_t* d = mem + static_cast<std::size_t>(offY + y) * stride
                             + static_cast<std::size_t>(offX) * bpp;
            for (int x = 0; x < cw; ++x, s += 3, d += bpp) {
                const uint32_t px = Pack(s[2], s[1], s[0]);
                if      (bpp == 4) *reinterpret_cast<uint32_t*>(d) = px;
                else if (bpp == 2) *reinterpret_cast<uint16_t*>(d) = static_cast<uint16_t>(px);
                else if (bpp == 3) { d[0]=(uint8_t)px; d[1]=(uint8_t)(px>>8); d[2]=(uint8_t)(px>>16); }
                else               *d = static_cast<uint8_t>(px);
            }
        }
    }

    void Clear(uint32_t packed = 0) {
        if (!mem) return;
        if (bpp == 4) {
            uint32_t* p = reinterpret_cast<uint32_t*>(mem);
            std::fill(p, p + memlen / 4, packed);
        } else {
            std::memset(mem, 0, memlen);
        }
    }

    void Close() {
        if (mem) { munmap(mem, memlen); mem = nullptr; }
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
};

// ===================== BMP 寫出 =====================
#pragma pack(push, 1)
struct BMPFileHeader {
    uint16_t bfType{ 0x4D42 };
    uint32_t bfSize{ 0 };
    uint16_t bfReserved1{ 0 }, bfReserved2{ 0 };
    uint32_t bfOffBits{ 54 };
};
struct BMPInfoHeader {
    uint32_t biSize{ 40 };
    int32_t  biWidth{ 0 }, biHeight{ 0 };
    uint16_t biPlanes{ 1 }, biBitCount{ 24 };
    uint32_t biCompression{ 0 }, biSizeImage{ 0 };
    int32_t  biXPelsPerMeter{ 2835 }, biYPelsPerMeter{ 2835 };
    uint32_t biClrUsed{ 0 }, biClrImportant{ 0 };
};
#pragma pack(pop)

// bgrTopDown: row 0 = 影像最上排。BMP 以 bottom-up 儲存, 故倒著寫。
static bool WriteBMP24(const fs::path& path, int width, int height,
                       const std::vector<uint8_t>& bgrTopDown) {
    const int rowSize = ((width * 3 + 3) / 4) * 4;
    const int padding = rowSize - width * 3;

    BMPFileHeader fh; BMPInfoHeader ih;
    ih.biWidth  = width;
    ih.biHeight = height;
    ih.biSizeImage = static_cast<uint32_t>(rowSize) * static_cast<uint32_t>(height);
    fh.bfSize = 54 + ih.biSizeImage;

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) { std::cerr << "[ERROR] cannot write " << path.string() << "\n"; return false; }
    ofs.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    ofs.write(reinterpret_cast<const char*>(&ih), sizeof(ih));

    const uint8_t pad[3] = { 0, 0, 0 };
    for (int y = height - 1; y >= 0; --y) {
        ofs.write(reinterpret_cast<const char*>(
                      &bgrTopDown[static_cast<std::size_t>(y) * width * 3]),
                  static_cast<std::streamsize>(width) * 3);
        if (padding) ofs.write(reinterpret_cast<const char*>(pad), padding);
    }
    return static_cast<bool>(ofs);
}

// ===================== BMP 讀取 =====================
#pragma pack(push, 1)
struct DibCore {
    int32_t  width, height;
    uint16_t planes, bitCount;
    uint32_t compression, sizeImage;
    int32_t  xppm, yppm;
    uint32_t clrUsed, clrImportant;
};
#pragma pack(pop)

struct InImage {
    int w = 0, h = 0;
    std::vector<uint8_t> bgr;      // top-down, 3 bytes/pixel
};

static bool ReadBMP(const fs::path& path, InImage& img) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) { std::cerr << "[ERROR] cannot open " << path.string() << "\n"; return false; }

    BMPFileHeader fh{};
    ifs.read(reinterpret_cast<char*>(&fh), sizeof(fh));
    if (!ifs || fh.bfType != 0x4D42) { std::cerr << "[ERROR] not a BMP file\n"; return false; }

    uint32_t dibSize = 0;
    ifs.read(reinterpret_cast<char*>(&dibSize), 4);
    if (!ifs || dibSize < 40) { std::cerr << "[ERROR] unsupported DIB header\n"; return false; }

    DibCore ih{};
    ifs.read(reinterpret_cast<char*>(&ih), sizeof(ih));
    if (!ifs) { std::cerr << "[ERROR] truncated DIB header\n"; return false; }
    if (ih.bitCount != 24 && ih.bitCount != 32) {
        std::cerr << "[ERROR] 只支援 24/32 bpp, 此檔為 " << ih.bitCount << " bpp\n";
        return false;
    }
    if (ih.compression != 0 && ih.compression != 3) {
        std::cerr << "[ERROR] 不支援壓縮格式 (compression=" << ih.compression << ")\n";
        return false;
    }
    if (ih.compression == 3)
        std::cerr << "[WARN] BI_BITFIELDS, 假設位序為 BGRA\n";

    const bool topDown = (ih.height < 0);
    img.w = ih.width;
    img.h = topDown ? -ih.height : ih.height;
    if (img.w <= 0 || img.h <= 0) { std::cerr << "[ERROR] bad dimensions\n"; return false; }

    const int bpp = ih.bitCount / 8;
    const std::size_t stride = ((static_cast<std::size_t>(img.w) * bpp + 3) / 4) * 4;
    img.bgr.assign(static_cast<std::size_t>(img.w) * img.h * 3, 0);
    std::vector<uint8_t> row(stride);

    ifs.seekg(fh.bfOffBits, std::ios::beg);
    if (!ifs) { std::cerr << "[ERROR] bad bfOffBits\n"; return false; }

    for (int i = 0; i < img.h; ++i) {
        if (!ifs.read(reinterpret_cast<char*>(row.data()),
                      static_cast<std::streamsize>(stride))) {
            std::cerr << "[ERROR] 像素資料不足 (row " << i << ")\n"; return false;
        }
        const int y = topDown ? i : (img.h - 1 - i);
        uint8_t* dst = img.bgr.data() + static_cast<std::size_t>(y) * img.w * 3;
        const uint8_t* s = row.data();
        for (int x = 0; x < img.w; ++x, dst += 3, s += bpp) {
            dst[0] = s[0]; dst[1] = s[1]; dst[2] = s[2];
        }
    }
    std::printf("[IN] %s  %dx%d  %ubpp  %s\n", path.filename().string().c_str(),
                img.w, img.h, ih.bitCount, topDown ? "top-down" : "bottom-up");
    return true;
}

// ===================== 純顯示 (不做任何色補) =====================
// 收集播放清單: 給檔案 -> 1 張; 給資料夾 -> 依檔名排序的所有 *.bmp
static bool BuildPlaylist(const fs::path& p, std::vector<fs::path>& out) {
    out.clear();
    std::error_code ec;

    if (fs::is_directory(p, ec)) {
        fs::directory_iterator it(p, ec);
        if (ec) {
            std::cerr << "[ERROR] 無法讀取資料夾: " << p.string()
                      << " (" << ec.message() << ")\n";
            return false;
        }
        for (const auto& de : it) {
            std::error_code e2;
            if (!de.is_regular_file(e2) || e2) continue;
            std::string ext = de.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (ext == ".bmp") out.push_back(de.path());
        }
        std::sort(out.begin(), out.end());
        if (out.empty()) {
            std::cerr << "[ERROR] 資料夾內找不到 .bmp: " << p.string() << "\n";
            return false;
        }
        std::printf("[SHOW] playlist: %zu 張  <- %s\n", out.size(), p.string().c_str());
        return true;
    }

    if (fs::exists(p, ec)) { out.push_back(p); return true; }

    std::cerr << "[ERROR] 找不到路徑: " << p.string() << "\n";
    return false;
}

// 最近鄰縮放 (top-down BGR)。純顯示刻意不做內插, 避免改動量測用的灰階值。
static void ScaleNearestBGR(const std::vector<uint8_t>& src, int sw, int sh,
                            std::vector<uint8_t>& dst, int dw, int dh) {
    dst.assign(static_cast<std::size_t>(dw) * dh * 3, 0);
    for (int y = 0; y < dh; ++y) {
        const int sy = static_cast<int>(static_cast<int64_t>(y) * sh / dh);
        const uint8_t* s = src.data() + static_cast<std::size_t>(sy) * sw * 3;
        uint8_t* d = dst.data() + static_cast<std::size_t>(y) * dw * 3;
        for (int x = 0; x < dw; ++x, d += 3) {
            const uint8_t* p = s + static_cast<std::size_t>(
                static_cast<int64_t>(x) * sw / dw) * 3;
            d[0] = p[0]; d[1] = p[1]; d[2] = p[2];
        }
    }
}

// --fit: 只縮小, 不放大。小於螢幕時交給 Blit 置中即可。
static void FitToScreen(std::vector<uint8_t>& buf, int& w, int& h, int sw, int sh) {
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    const double s = std::min(static_cast<double>(sw) / w, static_cast<double>(sh) / h);
    if (s >= 1.0) return;
    const int nw = std::max(1, static_cast<int>(w * s));
    const int nh = std::max(1, static_cast<int>(h * s));
    std::vector<uint8_t> tmp;
    ScaleNearestBGR(buf, w, h, tmp, nw, nh);
    buf.swap(tmp);
    std::printf("[SHOW] fit %dx%d -> %dx%d (nearest)\n", w, h, nw, nh);
    w = nw; h = nh;
}

// ===================== 渲染到 BGR buffer =====================
struct ApplyStat {
    std::size_t over = 0, hiIn = 0;
    bool ok = false;
};

// 單色補償圖: 單一來源, 不經 gamma
static void RenderColorToBGR(int gray, const int* levels, int hSize, int vSize,
                             const IntTable& idx, const IntTable& rule,
                             const IndexMeta& meta,
                             std::vector<uint8_t>& out, int& outW, int& outH) {
    const ContribCache cc = BuildContribCache(rule, meta, gray, levels);
    const int idxRows = idx.rows, idxCols = idx.cols;
    const int W = idxCols * hSize, H = idxRows * vSize;
    outW = W; outH = H;
    out.assign(static_cast<std::size_t>(W) * H * 3, 0);

#ifdef _OPENMP
#pragma omp parallel for
#endif
    for (int by = 0; by < idxRows; ++by) {
        const int y0 = by * vSize, y1 = std::min(y0 + vSize, H);
        for (int bx = 0; bx < idxCols; ++bx) {
            const int c = idx.at(by, bx);
            const uint8_t r = Q8(CDMC_GetContrib(cc, c, 0));
            const uint8_t g = Q8(CDMC_GetContrib(cc, c, 1));
            const uint8_t b = Q8(CDMC_GetContrib(cc, c, 2));
            const int x0 = bx * hSize, x1 = std::min(x0 + hSize, W);
            for (int y = y0; y < y1; ++y) {
                std::size_t o = (static_cast<std::size_t>(y) * W + x0) * 3;
                for (int x = x0; x < x1; ++x) {
                    out[o+0] = b; out[o+1] = g; out[o+2] = r; o += 3;
                }
            }
        }
    }
}

// 均勻目標色 (W / 任意純色): 三來源在線性光空間相加。
// 灰階固定, 所以沿用 cluster 層級的 ContribCache, 比逐 pixel 內插快得多。
static ApplyStat RenderUniformToBGR(int tr, int tg, int tb,
                                    const int* levels, int hSize, int vSize,
                                    const IntTable& RI, const IntTable& GI, const IntTable& BI,
                                    const IntTable& RRl, const IntTable& GRl, const IntTable& BRl,
                                    const IndexMeta& mR, const IndexMeta& mG, const IndexMeta& mB,
                                    std::vector<uint8_t>& out, int& outW, int& outH) {
    const ContribCache cR = BuildContribCache(RRl, mR, tr, levels);
    const ContribCache cG = BuildContribCache(GRl, mG, tg, levels);
    const ContribCache cB = BuildContribCache(BRl, mB, tb, levels);

    const int idxRows = RI.rows, idxCols = RI.cols;
    const int W = idxCols * hSize, H = idxRows * vSize;
    outW = W; outH = H;
    out.assign(static_cast<std::size_t>(W) * H * 3, 0);

    const int topLv = levels[6];
    const std::size_t npix = static_cast<std::size_t>(idxRows) * idxCols;
    std::size_t over = 0;

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over)
#endif
    for (int by = 0; by < idxRows; ++by) {
        const int y0 = by * vSize, y1 = std::min(y0 + vSize, H);
        for (int bx = 0; bx < idxCols; ++bx) {
            const int iR = RI.at(by, bx), iG = GI.at(by, bx), iB = BI.at(by, bx);
            float ov[3];
            for (int d = 0; d < 3; ++d)
                ov[d] = CDMC_LinearAdd3(CDMC_GetContrib(cR, iR, d),
                                        CDMC_GetContrib(cG, iG, d),
                                        CDMC_GetContrib(cB, iB, d));
            if (ov[0] > 255.0f || ov[1] > 255.0f || ov[2] > 255.0f) ++over;

            const uint8_t r = Q8(ov[0]), g = Q8(ov[1]), b = Q8(ov[2]);
            const int x0 = bx * hSize, x1 = std::min(x0 + hSize, W);
            for (int y = y0; y < y1; ++y) {
                std::size_t o = (static_cast<std::size_t>(y) * W + x0) * 3;
                for (int x = x0; x < x1; ++x) {
                    out[o+0] = b; out[o+1] = g; out[o+2] = r; o += 3;
                }
            }
        }
    }
    ApplyStat st;
    st.over = over;
    st.hiIn = (tr > topLv || tg > topLv || tb > topLv) ? npix : 0;
    st.ok = true;
    return st;
}

// 任意影像逐像素補償
static ApplyStat ApplyImageToBGR(const InImage& in, const int* levels,
                                 int hSize, int vSize,
                                 const IntTable& RI, const IntTable& GI, const IntTable& BI,
                                 const IntTable& RRl, const IntTable& GRl, const IntTable& BRl,
                                 std::vector<uint8_t>& out, int& outW, int& outH) {
    ApplyStat st;
    const int idxRows = RI.rows, idxCols = RI.cols;
    if (in.w != idxCols || in.h != idxRows) {
        std::cerr << "[ERROR] 尺寸不符: 輸入 " << in.w << "x" << in.h
                  << ", 補償資料 " << idxCols << "x" << idxRows << "\n";
        return st;
    }

    const int W = idxCols * hSize, H = idxRows * vSize;
    outW = W; outH = H;
    out.assign(static_cast<std::size_t>(W) * H * 3, 0);

    const int topLv = levels[6];
    std::size_t over = 0, hiIn = 0;

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,hiIn)
#endif
    for (int by = 0; by < idxRows; ++by) {
        const std::size_t rowBase = static_cast<std::size_t>(by) * idxCols * 3;
        for (int bx = 0; bx < idxCols; ++bx) {
            const std::size_t si = rowBase + static_cast<std::size_t>(bx) * 3;
            const int tb = in.bgr[si + 0];
            const int tg = in.bgr[si + 1];
            const int tr = in.bgr[si + 2];
            if (tr > topLv || tg > topLv || tb > topLv) ++hiIn;

            const Blend& bR = g_blend[tr];
            const Blend& bG = g_blend[tg];
            const Blend& bB = g_blend[tb];
            const int cR = RI.at(by, bx), cG = GI.at(by, bx), cB = BI.at(by, bx);

            float ov[3];
            for (int d = 0; d < 3; ++d)
                ov[d] = CDMC_LinearAdd3(RuleMix(RRl, cR, d, bR),
                                        RuleMix(GRl, cG, d, bG),
                                        RuleMix(BRl, cB, d, bB));
            if (ov[0] > 255.0f || ov[1] > 255.0f || ov[2] > 255.0f) ++over;

            const uint8_t r = Q8(ov[0]), g = Q8(ov[1]), b = Q8(ov[2]);
            const int x0 = bx * hSize, x1 = std::min(x0 + hSize, W);
            const int y0 = by * vSize, y1 = std::min(y0 + vSize, H);
            for (int y = y0; y < y1; ++y) {
                std::size_t o = (static_cast<std::size_t>(y) * W + x0) * 3;
                for (int x = x0; x < x1; ++x) {
                    out[o+0] = b; out[o+1] = g; out[o+2] = r; o += 3;
                }
            }
        }
    }
    st.over = over; st.hiIn = hiIn; st.ok = true;
    return st;
}

// [TAG:ORI] 純色填滿, 不查 rule 不內插 (校正前基準畫面)
static void RenderOriToBGR(int gR, int gG, int gB, int hSize, int vSize,
                           const IntTable& refIndex,
                           std::vector<uint8_t>& out, int& outW, int& outH) {
    const int W = refIndex.cols * hSize, H = refIndex.rows * vSize;
    outW = W; outH = H;
    const uint8_t r = static_cast<uint8_t>(CDMC_Clamp8(gR));
    const uint8_t g = static_cast<uint8_t>(CDMC_Clamp8(gG));
    const uint8_t b = static_cast<uint8_t>(CDMC_Clamp8(gB));
    out.assign(static_cast<std::size_t>(W) * H * 3, 0);
    for (std::size_t i = 0; i + 2 < out.size(); i += 3) {
        out[i+0] = b; out[i+1] = g; out[i+2] = r;
    }
}

// ===================== BIN -> 6 張表 =====================
static bool ParseBinToTables(const std::vector<uint8_t>& raw, const Layout& layout,
                             IntTable& R_Index, IntTable& G_Index, IntTable& B_Index,
                             IntTable& R_Rule,  IntTable& G_Rule,  IntTable& B_Rule,
                             int dumpHexBytes) {
    const std::size_t expected = layout.TotalBytes();
    std::cout << "================ Layout ================\n"
              << "Index size : " << layout.indexRows << " x " << layout.indexCols
              << "  (14-bit packed, " << layout.IndexBytesPerColor() << " bytes/color)\n"
              << "Rule  size : " << layout.ruleRows << " x " << layout.ruleCols
              << "  (8-bit, " << layout.RuleBytesPerColor() << " bytes/color)\n"
              << "Expected   : " << expected   << " bytes\n"
              << "Got        : " << raw.size() << " bytes\n";

    if (raw.size() < expected) {
        std::cerr << "[ERROR] Data too small. Got " << raw.size() << ", need " << expected
                  << ". 請確認 --rows / --cols 是否正確。\n";
        return false;
    }

    if (dumpHexBytes > 0) {
        const int n = std::min<int>(dumpHexBytes, static_cast<int>(raw.size()));
        std::cout << "-- First " << n << " bytes (hex) --\n";
        for (int i = 0; i < n; ++i) {
            std::printf("%02X ", raw[i]);
            if ((i & 0x0F) == 0x0F) std::printf("\n");
        }
        if (n & 0x0F) std::printf("\n");
    }

    std::size_t off = 0;
    const uint8_t* p = raw.data();
    const std::size_t idxBytes  = layout.IndexBytesPerColor();
    const std::size_t ruleBytes = layout.RuleBytesPerColor();

    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, R_Index)) return false;
    off += idxBytes;
    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, G_Index)) return false;
    off += idxBytes;
    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, B_Index)) return false;
    off += idxBytes;
    if (!Unpack8bitTable(p + off, ruleBytes, layout.ruleRows, layout.ruleCols, R_Rule)) return false;
    off += ruleBytes;
    if (!Unpack8bitTable(p + off, ruleBytes, layout.ruleRows, layout.ruleCols, G_Rule)) return false;
    off += ruleBytes;
    if (!Unpack8bitTable(p + off, ruleBytes, layout.ruleRows, layout.ruleCols, B_Rule)) return false;
    return true;
}

// ===================== Usage =====================
static void PrintUsage(const char* exe) {
    std::cerr <<
        "Usage:\n"
        "  " << exe << " <bin_path> [outFolder] [options]\n"
#ifndef NO_FLASH
        "  sudo " << exe << " --flash [outFolder] [options]\n"
#endif
        "  sudo " << exe << " --fb --show <bmp|dir> [options]     (純顯示, 不需 bin)\n"
        "\n輸出 BMP:\n"
        "  " << exe << " cdmc.bin ./out --color all             21 張補償圖\n"
        "  " << exe << " cdmc.bin ./out --color B --gray 192    單張\n"
        "  " << exe << " cdmc.bin ./out --color W --gray 224    白畫面 (線性光合成)\n"
        "  " << exe << " cdmc.bin ./out --in target.bmp         任意影像逐像素補償\n"
        "  " << exe << " cdmc.bin ./out --ori -r 24 -g 24 -b 24 純色不補償 (校正前基準)\n"
        "\n直接顯示到螢幕 (framebuffer):\n"
        "  sudo " << exe << " --flash --fb --color R --gray 224\n"
        "  sudo " << exe << " --flash --fb --in target.bmp\n"
        "  sudo " << exe << " --flash --serve --vt\n"
        "      stdin: \"R 224\" / \"W 100\" / \"W 80 128 100\" / \"I /tmp/x.bmp\"\n"
        "             \"S /tmp/pics\" / \"N\" / \"P\" / \"q\"\n"
        "\n純顯示 BMP (完全不做色補, 像素原值送到 framebuffer):\n"
        "  sudo " << exe << " --fb --vt --show ./pics/logo.bmp        指定圖片\n"
        "  sudo " << exe << " --fb --vt --dir ./pics --show logo.bmp  指定資料夾 + 指定圖片\n"
        "  sudo " << exe << " --fb --vt --dir ./pics --delay 3000     整個資料夾依檔名輪播\n"
        "  " << exe << " --show ./pics ./out                          無 --fb: 正規化成 24bpp BMP\n"
        "\nHardcoded: hSize=" << HARDCODED_HSIZE << "  vSize=" << HARDCODED_VSIZE
        << "  Levels={ ";
    for (int i = 0; i < 7; ++i) {
        std::cerr << HARDCODED_LEVELS[i];
        if (i < 6) std::cerr << ", ";
    }
    std::cerr <<
        " }\n"
        "\nInput / Render:\n"
        "  --in <bmp>        目標影像, 逐像素補償 (須為 index 尺寸, 24/32bpp 未壓縮)\n"
        "  --color R/G/B/W/all  W=白畫面; --fb 時請給單一色\n"
        "  --gray N          灰階 1..255 (省略則掃 7 個 GL; --fb 預設 128)\n"
        "  --gray-r/-g/-b N  W 合併時三色各自灰階 0..255\n"
        "  --ori             純色不查 rule、不內插\n"
        "  -r/-g/-b N        --ori 的三通道值 (未指定 = 0)\n"
        "  --gamma G         線性光合成 gamma (預設 2.2, 1.0 = 碼直接相加)\n"
        "\n純顯示 (Pure show):\n"
        "  --show <bmp|dir>  純顯示: 不查 index/rule、不補償、不過 gamma\n"
        "                    給資料夾 = 依檔名排序播放所有 *.bmp\n"
        "                    非 --serve 時不需要 bin / --flash\n"
        "  --dir <folder>    --show / --in 相對路徑的基底\n"
        "                    只給 --dir (無 --show/--in/--color/--ori) = 輪播整個資料夾\n"
        "  --delay <ms>      資料夾輪播間隔 (預設 2000, 0 = 不等待)\n"
        "  --fit             影像大於螢幕時等比例縮小 (最近鄰); 預設是置中裁切\n"
        "                    小於螢幕一律置中, 不放大\n"
        "\nFramebuffer:\n"
        "  --fb              渲染後直接寫入 framebuffer\n"
        "  --serve           常駐: 資料只讀一次, stdin 每行即時顯示\n"
        "  --fbdev <path>    預設 /dev/fb0\n"
        "  --vt              顯示前把 console 切到圖形模式\n"
        "  --also-bmp        --fb 時順便存檔到 outFolder\n"
        "\nData / Debug:\n"
        "  --rows N          Index 行數 (預設 " << DEFAULT_INDEX_ROWS << ")\n"
        "  --cols N          Index 欄數 (預設 " << DEFAULT_INDEX_COLS << ")\n"
        "  --save-csv        輸出 6 張中間 CSV\n"
        "  --full-csv        Rule 輸出完整 16384 列\n"
        "  --no-trim-index   不修剪 Index CSV 尾端全零列\n"
        "  --dump-hex N      印出 BIN 前 N bytes\n"
#ifndef NO_FLASH
        "\nFlash:\n"
        "  --flash           從 FT4222 SPI Flash 讀取\n"
        "  --flash-offset O  起始位址 (預設 0)\n"
        "  --save-bin <p>    順便 dump bin (存 /dev/shm 當快取)\n"
#endif
        "\n輸出檔名:\n"
        "  R224.bmp / G128.bmp / B024.bmp        單色補償圖\n"
        "  W224.bmp / Wr080g128b100.bmp          白 / 三色各自灰階\n"
        "  ori_r024_g024_b024.bmp                純色基準\n"
        "  <輸入檔名>_comp.bmp                   --in 的輸出\n"
        "  <輸入檔名>_show.bmp                   --show 無 --fb 時的輸出\n";
}

// ===================== Main =====================
int main(int argc, char* argv[]) {
    try {
        if (argc < 2) { PrintUsage(argv[0]); return 1; }

        bool fromFlash = false, saveCsv = false;
        bool trimRule = true, trimIndex = true;
        int  dumpHexBytes = 0;
        int  indexRows = DEFAULT_INDEX_ROWS;
        int  indexCols = DEFAULT_INDEX_COLS;
        uint32_t flashOffset = 0;
        fs::path saveBinPath;

        int  singleGray = 0;
        bool renderR = true, renderG = true, renderB = true;
        bool colorExplicit = false, wantWhite = false, oriMode = false;
        int  grayR = -1, grayG = -1, grayB = -1;

        bool fbMode = false, serveMode = false, alsoBmp = false, vtGraphics = false;
        std::string fbDev = "/dev/fb0";
        float gammaVal = 2.2f;
        fs::path inBmp;

        // 純顯示
        fs::path showPath, baseDir;
        int  showDelayMs = 2000;
        bool fitScreen = false;

        std::vector<std::string> positional;

        auto readIntArg = [&](int& i, int& dst, const char* name) -> bool {
            if (++i >= argc) { std::cerr << "[ERROR] " << name << " needs a number.\n"; return false; }
            dst = std::atoi(argv[i]);
            if (dst <= 0) { std::cerr << "[ERROR] " << name << " must be positive.\n"; return false; }
            return true;
        };
        auto readGrayArg = [&](int& i, int& dst, const char* name) -> bool {
            if (++i >= argc) { std::cerr << "[ERROR] " << name << " needs a number.\n"; return false; }
            dst = std::atoi(argv[i]);
            if (dst < 0 || dst > 255) { std::cerr << "[ERROR] " << name << " must be 0..255.\n"; return false; }
            return true;
        };

        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if      (a == "--flash")         fromFlash = true;
            else if (a == "--save-csv")      saveCsv   = true;
            else if (a == "--full-csv")      trimRule  = false;
            else if (a == "--no-trim-index") trimIndex = false;
            else if (a == "--fb")            fbMode = true;
            else if (a == "--serve")       { serveMode = true; fbMode = true; }
            else if (a == "--also-bmp")      alsoBmp = true;
            else if (a == "--vt")            vtGraphics = true;
            else if (a == "--fit")           fitScreen = true;
            else if (a == "--fbdev") {
                if (++i >= argc) { std::cerr << "[ERROR] --fbdev needs a path.\n"; return 1; }
                fbDev = argv[i];
            }
            else if (a == "--in") {
                if (++i >= argc) { std::cerr << "[ERROR] --in needs a path.\n"; return 1; }
                inBmp = argv[i];
            }
            else if (a == "--show") {
                if (++i >= argc) { std::cerr << "[ERROR] --show needs a path.\n"; return 1; }
                showPath = argv[i];
            }
            else if (a == "--dir") {
                if (++i >= argc) { std::cerr << "[ERROR] --dir needs a path.\n"; return 1; }
                baseDir = argv[i];
            }
            else if (a == "--delay") {
                if (++i >= argc) { std::cerr << "[ERROR] --delay needs a number.\n"; return 1; }
                showDelayMs = std::atoi(argv[i]);
                if (showDelayMs < 0) showDelayMs = 0;
            }
            else if (a == "--gamma") {
                if (++i >= argc) { std::cerr << "[ERROR] --gamma needs a number.\n"; return 1; }
                gammaVal = static_cast<float>(std::atof(argv[i]));
                if (gammaVal <= 0.0f) { std::cerr << "[ERROR] --gamma must be > 0.\n"; return 1; }
            }
            else if (a == "--rows")     { if (!readIntArg(i, indexRows, "--rows")) return 1; }
            else if (a == "--cols")     { if (!readIntArg(i, indexCols, "--cols")) return 1; }
            else if (a == "--dump-hex") { if (!readIntArg(i, dumpHexBytes, "--dump-hex")) return 1; }
            else if (a == "--gray-r")   { if (!readGrayArg(i, grayR, "--gray-r")) return 1; wantWhite = colorExplicit = true; }
            else if (a == "--gray-g")   { if (!readGrayArg(i, grayG, "--gray-g")) return 1; wantWhite = colorExplicit = true; }
            else if (a == "--gray-b")   { if (!readGrayArg(i, grayB, "--gray-b")) return 1; wantWhite = colorExplicit = true; }
            else if (a == "--ori")        oriMode = true;
            else if (a == "-r")         { if (!readGrayArg(i, grayR, "-r")) return 1; oriMode = true; }
            else if (a == "-g")         { if (!readGrayArg(i, grayG, "-g")) return 1; oriMode = true; }
            else if (a == "-b")         { if (!readGrayArg(i, grayB, "-b")) return 1; oriMode = true; }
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
                const std::string c = argv[i];
                renderR = renderG = renderB = false;
                wantWhite = false; colorExplicit = true;
                if      (c == "R" || c == "r") renderR = true;
                else if (c == "G" || c == "g") renderG = true;
                else if (c == "B" || c == "b") renderB = true;
                else if (c == "W" || c == "w") wantWhite = true;
                else if (c == "all" || c == "ALL" || c == "All") renderR = renderG = renderB = true;
                else { std::cerr << "[ERROR] --color must be R/G/B/W/all.\n"; return 1; }
            }
            else if (a == "-h" || a == "--help") { PrintUsage(argv[0]); return 0; }
            else positional.push_back(a);
        }

        // --- 純顯示 / 路徑基底解析 (必須在參數迴圈全部跑完之後) ---
        if (!baseDir.empty()) {
            if (!showPath.empty() && showPath.is_relative()) showPath = baseDir / showPath;
            if (!inBmp.empty()    && inBmp.is_relative())    inBmp    = baseDir / inBmp;
            // 只給 --dir 而沒指定任何畫面內容 -> 輪播整個資料夾
            if (showPath.empty() && inBmp.empty() && !colorExplicit && !oriMode)
                showPath = baseDir;
        }
        if (!showPath.empty() && !inBmp.empty()) {
            std::cerr << "[WARN] --show 與 --in 同時給定, 以 --show (純顯示) 為準\n";
            inBmp.clear();
        }
        const bool pureShow = !showPath.empty();
        if (pureShow && (colorExplicit || oriMode))
            std::cerr << "[WARN] --show 為純顯示, 忽略 --color / --ori / --gray\n";

        // 純顯示不需要補償資料; --serve 若同時給 --show 也視為純顯示服務
        const bool needData = !pureShow;

        // --- 位置參數 ---
        std::size_t expected;
        if      (!needData) expected = 0;                                  // 只剩可選的 outFolder
        else if (fromFlash) expected = (fbMode || serveMode) ? 0 : 1;
        else                expected = (fbMode || serveMode) ? 1 : 2;
        if (!inBmp.empty() && expected > 0) --expected;   // --in 時 outFolder 可省

        if (positional.size() < expected) {
            std::cerr << "[ERROR] Need " << expected << " positional args, got "
                      << positional.size() << "\n\n";
            PrintUsage(argv[0]);
            return 1;
        }

        std::size_t pi = 0;
        fs::path binPath;
        if (needData && !fromFlash) {
            binPath = positional[pi++];
        } else if (!needData && positional.size() >= 2) {
            // 純顯示卻仍給了 bin: 第一個位置參數當成 bin 忽略, 第二個才是 outFolder
            std::cerr << "[WARN] 純顯示不需要 bin, 忽略位置參數: " << positional[0] << "\n";
            ++pi;
        }
        const fs::path outFolder = (pi < positional.size())
                                 ? fs::path(positional[pi++]) : fs::path(".");

        // --- 渲染參數 ---
        const int hSize = HARDCODED_HSIZE;
        const int vSize = HARDCODED_VSIZE;
        int levels[7];
        for (int i = 0; i < 7; ++i) levels[i] = HARDCODED_LEVELS[i];
        for (int i = 1; i < 7; ++i)
            if (levels[i] <= levels[i - 1])
                throw std::runtime_error("Levels must be strictly increasing.");

        CDMC_GAMMA = gammaVal;
        g_gamma.Init(CDMC_GAMMA);
        InitBlendLut(levels);
        if (needData)
            std::printf("[GAMMA] %.4f (多來源走線性光相加)\n", CDMC_GAMMA);

        const Layout layout{ indexRows, indexCols, RULE_ROWS, RULE_COLS };

        // --- 1./2. 取得 raw bin 並解析 6 張表 (純顯示時整段跳過) ---
        IntTable  R_Index, G_Index, B_Index;
        IntTable  R_Rule,  G_Rule,  B_Rule;
        IndexMeta metaR, metaG, metaB;
        std::string baseName;
        bool dataLoaded = false;

        if (needData) {
            std::vector<uint8_t> raw;

            if (fromFlash) {
#ifdef NO_FLASH
                std::cerr << "[ERROR] Flash mode disabled at compile time (NO_FLASH).\n";
                return 30;
#else
                const std::size_t flashSize = layout.TotalBytes() + CHECKSUM_BYTES;
                if (flashOffset >= flashSize - CHECKSUM_BYTES) {
                    std::cerr << "[ERROR] --flash-offset 超出資料區\n"; return 30;
                }
                const std::size_t dataBytes = flashSize - CHECKSUM_BYTES - flashOffset;
                uint32_t checksum = 0;
                if (!ReadFlashViaFt4222(raw, dataBytes, flashOffset, flashSize, checksum))
                    return 31;
                if (!saveBinPath.empty()) {
                    std::ofstream ofs(saveBinPath, std::ios::binary | std::ios::trunc);
                    if (!ofs) std::cerr << "[WARN] Cannot save bin to " << saveBinPath.string() << "\n";
                    else {
                        ofs.write(reinterpret_cast<const char*>(raw.data()),
                                  static_cast<std::streamsize>(raw.size()));
                        std::cout << "Raw bin saved: " << saveBinPath.string() << "\n";
                    }
                }
#endif
            } else {
                if (!fs::exists(binPath)) {
                    std::cerr << "[ERROR] File not found: " << binPath.string() << "\n"; return 2;
                }
                std::ifstream ifs(binPath, std::ios::binary | std::ios::ate);
                if (!ifs) { std::cerr << "[ERROR] Cannot open: " << binPath.string() << "\n"; return 3; }
                const std::streamsize fileSize = ifs.tellg();
                ifs.seekg(0, std::ios::beg);
                raw.resize(static_cast<std::size_t>(fileSize));
                if (!ifs.read(reinterpret_cast<char*>(raw.data()), fileSize)) {
                    std::cerr << "[ERROR] Failed to read file.\n"; return 5;
                }
                baseName = binPath.stem().string();
                std::cout << "Reading from file: " << binPath.string()
                          << " (" << fileSize << " bytes)\n";
            }

            if (!ParseBinToTables(raw, layout, R_Index, G_Index, B_Index,
                                  R_Rule, G_Rule, B_Rule, dumpHexBytes)) return 20;

            if (R_Rule.cols != RULE_COLS || G_Rule.cols != RULE_COLS || B_Rule.cols != RULE_COLS)
                throw std::runtime_error("Rule 欄數必須為 21");

            std::cout << "----------------- Decoded -----------------\n"
                      << "Index   = " << R_Index.rows << " x " << R_Index.cols << " (x3)\n"
                      << "R_Rule  valid rows: " << CountNonZeroRows(R_Rule) << "\n"
                      << "G_Rule  valid rows: " << CountNonZeroRows(G_Rule) << "\n"
                      << "B_Rule  valid rows: " << CountNonZeroRows(B_Rule) << "\n";

            // Index 的固定屬性只算一次
            metaR = BuildIndexMeta(R_Index, RULE_ROWS);
            metaG = BuildIndexMeta(G_Index, RULE_ROWS);
            metaB = BuildIndexMeta(B_Index, RULE_ROWS);
            dataLoaded = true;
        } else {
            std::cout << "[SHOW] 純顯示模式: 不讀 bin / flash, 不做任何色補\n";
        }

        auto pickIdx = [&](char col) -> const IntTable& {
            return (col == 'R') ? R_Index : (col == 'G') ? G_Index : B_Index;
        };
        auto pickRule = [&](char col) -> const IntTable& {
            return (col == 'R') ? R_Rule : (col == 'G') ? G_Rule : B_Rule;
        };
        auto pickMeta = [&](char col) -> const IndexMeta& {
            return (col == 'R') ? metaR : (col == 'G') ? metaG : metaB;
        };

        const int  gWhiteDef = (singleGray > 0) ? singleGray : 128;
        const bool perChWhite = (grayR >= 0 || grayG >= 0 || grayB >= 0);
        const int gWR = (grayR >= 0) ? grayR : gWhiteDef;
        const int gWG = (grayG >= 0) ? grayG : gWhiteDef;
        const int gWB = (grayB >= 0) ? grayB : gWhiteDef;
        const int gOR = (grayR >= 0) ? grayR : 0;
        const int gOG = (grayG >= 0) ? grayG : 0;
        const int gOB = (grayB >= 0) ? grayB : 0;

        // 白畫面檔名: 三色同灰階用 W%03d, 否則用 per-channel 格式
        auto whiteName = [](char* buf, std::size_t n, int r, int g, int b) {
            if (r == g && g == b) std::snprintf(buf, n, "W%03d.bmp", r);
            else                  std::snprintf(buf, n, "Wr%03dg%03db%03d.bmp", r, g, b);
        };

        // --- 3. 輸出資料夾 / CSV ---
        std::error_code ec;
        const bool willWriteFiles = (saveCsv && dataLoaded) || alsoBmp || (!fbMode && !serveMode);
        if (willWriteFiles) {
            fs::create_directories(outFolder, ec);
            if (ec && !fs::is_directory(outFolder)) {
                std::cerr << "[ERROR] Cannot create output dir: " << outFolder.string()
                          << " (" << ec.message() << ")\n";
                return 11;
            }
        }

        if (saveCsv && !dataLoaded) {
            std::cerr << "[WARN] 純顯示模式沒有補償資料, --save-csv 略過\n";
        } else if (saveCsv) {
            int rIdxValid = R_Index.rows, gIdxValid = G_Index.rows, bIdxValid = B_Index.rows;
            if (trimIndex) {
                const int nzMax = std::max({ CountNonZeroRows(R_Index),
                                             CountNonZeroRows(G_Index),
                                             CountNonZeroRows(B_Index) });
                if (nzMax > 0 && nzMax < R_Index.rows)
                    rIdxValid = gIdxValid = bIdxValid = nzMax;
            }
            const std::string b = baseName + "_Decoded";
            bool ok = true;
            ok &= SaveTableCsv(R_Index, outFolder / (b + "_R_Index.csv"), rIdxValid);
            ok &= SaveTableCsv(G_Index, outFolder / (b + "_G_Index.csv"), gIdxValid);
            ok &= SaveTableCsv(B_Index, outFolder / (b + "_B_Index.csv"), bIdxValid);
            ok &= SaveTableCsv(R_Rule,  outFolder / (b + "_R_Rule.csv"),
                               trimRule ? CountNonZeroRows(R_Rule) : -1);
            ok &= SaveTableCsv(G_Rule,  outFolder / (b + "_G_Rule.csv"),
                               trimRule ? CountNonZeroRows(G_Rule) : -1);
            ok &= SaveTableCsv(B_Rule,  outFolder / (b + "_B_Rule.csv"),
                               trimRule ? CountNonZeroRows(B_Rule) : -1);
            if (!ok) std::cerr << "[WARN] Some CSV writes failed.\n";
            else     std::cout << "Saved 6 CSVs to: " << outFolder.string() << "\n";
        }

        const std::size_t npix = static_cast<std::size_t>(indexRows) * indexCols;
        std::vector<uint8_t> buf;
        int bw = 0, bh = 0;
        char name[96];

        auto printStat = [&](const ApplyStat& st) {
            std::printf("  sat>255: %zu (%.3f%%)   in>%d: %zu (%.3f%%)\n",
                        st.over, 100.0 * st.over / npix, levels[6],
                        st.hiIn, 100.0 * st.hiIn / npix);
        };

        // ============================================================
        // Framebuffer 直顯 / 常駐服務
        // ============================================================
        if (fbMode) {
            Framebuffer fb;
            if (!fb.Open(fbDev.c_str())) return 40;

            int ttyfd = -1;
            if (vtGraphics) {
                ttyfd = ::open("/dev/tty0", O_RDWR);
                if (ttyfd >= 0) ioctl(ttyfd, KDSETMODE, KD_GRAPHICS);
                else std::cerr << "[WARN] --vt: cannot open /dev/tty0\n";
            }
            fb.Clear(0);

            std::vector<fs::path> playlist;
            std::size_t plPos = 0;

            auto doColor = [&](char col, int g) {
                RenderColorToBGR(g, levels, hSize, vSize,
                                 pickIdx(col), pickRule(col), pickMeta(col), buf, bw, bh);
            };
            auto doUniform = [&](int r, int g, int b) -> bool {
                const ApplyStat st = RenderUniformToBGR(r, g, b, levels, hSize, vSize,
                    R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule,
                    metaR, metaG, metaB, buf, bw, bh);
                if (st.ok) printStat(st);
                return st.ok;
            };
            auto doApply = [&](const InImage& in) -> bool {
                const ApplyStat st = ApplyImageToBGR(in, levels, hSize, vSize,
                    R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule, buf, bw, bh);
                if (st.ok) printStat(st);
                return st.ok;
            };
            // 純顯示: BMP 內容原封不動進 buffer, 不查表、不內插、不過 gamma
            auto doShow = [&](const fs::path& p) -> bool {
                InImage in;
                if (!ReadBMP(p, in)) return false;
                buf.swap(in.bgr); bw = in.w; bh = in.h;
                if (fitScreen) FitToScreen(buf, bw, bh, fb.sw, fb.sh);
                if (bw > fb.sw || bh > fb.sh)
                    std::cerr << "[WARN] 影像 " << bw << "x" << bh << " 大於螢幕 "
                              << fb.sw << "x" << fb.sh << ", 超出部分被裁切"
                              << (fitScreen ? "\n" : " (可加 --fit)\n");
                fb.Clear(0);        // 小圖蓋大圖時清掉殘影
                return true;
            };

            if (serveMode) {
                std::cerr << "[SERVE] R|G|B <gray> / W <gray> / W <r> <g> <b> / I <bmp>"
                             " / S <bmp|dir> / N / P / q\n";
                if (!dataLoaded)
                    std::cerr << "[SERVE] 純顯示模式: 只有 S / N / P 可用\n";

                // 啟動時若已指定 --show, 先顯示第一張
                if (pureShow) {
                    if (BuildPlaylist(showPath, playlist) && doShow(playlist[0])) {
                        plPos = 0;
                        fb.Blit(buf, bw, bh);
                    }
                }

                std::cout << "READY" << std::endl;
                std::string line;
                while (std::getline(std::cin, line)) {
                    std::istringstream iss(line);
                    std::string tok;
                    if (!(iss >> tok)) continue;
                    if (tok == "q" || tok == "quit" || tok == "exit") break;
                    const char c = static_cast<char>(std::toupper((unsigned char)tok[0]));

                    const auto t0 = std::chrono::steady_clock::now();
                    bool ok = false;

                    if (c == 'W' || c == 'R' || c == 'G' || c == 'B' || c == 'I') {
                        if (!dataLoaded) { std::cout << "ERR no comp data" << std::endl; continue; }
                    }

                    if (c == 'W') {
                        int a = 0, b = 0, d = 0;
                        if (!(iss >> a)) { std::cout << "ERR parse" << std::endl; continue; }
                        int gr, gg, gb;
                        if (iss >> b >> d) { gr = a; gg = b; gb = d; }
                        else               { gr = gg = gb = a;      }
                        if (gr < 0 || gr > 255 || gg < 0 || gg > 255 || gb < 0 || gb > 255) {
                            std::cout << "ERR gray" << std::endl; continue;
                        }
                        ok = doUniform(gr, gg, gb);
                    } else if (c == 'R' || c == 'G' || c == 'B') {
                        int g = 0;
                        if (!(iss >> g) || g < 1 || g > 255) {
                            std::cout << "ERR gray" << std::endl; continue;
                        }
                        doColor(c, g); ok = true;
                    } else if (c == 'I' || c == 'S') {
                        std::string path;
                        std::getline(iss >> std::ws, path);
                        while (!path.empty() && (path.back() == ' ' || path.back() == '\r'
                                              || path.back() == '\t')) path.pop_back();
                        if (path.empty()) { std::cout << "ERR parse" << std::endl; continue; }
                        fs::path p = path;
                        if (p.is_relative() && !baseDir.empty()) p = baseDir / p;

                        if (c == 'I') {
                            InImage in;
                            ok = ReadBMP(p, in) && doApply(in);
                        } else {
                            if (!BuildPlaylist(p, playlist)) {
                                std::cout << "ERR path" << std::endl; continue;
                            }
                            plPos = 0;
                            ok = doShow(playlist[plPos]);
                        }
                    } else if (c == 'N' || c == 'P') {
                        if (playlist.empty()) {
                            std::cout << "ERR no playlist" << std::endl; continue;
                        }
                        plPos = (c == 'N') ? (plPos + 1) % playlist.size()
                                           : (plPos + playlist.size() - 1) % playlist.size();
                        ok = doShow(playlist[plPos]);
                    } else {
                        std::cout << "ERR cmd" << std::endl; continue;
                    }

                    if (!ok) { std::cout << "ERR build" << std::endl; continue; }
                    fb.Blit(buf, bw, bh);
                    const auto t1 = std::chrono::steady_clock::now();
                    std::cout << "OK " << line << " ("
                              << std::chrono::duration<double, std::milli>(t1 - t0).count()
                              << " ms)" << std::endl;
                }
                if (ttyfd >= 0) { ioctl(ttyfd, KDSETMODE, KD_TEXT); ::close(ttyfd); }
                fb.Close();
                return 0;
            }

            // ---- 單次顯示 ----
            // 純顯示 (單張 / 資料夾輪播)
            if (pureShow) {
                if (!BuildPlaylist(showPath, playlist)) {
                    fb.Close(); if (ttyfd >= 0) ::close(ttyfd); return 42;
                }
                bool ok = false;
                const auto tAll0 = std::chrono::steady_clock::now();
                for (std::size_t k = 0; k < playlist.size(); ++k) {
                    const auto t0 = std::chrono::steady_clock::now();
                    if (!doShow(playlist[k])) { ok = false; break; }
                    fb.Blit(buf, bw, bh);
                    const auto t1 = std::chrono::steady_clock::now();
                    std::printf("[SHOW] (%zu/%zu) %-28s %dx%d  %.2f ms\n",
                                k + 1, playlist.size(),
                                playlist[k].filename().string().c_str(), bw, bh,
                                std::chrono::duration<double, std::milli>(t1 - t0).count());
                    if (alsoBmp) {
                        std::snprintf(name, sizeof(name), "%s_show.bmp",
                                      playlist[k].stem().string().c_str());
                        if (WriteBMP24(outFolder / name, bw, bh, buf))
                            std::cout << "[SHOW] also wrote " << name << "\n";
                    }
                    ok = true;
                    if (k + 1 < playlist.size() && showDelayMs > 0)
                        std::this_thread::sleep_for(std::chrono::milliseconds(showDelayMs));
                }
                const auto tAll1 = std::chrono::steady_clock::now();
                if (!ok) { fb.Close(); if (ttyfd >= 0) ::close(ttyfd); return 43; }
                std::printf("[SHOW] done, total %.0f ms\n",
                            std::chrono::duration<double, std::milli>(tAll1 - tAll0).count());
                // 刻意不還原 KD_TEXT, 讓最後一張留在螢幕上
                if (ttyfd >= 0) ::close(ttyfd);
                fb.Close();
                return 0;
            }

            bool ok = false;
            const auto t0 = std::chrono::steady_clock::now();

            if (!inBmp.empty()) {
                InImage in;
                ok = ReadBMP(inBmp, in) && doApply(in);
                std::snprintf(name, sizeof(name), "%s_comp.bmp",
                              inBmp.stem().string().c_str());
            } else if (oriMode) {
                if (!gOR && !gOG && !gOB) std::cerr << "[WARN] --ori 三通道皆 0, 畫面全黑\n";
                RenderOriToBGR(gOR, gOG, gOB, hSize, vSize, R_Index, buf, bw, bh);
                ok = true;
                std::snprintf(name, sizeof(name), "ori_r%03d_g%03d_b%03d.bmp", gOR, gOG, gOB);
            } else if (wantWhite) {
                if (!perChWhite && singleGray <= 0)
                    std::cerr << "[WARN] White 未指定灰階, 預設 128\n";
                ok = doUniform(gWR, gWG, gWB);
                whiteName(name, sizeof(name), gWR, gWG, gWB);
            } else {
                const int g = (singleGray > 0) ? singleGray : 128;
                if (singleGray <= 0) std::cerr << "[WARN] 未指定 --gray, 預設 128\n";
                char col = 'R';
                if (colorExplicit) {
                    const int n = (renderR?1:0) + (renderG?1:0) + (renderB?1:0);
                    if (n != 1) std::cerr << "[WARN] --fb 請給單一 --color, 改用 R\n";
                    else col = renderR ? 'R' : (renderG ? 'G' : 'B');
                } else std::cerr << "[WARN] 未指定 --color, 預設 R\n";
                doColor(col, g); ok = true;
                std::snprintf(name, sizeof(name), "%c%03d.bmp", col, g);
            }

            if (!ok) { fb.Close(); if (ttyfd >= 0) ::close(ttyfd); return 41; }

            fb.Blit(buf, bw, bh);
            const auto t1 = std::chrono::steady_clock::now();
            std::printf("[FB] shown in %.2f ms\n",
                        std::chrono::duration<double, std::milli>(t1 - t0).count());

            if (alsoBmp && WriteBMP24(outFolder / name, bw, bh, buf))
                std::cout << "[FB] also wrote " << name << "\n";

            // 單張模式刻意不還原 KD_TEXT, 讓畫面留在螢幕上
            if (ttyfd >= 0) ::close(ttyfd);
            fb.Close();
            return 0;
        }

        // ============================================================
        // 輸出 BMP
        // ============================================================
        auto writeStat = [&](const ApplyStat& st, const char* fname) -> int {
            if (!st.ok) return 16;
            if (!WriteBMP24(outFolder / fname, bw, bh, buf)) return 14;
            std::printf("[Done] %-24s (%dx%d)  sat>255: %zu (%.3f%%)  in>%d: %zu\n",
                        fname, bw, bh, st.over, 100.0 * st.over / npix, levels[6], st.hiIn);
            return 0;
        };

        // --show 無 --fb: 純顯示無畫面可用, 改成把來源正規化成 24bpp top-down BMP
        if (pureShow) {
            std::vector<fs::path> pl;
            if (!BuildPlaylist(showPath, pl)) return 42;
            std::cerr << "[SHOW] 未指定 --fb, 改為輸出正規化 24bpp BMP 到 "
                      << outFolder.string() << "\n";
            for (const auto& p : pl) {
                InImage in;
                if (!ReadBMP(p, in)) return 15;
                buf.swap(in.bgr); bw = in.w; bh = in.h;
                std::snprintf(name, sizeof(name), "%s_show.bmp", p.stem().string().c_str());
                if (!WriteBMP24(outFolder / name, bw, bh, buf)) return 14;
                std::printf("[Done] %-24s (%dx%d)\n", name, bw, bh);
            }
            return 0;
        }

        // --in: 任意影像逐像素補償
        if (!inBmp.empty()) {
            InImage in;
            if (!ReadBMP(inBmp, in)) return 15;
            std::snprintf(name, sizeof(name), "%s_comp.bmp", inBmp.stem().string().c_str());
            const ApplyStat st = ApplyImageToBGR(in, levels, hSize, vSize,
                R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule, buf, bw, bh);
            return writeStat(st, name);
        }

        // [TAG:ORI] 純色不補償
        if (oriMode) {
            if (!gOR && !gOG && !gOB) std::cerr << "[WARN] --ori 三通道皆 0, 畫面全黑\n";
            RenderOriToBGR(gOR, gOG, gOB, hSize, vSize, R_Index, buf, bw, bh);
            std::snprintf(name, sizeof(name), "ori_r%03d_g%03d_b%03d.bmp", gOR, gOG, gOB);
            if (!WriteBMP24(outFolder / name, bw, bh, buf)) return 14;
            std::printf("[Done] %s (%dx%d)\n", name, bw, bh);
            return 0;
        }

        // White + 三色各自灰階 -> 單張
        if (wantWhite && perChWhite) {
            const ApplyStat st = RenderUniformToBGR(gWR, gWG, gWB, levels, hSize, vSize,
                R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule,
                metaR, metaG, metaB, buf, bw, bh);
            whiteName(name, sizeof(name), gWR, gWG, gWB);
            return writeStat(st, name);
        }

        // 灰階列表
        std::vector<int> grayLevels;
        if (singleGray > 0) grayLevels.push_back(singleGray);
        else for (int i = 0; i < 7; ++i) grayLevels.push_back(levels[i]);

        std::cout << "----------------- Render -----------------\n[Levels] ";
        for (int i = 0; i < 7; ++i) std::cout << levels[i] << (i < 6 ? "," : "\n");
        std::cout << "[Color ] " << (renderR ? "R " : "") << (renderG ? "G " : "")
                  << (renderB ? "B " : "") << (wantWhite ? "W " : "") << "\n";

        const auto t0 = std::chrono::steady_clock::now();
        int written = 0;

        for (const int gl : grayLevels) {
            if (wantWhite) {
                const ApplyStat st = RenderUniformToBGR(gl, gl, gl, levels, hSize, vSize,
                    R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule,
                    metaR, metaG, metaB, buf, bw, bh);
                whiteName(name, sizeof(name), gl, gl, gl);
                const int rc = writeStat(st, name);
                if (rc) return rc;
                ++written;
                continue;
            }
            for (int s = 0; s < 3; ++s) {
                if ((s == 0 && !renderR) || (s == 1 && !renderG) || (s == 2 && !renderB)) continue;
                const char col = "RGB"[s];
                RenderColorToBGR(gl, levels, hSize, vSize,
                                 pickIdx(col), pickRule(col), pickMeta(col), buf, bw, bh);
                std::snprintf(name, sizeof(name), "%c%03d.bmp", col, gl);
                if (!WriteBMP24(outFolder / name, bw, bh, buf)) return 14;
                std::printf("  %-12s done (%dx%d)\n", name, bw, bh);
                ++written;
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        std::printf("\n[Done] %d BMP, %lld ms -> %s\n", written,
                    static_cast<long long>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()),
                    outFolder.string().c_str());
        return 0;
    }
    catch (const std::exception& ex) {
        std::cerr << "[ERROR] " << ex.what() << "\n";
        return 2;
    }
}