// cdmc_csv_to_bmp.cpp
// 點圖片/影像/開機自動執行?
//
//   g++ -O3 -std=c++17 -fopenmp cdmc_csv_to_bmp.cpp -o cdmc_csv_to_bmp
//
// 用法:
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --stats
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --probe 0 0 --gray 224
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --make-pack ./maps.pack
//   ./cdmc_csv_to_bmp --pack ./maps.pack --color B --gray 192 ../1036x660/BMPout
//   ./cdmc_csv_to_bmp --pack ./maps.pack --color all ../1036x660/BMPout

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

#ifdef _OPENMP
#include <omp.h>
#endif
#include <cerrno>
#include <sstream>
#include <cctype>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <linux/kd.h>

namespace fs = std::filesystem;

// ===================== 規格常數 =====================
static constexpr int GL_COUNT = 7;
static constexpr int LEVELS[GL_COUNT] = { 24, 32, 64, 96, 128, 192, 224 };
static constexpr const char* GL_TAG[GL_COUNT] = { "024","032","064","096","128","192","224" };
static constexpr char CH_TAG[3] = { 'R','G','B' };

static constexpr int DEFAULT_ROWS = 660;
static constexpr int DEFAULT_COLS = 1036;
static constexpr int PLANE_COUNT  = GL_COUNT * 9;   // 63

using Val = float;

enum class RoundMode { Trunc, Nearest };
enum class ClampWhen { Load, Out };

inline int PlaneId(int lv, int src, int dst) { return lv * 9 + src * 3 + dst; }

// float -> 8bit。NaN / 負值 -> 0,>=255 -> 255。
inline uint8_t Quant(float v, RoundMode rm) {
    if (!(v > 0.0f))    return 0;
    if (v >= 255.0f)    return 255;
    const int i = (rm == RoundMode::Trunc) ? static_cast<int>(v)
                                           : static_cast<int>(v + 0.5f);
    return static_cast<uint8_t>(i);
}

// ===================== Gamma (線性光合成) =====================
static float GAMMA = 2.2f;          // --gamma 可覆寫,預設 2.2

struct GammaLut {
    static constexpr int   N    = 8192;
    static constexpr float VMAX = 1024.0f;   // 涵蓋外插後的最大值 (實測上限 ~705)
    std::vector<float> fwd;
    float g = 2.2f, inv = 1.0f / 2.2f;

    void Init(float gamma) {
        g = gamma; inv = 1.0f / gamma;
        fwd.resize(N + 1);
        for (int i = 0; i <= N; ++i)
            fwd[i] = std::pow((VMAX * i / N) / 255.0f, g);
    }
    // 驅動碼 -> 線性光
    inline float Fwd(float v) const {
        if (v <= 0.0f)   return 0.0f;
        if (v >= VMAX)   return std::pow(v / 255.0f, g);
        const float x = v * (N / VMAX);
        const int   i = static_cast<int>(x);
        return fwd[i] + (fwd[i + 1] - fwd[i]) * (x - i);
    }
    // 線性光 -> 驅動碼
    inline float Inv(float L) const {
        return (L <= 0.0f) ? 0.0f : 255.0f * std::pow(L, inv);
    }
};

// ===================== CompMaps =====================
struct CompMaps {
    int    rows = 0, cols = 0;
    size_t npix = 0;

    std::vector<Val> owned;
    const Val* base   = nullptr;
    int        fd     = -1;
    void*      map    = nullptr;
    size_t     maplen = 0;

    inline const Val* Plane(int lv, int src, int dst) const {
        return base + static_cast<size_t>(PlaneId(lv, src, dst)) * npix;
    }
    void Close() {
        if (map)    { munmap(map, maplen); map = nullptr; }
        if (fd >= 0){ ::close(fd); fd = -1; }
    }
    ~CompMaps() { Close(); }
};

// ===================== 內插 =====================
struct Blend {
    int   a = 0, b = 0;
    float t = 0.0f;
    bool  fromZero = false;   // gray < LEVELS[0]:由 0 拉線到 plane[0]
};

static Blend PickBlend(int gray) {
    Blend bl;
    if (gray <= 0) {
        bl.a = bl.b = 0; bl.t = 0.0f; bl.fromZero = true;
    } else if (gray < LEVELS[0]) {
        bl.a = bl.b = 0; bl.t = float(gray) / float(LEVELS[0]); bl.fromZero = true;
    } else {
        bl.a = GL_COUNT - 2; bl.b = GL_COUNT - 1;      // 預設:gray > 224,外插
        for (int i = 0; i < GL_COUNT - 1; ++i)
            if (gray <= LEVELS[i + 1]) { bl.a = i; bl.b = i + 1; break; }
        bl.t = float(gray - LEVELS[bl.a]) / float(LEVELS[bl.b] - LEVELS[bl.a]);
    }
    return bl;
}

inline float Mix(const Val* A, const Val* B, size_t p, const Blend& bl) {
    if (bl.fromZero)  return A[p] * bl.t;
    if (bl.t == 0.0f) return A[p];
    if (bl.t == 1.0f) return B[p];
    return A[p] + (B[p] - A[p]) * bl.t;
}

// 輸入 0..255 只有 256 種可能,Blend 先全部算好
static Blend g_blend[256];
static void InitBlendLut() {
    for (int i = 0; i < 256; ++i) g_blend[i] = PickBlend(i);
}

// ===================== CSV 載入 =====================
struct PlaneStat {
    double mn = 1e30, mx = -1e30, sum = 0.0;
    size_t zero = 0, over = 0, under = 0;
    bool   missing = false;
};

static bool ParseCsvPlane(const fs::path& p, size_t need, Val* out,
                          bool clampLoad, PlaneStat& st) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) { std::cerr << "[ERROR] cannot open " << p.string() << "\n"; return false; }
    const std::streamsize n = ifs.tellg();
    ifs.seekg(0);
    std::vector<char> txt(static_cast<size_t>(n) + 1);
    if (n > 0 && !ifs.read(txt.data(), n)) {
        std::cerr << "[ERROR] read failed " << p.string() << "\n"; return false;
    }
    txt[static_cast<size_t>(n)] = '\0';

    const char* s = txt.data();
    size_t k = 0;
    while (k < need) {
        while (*s == '\t' || *s == ',' || *s == '\n' || *s == '\r' ||
               *s == ' '  || *s == ';') ++s;
        if (!*s) break;
        char* e = nullptr;
        double v = std::strtod(s, &e);
        if (e == s) break;
        s = e;

        if (v < st.mn) st.mn = v;
        if (v > st.mx) st.mx = v;
        st.sum += v;
        if (v == 0.0)  ++st.zero;
        if (v > 255.0) { ++st.over;  if (clampLoad) v = 255.0; }
        if (v < 0.0)   { ++st.under; if (clampLoad) v = 0.0;   }
        out[k++] = static_cast<Val>(v);
    }
    if (k != need) {
        std::cerr << "[ERROR] " << p.filename().string()
                  << ": 解析到 " << k << " 個值,需要 " << need << "\n";
        return false;
    }
    return true;
}

static bool LoadCsvDir(const fs::path& dir, int rows, int cols,
                       bool clampLoad, CompMaps& M,
                       std::vector<PlaneStat>& stats) {
    M.rows = rows; M.cols = cols;
    M.npix = static_cast<size_t>(rows) * static_cast<size_t>(cols);
    M.owned.assign(M.npix * PLANE_COUNT, Val(0));
    M.base = M.owned.data();
    stats.assign(PLANE_COUNT, PlaneStat{});

    std::vector<int> failed(PLANE_COUNT, 0);
    const auto t0 = std::chrono::steady_clock::now();

#ifdef _OPENMP
#pragma omp parallel for schedule(dynamic)
#endif
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const int lv = id / 9, src = (id % 9) / 3, dst = id % 3;
        char name[64];
        std::snprintf(name, sizeof(name), "GL%s%c%c.csv",
                      GL_TAG[lv], CH_TAG[src], CH_TAG[dst]);
        const fs::path p = dir / name;

        if (!fs::exists(p)) {
            stats[id].missing = true;
            stats[id].mn = stats[id].mx = 0.0;
            stats[id].zero = M.npix;
#ifdef _OPENMP
#pragma omp critical
#endif
            std::cerr << "[WARN] missing " << name << " -> 視為全 0\n";
            continue;
        }
        if (!ParseCsvPlane(p, M.npix,
                           M.owned.data() + static_cast<size_t>(id) * M.npix,
                           clampLoad, stats[id]))
            failed[id] = 1;
    }

    const auto t1 = std::chrono::steady_clock::now();

    double gmn = 1e30, gmx = -1e30;
    size_t tOver = 0, tUnder = 0, nMissing = 0;
    for (const auto& st : stats) {
        if (st.missing) { ++nMissing; continue; }
        gmn = std::min(gmn, st.mn);
        gmx = std::max(gmx, st.mx);
        tOver += st.over; tUnder += st.under;
    }
    std::printf("[CSV] %d planes (%zu missing), %.2f s, %.1f MiB\n",
                PLANE_COUNT, nMissing,
                std::chrono::duration<double>(t1 - t0).count(),
                M.owned.size() * sizeof(Val) / 1048576.0);
    std::printf("[CSV] 全域值域 [%.4f, %.4f]  >255: %zu  <0: %zu  (%s)\n",
                gmn, gmx, tOver, tUnder,
                clampLoad ? "載入時已截斷" : "保留原值");

    for (int id = 0; id < PLANE_COUNT; ++id) if (failed[id]) return false;
    return true;
}

// ===================== Pack (二進位快取, mmap) =====================
#pragma pack(push, 1)
struct PackHeader {
    char     magic[8];      // "CDMCPK03"
    uint32_t rows, cols;
    uint32_t valSize;
    uint32_t planeCount;
    uint32_t flags;         // bit0 = 載入時已 clamp
    int32_t  levels[GL_COUNT];
};
#pragma pack(pop)

static bool SavePack(const fs::path& p, const CompMaps& M, bool clampedAtLoad) {
    PackHeader h{};
    std::memcpy(h.magic, "CDMCPK03", 8);
    h.rows = static_cast<uint32_t>(M.rows);
    h.cols = static_cast<uint32_t>(M.cols);
    h.valSize    = sizeof(Val);
    h.planeCount = PLANE_COUNT;
    h.flags      = clampedAtLoad ? 1u : 0u;
    for (int i = 0; i < GL_COUNT; ++i) h.levels[i] = LEVELS[i];

    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) { std::cerr << "[ERROR] cannot write pack\n"; return false; }
    ofs.write(reinterpret_cast<const char*>(&h), sizeof(h));
    ofs.write(reinterpret_cast<const char*>(M.base),
              static_cast<std::streamsize>(M.npix * PLANE_COUNT * sizeof(Val)));
    if (!ofs) { std::cerr << "[ERROR] pack write failed\n"; return false; }
    std::printf("[PACK] saved %s (%.1f MiB)\n", p.string().c_str(),
                (sizeof(h) + M.npix * PLANE_COUNT * sizeof(Val)) / 1048576.0);
    return true;
}

static bool LoadPack(const fs::path& p, CompMaps& M, bool& clampedAtLoad) {
    M.fd = ::open(p.c_str(), O_RDONLY);
    if (M.fd < 0) { std::cerr << "[ERROR] open pack: " << std::strerror(errno) << "\n"; return false; }
    struct stat stt{};
    if (fstat(M.fd, &stt) < 0) { std::cerr << "[ERROR] fstat failed\n"; return false; }
    M.maplen = static_cast<size_t>(stt.st_size);
    if (M.maplen < sizeof(PackHeader)) { std::cerr << "[ERROR] pack too small\n"; return false; }

    M.map = mmap(nullptr, M.maplen, PROT_READ, MAP_SHARED, M.fd, 0);
    if (M.map == MAP_FAILED) { M.map = nullptr; std::cerr << "[ERROR] mmap failed\n"; return false; }

    const auto* h = reinterpret_cast<const PackHeader*>(M.map);
    if (std::memcmp(h->magic, "CDMCPK03", 8) != 0 ||
        h->valSize != sizeof(Val) || h->planeCount != PLANE_COUNT) {
        std::cerr << "[ERROR] pack 格式不符\n"; return false;
    }
    for (int i = 0; i < GL_COUNT; ++i)
        if (h->levels[i] != LEVELS[i])
            std::cerr << "[WARN] pack levels[" << i << "]=" << h->levels[i]
                      << " != " << LEVELS[i] << "\n";

    clampedAtLoad = (h->flags & 1u) != 0;
    M.rows = static_cast<int>(h->rows);
    M.cols = static_cast<int>(h->cols);
    M.npix = static_cast<size_t>(M.rows) * static_cast<size_t>(M.cols);
    M.base = reinterpret_cast<const Val*>(
                 static_cast<const char*>(M.map) + sizeof(PackHeader));

    if (M.maplen < sizeof(PackHeader) + M.npix * PLANE_COUNT * sizeof(Val)) {
        std::cerr << "[ERROR] pack 檔太短\n"; return false;
    }
    std::printf("[PACK] mmap %dx%d, %d planes%s\n", M.rows, M.cols, PLANE_COUNT,
                clampedAtLoad ? " (資料已於載入時 clamp)" : "");
    return true;
}

// ===================== BMP 24bpp =====================
#pragma pack(push, 1)
struct BMPFileHeader {
    uint16_t bfType{ 0x4D42 };
    uint32_t bfSize{ 0 };
    uint16_t r1{ 0 }, r2{ 0 };
    uint32_t bfOffBits{ 54 };
};
struct BMPInfoHeader {
    uint32_t biSize{ 40 };
    int32_t  biWidth{ 0 }, biHeight{ 0 };
    uint16_t biPlanes{ 1 }, biBitCount{ 24 };
    uint32_t biCompression{ 0 }, biSizeImage{ 0 };
    int32_t  xppm{ 2835 }, yppm{ 2835 };
    uint32_t biClrUsed{ 0 }, biClrImportant{ 0 };
};
#pragma pack(pop)

// bgrTopDown: row 0 = 影像最上排。BMP 以 bottom-up 儲存,故倒著寫。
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
                      &bgrTopDown[static_cast<size_t>(y) * width * 3]),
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
    if (!ifs || dibSize < 40) { std::cerr << "[ERROR] unsupported DIB header (" << dibSize << ")\n"; return false; }

    DibCore ih{};
    ifs.read(reinterpret_cast<char*>(&ih), sizeof(ih));
    if (!ifs) { std::cerr << "[ERROR] truncated DIB header\n"; return false; }

    if (ih.bitCount != 24 && ih.bitCount != 32) {
        std::cerr << "[ERROR] 只支援 24/32 bpp,此檔為 " << ih.bitCount << " bpp\n"; return false;
    }
    if (ih.compression != 0 && ih.compression != 3) {
        std::cerr << "[ERROR] 不支援壓縮格式 (compression=" << ih.compression << ")\n"; return false;
    }
    if (ih.compression == 3)
        std::cerr << "[WARN] BI_BITFIELDS,假設位序為 BGRA\n";

    const bool topDown = (ih.height < 0);
    img.w = ih.width;
    img.h = topDown ? -ih.height : ih.height;
    if (img.w <= 0 || img.h <= 0) { std::cerr << "[ERROR] bad dimensions\n"; return false; }

    const int    bpp    = ih.bitCount / 8;
    const size_t stride = ((static_cast<size_t>(img.w) * bpp + 3) / 4) * 4;

    img.bgr.assign(static_cast<size_t>(img.w) * img.h * 3, 0);
    std::vector<uint8_t> row(stride);

    ifs.seekg(fh.bfOffBits, std::ios::beg);
    if (!ifs) { std::cerr << "[ERROR] bad bfOffBits\n"; return false; }

    for (int i = 0; i < img.h; ++i) {
        if (!ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(stride))) {
            std::cerr << "[ERROR] 像素資料不足 (row " << i << ")\n"; return false;
        }
        const int y = topDown ? i : (img.h - 1 - i);
        uint8_t* dst = img.bgr.data() + static_cast<size_t>(y) * img.w * 3;
        const uint8_t* src = row.data();
        for (int x = 0; x < img.w; ++x, dst += 3, src += bpp) {
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2];
        }
    }
    std::printf("[IN] %s  %dx%d  %ubpp  %s\n", path.filename().string().c_str(),
                img.w, img.h, ih.bitCount, topDown ? "top-down" : "bottom-up");
    return true;
}

// ===================== Framebuffer =====================
struct Framebuffer {
    int fd = -1;
    uint8_t* mem = nullptr;
    size_t   memlen = 0;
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
            std::cerr << "[ERROR] FBIOGET_*SCREENINFO failed\n";
            ::close(fd); fd = -1; return false;
        }
        sw = var.xres; sh = var.yres;
        bpp = var.bits_per_pixel / 8;
        stride = fix.line_length;
        memlen = static_cast<size_t>(stride) * var.yres_virtual;
        mem = static_cast<uint8_t*>(
            mmap(nullptr, memlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
        if (mem == MAP_FAILED) {
            std::cerr << "[ERROR] mmap framebuffer failed\n";
            mem = nullptr; ::close(fd); fd = -1; return false;
        }
        std::printf("[FB] %dx%d  %dbpp  stride=%u  R[%u:%u] G[%u:%u] B[%u:%u]\n",
                    sw, sh, var.bits_per_pixel, stride,
                    var.red.offset, var.red.length,
                    var.green.offset, var.green.length,
                    var.blue.offset, var.blue.length);
        if (var.red.length < 8 || var.green.length < 8 || var.blue.length < 8)
            std::cerr << "[WARN] 每通道不足 8 bit,補償的細微差異會在此被截掉\n";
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
        const int offX = (sw > w) ? (sw - w) / 2 : 0;
        const int offY = (sh > h) ? (sh - h) / 2 : 0;
        const int cw = std::min(w, sw - offX);
        const int ch = std::min(h, sh - offY);
#ifdef _OPENMP
#pragma omp parallel for
#endif
        for (int y = 0; y < ch; ++y) {
            const uint8_t* s = bgr.data() + static_cast<size_t>(y) * w * 3;
            uint8_t* d = mem + static_cast<size_t>(offY + y) * stride
                             + static_cast<size_t>(offX) * bpp;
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
        if (bpp == 4) { auto* p = reinterpret_cast<uint32_t*>(mem);
                        std::fill(p, p + memlen / 4, packed); }
        else std::memset(mem, 0, memlen);
    }
    void Close() {
        if (mem) { munmap(mem, memlen); mem = nullptr; }
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
};

// ===================== 渲染 =====================
struct RenderStat { size_t over = 0, under = 0; };

static RenderStat RenderToBGR(const CompMaps& M, int gray, int src,
                              RoundMode rm, std::vector<uint8_t>& out) {
    const Blend bl = PickBlend(gray);
    const Val* A[3]; const Val* B[3];
    for (int d = 0; d < 3; ++d) {
        A[d] = M.Plane(bl.a, src, d);
        B[d] = M.Plane(bl.b, src, d);
    }
    out.resize(M.npix * 3);

    size_t over = 0, under = 0;
#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,under)
#endif
    for (int y = 0; y < M.rows; ++y) {
        size_t p = static_cast<size_t>(y) * M.cols;
        size_t o = p * 3;
        for (int x = 0; x < M.cols; ++x, ++p, o += 3) {
            const float vr = Mix(A[0], B[0], p, bl);
            const float vg = Mix(A[1], B[1], p, bl);
            const float vb = Mix(A[2], B[2], p, bl);
            if (vr > 255.f || vg > 255.f || vb > 255.f) ++over;
            if (vr < 0.f   || vg < 0.f   || vb < 0.f)   ++under;
            out[o + 0] = Quant(vb, rm);   // BGR
            out[o + 1] = Quant(vg, rm);
            out[o + 2] = Quant(vr, rm);
        }
    }
    return { over, under };
}

// ===================== 逐像素補償 =====================
struct ApplyStat { size_t over = 0, hiIn = 0; };

static ApplyStat ApplyImage(const CompMaps& M, const InImage& in,
                            const GammaLut& gl, RoundMode rm,
                            std::vector<uint8_t>& out) {
    out.resize(M.npix * 3);
    size_t over = 0, hiIn = 0;

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,hiIn)
#endif
    for (int y = 0; y < M.rows; ++y) {
        size_t p = static_cast<size_t>(y) * M.cols;
        size_t o = p * 3;
        for (int x = 0; x < M.cols; ++x, ++p, o += 3) {
            const int tb = in.bgr[o + 0];
            const int tg = in.bgr[o + 1];
            const int tr = in.bgr[o + 2];
            if (tr > 224 || tg > 224 || tb > 224) ++hiIn;

            const Blend& bR = g_blend[tr];
            const Blend& bG = g_blend[tg];
            const Blend& bB = g_blend[tb];

            float ov[3];
            for (int d = 0; d < 3; ++d) {
                const float vr = Mix(M.Plane(bR.a, 0, d), M.Plane(bR.b, 0, d), p, bR);
                const float vg = Mix(M.Plane(bG.a, 1, d), M.Plane(bG.b, 1, d), p, bG);
                const float vb = Mix(M.Plane(bB.a, 2, d), M.Plane(bB.b, 2, d), p, bB);

                // 只有一個來源有貢獻時直接取值,避免 gamma 來回的浮點誤差
                int nz = 0; float only = 0.0f;
                if (vr > 0.0f) { ++nz; only = vr; }
                if (vg > 0.0f) { ++nz; only = vg; }
                if (vb > 0.0f) { ++nz; only = vb; }
                ov[d] = (nz <= 1) ? only
                                  : gl.Inv(gl.Fwd(vr) + gl.Fwd(vg) + gl.Fwd(vb));
            }
            if (ov[0] > 255.0f || ov[1] > 255.0f || ov[2] > 255.0f) ++over;
            out[o + 0] = Quant(ov[2], rm);   // BGR
            out[o + 1] = Quant(ov[1], rm);
            out[o + 2] = Quant(ov[0], rm);
        }
    }
    return { over, hiIn };
}

// 產生純色輸入,用來做自我驗證
static void MakeUniform(int w, int h, int r, int g, int b, InImage& img) {
    img.w = w; img.h = h;
    img.bgr.assign(static_cast<size_t>(w) * h * 3, 0);
    for (size_t i = 0; i + 2 < img.bgr.size(); i += 3) {
        img.bgr[i + 0] = static_cast<uint8_t>(b);
        img.bgr[i + 1] = static_cast<uint8_t>(g);
        img.bgr[i + 2] = static_cast<uint8_t>(r);
    }
}

// ===================== 診斷 =====================
static void PrintStats(const CompMaps& M, const std::vector<PlaneStat>* pre) {
    std::printf("%-10s %12s %12s %12s %8s %8s\n",
                "plane", "min", "max", "mean", "zero%", ">255");
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const int lv = id / 9, s = (id % 9) / 3, d = id % 3;
        char name[32];
        std::snprintf(name, sizeof(name), "GL%s%c%c", GL_TAG[lv], CH_TAG[s], CH_TAG[d]);

        double mn, mx, mean; size_t zero, over;
        if (pre && !(*pre)[id].missing) {
            const PlaneStat& st = (*pre)[id];
            mn = st.mn; mx = st.mx; mean = st.sum / M.npix; zero = st.zero; over = st.over;
        } else {
            const Val* P = M.base + static_cast<size_t>(id) * M.npix;
            mn = 1e30; mx = -1e30; double sum = 0.0; zero = 0; over = 0;
            for (size_t p = 0; p < M.npix; ++p) {
                const double v = P[p];
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                sum += v;
                if (v == 0.0)  ++zero;
                if (v > 255.0) ++over;
            }
            mean = sum / M.npix;
        }
        std::printf("%-10s %12.5f %12.5f %12.5f %7.2f%% %8zu\n",
                    name, mn, mx, mean, 100.0 * zero / M.npix, over);
    }
}

static void Probe(const CompMaps& M, int row, int col, int gray, RoundMode rm) {
    if (row < 0 || row >= M.rows || col < 0 || col >= M.cols) {
        std::cerr << "[ERROR] probe 座標超出範圍\n"; return;
    }
    const size_t p = static_cast<size_t>(row) * M.cols + col;
    std::printf("pixel (row=%d, col=%d)  linear index = %zu\n\n", row, col, p);

    std::printf("%-6s", "GL");
    for (int s = 0; s < 3; ++s)
        for (int d = 0; d < 3; ++d) std::printf("%12c%c", CH_TAG[s], CH_TAG[d]);
    std::printf("\n");
    for (int lv = 0; lv < GL_COUNT; ++lv) {
        std::printf("%-6s", GL_TAG[lv]);
        for (int s = 0; s < 3; ++s)
            for (int d = 0; d < 3; ++d)
                std::printf("%13.5f", static_cast<double>(M.Plane(lv, s, d)[p]));
        std::printf("\n");
    }
    if (gray <= 0) return;

    const Blend bl = PickBlend(gray);
    std::printf("\ngray=%d -> lerp(GL%s, GL%s, t=%.6f)%s\n",
                gray, GL_TAG[bl.a], GL_TAG[bl.b], bl.t,
                bl.fromZero ? "   [由 0 拉線]" : (bl.t > 1.0f ? "   [外插]" : ""));
    for (int s = 0; s < 3; ++s) {
        std::printf("  %c%03d.bmp :", CH_TAG[s], gray);
        for (int d = 0; d < 3; ++d) {
            const float v = Mix(M.Plane(bl.a, s, d), M.Plane(bl.b, s, d), p, bl);
            std::printf("  %c=%10.5f ->%4u", CH_TAG[d], v, Quant(v, rm));
        }
        std::printf("\n");
    }
}

// ===================== Usage =====================
static void Usage(const char* exe) {
    std::cerr <<
        "Usage: " << exe << " (--csv-dir <dir> | --pack <file>) [options] [outFolder]\n"
        "\nSource:\n"
        "  --csv-dir <dir>   讀 63 個 GL<lvl><SRC><DST>.csv (TAB 分隔, level 三位補零)\n"
        "  --pack <file>     從二進位快取 mmap 載入\n"
        "  --make-pack <p>   打包後結束\n"
        "  --rows N          預設 " << DEFAULT_ROWS << "\n"
        "  --cols N          預設 " << DEFAULT_COLS << "\n"
        "\nRender:\n"
        "  --color R|G|B|all 預設 all\n"
        "  --gray N          1..255;省略則掃全部 7 個 GL\n"
        "  --round trunc|nearest   預設 trunc (與上游 BMP 一致)\n"
        "  --clamp out|load        預設 out (只在寫 8-bit 時截)\n"
        "\nApply (逐像素補償):\n"
        "  --in <bmp>        輸入目標影像 (必須 1036x660, 24/32bpp)\n"
        "  --out <bmp>       輸出路徑 (預設 comp_out.bmp)\n"
        "  --gamma G         線性光合成用的 gamma (預設 2.2)\n"
        "  --test-uniform R G B   以純色當輸入,做自我驗證\n"
        "\nFramebuffer 直顯:\n"
        "  --fb              渲染後直接寫入 framebuffer\n"
        "  --serve           常駐: 資料只讀一次, stdin 每行即時顯示\n"
        "  --fbdev <path>    預設 /dev/fb0\n"
        "  --vt              顯示前把 console 切到圖形模式\n"
        "  --also-bmp        --fb 時順便存檔\n"
        "\nDiagnostics:\n"
        "  --stats           印每張平面的 min/max/mean/zero%/>255\n"
        "  --probe R C       印該 pixel 的 63 個值,配合 --gray 顯示內插結果\n"
        "\nLevels = { 24, 32, 64, 96, 128, 192, 224 }\n";
}

// ===================== Main =====================
int main(int argc, char* argv[]) {
    if (argc < 2) { Usage(argv[0]); return 1; }

    fs::path csvDir, packPath, makePack, outFolder = ".";
    int  rows = DEFAULT_ROWS, cols = DEFAULT_COLS;
    int  singleGray = 0;
    bool renderR = true, renderG = true, renderB = true;
    bool doStats = false;
    int  probeRow = -1, probeCol = -1;
    RoundMode rmode = RoundMode::Trunc;
    ClampWhen cwhen = ClampWhen::Out;
    fs::path inBmp, outBmp;
    int uniR = -1, uniG = -1, uniB = -1;
    bool fbMode = false, serveMode = false, alsoBmp = false, vtGraphics = false;
    std::string fbDev = "/dev/fb0";
    std::vector<std::string> positional;

    auto need = [&](int& i, const char* n) -> const char* {
        if (++i >= argc) { std::cerr << "[ERROR] " << n << " needs an argument.\n"; std::exit(1); }
        return argv[i];
    };

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if      (a == "--csv-dir")   csvDir   = need(i, "--csv-dir");
        else if (a == "--pack")      packPath = need(i, "--pack");
        else if (a == "--make-pack") makePack = need(i, "--make-pack");
        else if (a == "--rows")      rows = std::atoi(need(i, "--rows"));
        else if (a == "--cols")      cols = std::atoi(need(i, "--cols"));
        else if (a == "--stats")     doStats = true;
        else if (a == "--probe")   { probeRow = std::atoi(need(i, "--probe"));
                                     probeCol = std::atoi(need(i, "--probe")); }
        else if (a == "--gray") {
            singleGray = std::atoi(need(i, "--gray"));
            if (singleGray < 1 || singleGray > 255) {
                std::cerr << "[ERROR] --gray must be 1..255\n"; return 1; }
        }
        else if (a == "--round") {
            const std::string m = need(i, "--round");
            if      (m == "trunc")   rmode = RoundMode::Trunc;
            else if (m == "nearest") rmode = RoundMode::Nearest;
            else { std::cerr << "[ERROR] --round must be trunc|nearest\n"; return 1; }
        }
        else if (a == "--clamp") {
            const std::string m = need(i, "--clamp");
            if      (m == "out")  cwhen = ClampWhen::Out;
            else if (m == "load") cwhen = ClampWhen::Load;
            else { std::cerr << "[ERROR] --clamp must be out|load\n"; return 1; }
        }
        else if (a == "--color") {
            const std::string c = need(i, "--color");
            renderR = renderG = renderB = false;
            if      (c == "R" || c == "r") renderR = true;
            else if (c == "G" || c == "g") renderG = true;
            else if (c == "B" || c == "b") renderB = true;
            else if (c == "all" || c == "ALL") renderR = renderG = renderB = true;
            else { std::cerr << "[ERROR] --color must be R|G|B|all\n"; return 1; }
        }
        else if (a == "--fb")       fbMode = true;
        else if (a == "--serve")  { serveMode = true; fbMode = true; }
        else if (a == "--also-bmp") alsoBmp = true;
        else if (a == "--vt")       vtGraphics = true;
        else if (a == "--fbdev")    fbDev = need(i, "--fbdev");
        else if (a == "--in")    inBmp  = need(i, "--in");
        else if (a == "--out")   outBmp = need(i, "--out");
        else if (a == "--gamma") GAMMA  = static_cast<float>(std::atof(need(i, "--gamma")));
        else if (a == "--test-uniform") {
            uniR = std::atoi(need(i, "--test-uniform"));
            uniG = std::atoi(need(i, "--test-uniform"));
            uniB = std::atoi(need(i, "--test-uniform"));
        }
        else if (a == "-h" || a == "--help") { Usage(argv[0]); return 0; }
        else positional.push_back(a);
    }

    if (csvDir.empty() && packPath.empty()) {
        std::cerr << "[ERROR] 需要 --csv-dir 或 --pack\n\n"; Usage(argv[0]); return 1;
    }
    if (rows <= 0 || cols <= 0) { std::cerr << "[ERROR] rows/cols must be > 0\n"; return 1; }
    if (!positional.empty()) outFolder = positional[0];

    // --- 載入 ---
    CompMaps M;
    std::vector<PlaneStat> stats;
    bool clampedAtLoad = false;

    if (!packPath.empty()) {
        if (!LoadPack(packPath, M, clampedAtLoad)) return 10;
        if (clampedAtLoad && cwhen == ClampWhen::Out)
            std::cerr << "[WARN] pack 已於載入時 clamp,--clamp out 無法還原超界值\n";
    } else {
        const bool clampLoad = (cwhen == ClampWhen::Load);
        if (!LoadCsvDir(csvDir, rows, cols, clampLoad, M, stats)) return 11;
        clampedAtLoad = clampLoad;
    }

    if (!makePack.empty()) return SavePack(makePack, M, clampedAtLoad) ? 0 : 12;
    if (doStats)  { PrintStats(M, stats.empty() ? nullptr : &stats); return 0; }
    if (probeRow >= 0) { Probe(M, probeRow, probeCol, singleGray, rmode); return 0; }

    // ============ Framebuffer 直顯 ============
    if (fbMode) {
        InitBlendLut();
        GammaLut gl; gl.Init(GAMMA);

        Framebuffer fb;
        if (!fb.Open(fbDev.c_str())) return 40;

        int ttyfd = -1;
        if (vtGraphics) {
            ttyfd = ::open("/dev/tty0", O_RDWR);
            if (ttyfd >= 0) ioctl(ttyfd, KDSETMODE, KD_GRAPHICS);
            else std::cerr << "[WARN] --vt: cannot open /dev/tty0\n";
        }
        fb.Clear(0);

        std::vector<uint8_t> buf;
        InImage in;

        // kind: 'C'=單色補償圖  'U'=純色目標  'I'=影像檔
        auto build = [&](char kind, int src, int gray,
                         int r, int g, int b, const fs::path& img) -> bool {
            if (kind == 'C') { RenderToBGR(M, gray, src, rmode, buf); return true; }
            if (kind == 'I') { if (!ReadBMP(img, in)) return false; }
            else             { MakeUniform(M.cols, M.rows, r, g, b, in); }
            if (in.w != M.cols || in.h != M.rows) {
                std::cerr << "[ERROR] 尺寸不符:" << in.w << "x" << in.h
                          << " vs " << M.cols << "x" << M.rows << "\n";
                return false;
            }
            ApplyImage(M, in, gl, rmode, buf);
            return true;
        };

        if (serveMode) {
            std::cerr << "[SERVE] R|G|B <gray> / W <gray> / C <r> <g> <b> / I <bmp> / q\n";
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

                if (c == 'R' || c == 'G' || c == 'B') {
                    int v = 0;
                    if (!(iss >> v) || v < 1 || v > 255) { std::cout << "ERR arg" << std::endl; continue; }
                    ok = build('C', (c == 'R') ? 0 : (c == 'G') ? 1 : 2, v, 0, 0, 0, {});
                } else if (c == 'W') {
                    int v = 0;
                    if (!(iss >> v) || v < 0 || v > 255) { std::cout << "ERR arg" << std::endl; continue; }
                    ok = build('U', 0, 0, v, v, v, {});
                } else if (c == 'C') {
                    int r = 0, g = 0, b = 0;
                    if (!(iss >> r >> g >> b)) { std::cout << "ERR arg" << std::endl; continue; }
                    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
                        std::cout << "ERR range" << std::endl; continue; }
                    ok = build('U', 0, 0, r, g, b, {});
                } else if (c == 'I') {
                    std::string path;
                    if (!(iss >> path)) { std::cout << "ERR arg" << std::endl; continue; }
                    ok = build('I', 0, 0, 0, 0, 0, path);
                } else { std::cout << "ERR cmd" << std::endl; continue; }

                if (!ok) { std::cout << "ERR build" << std::endl; continue; }
                fb.Blit(buf, M.cols, M.rows);
                const auto t1 = std::chrono::steady_clock::now();
                std::cout << "OK " << line << " ("
                          << std::chrono::duration<double, std::milli>(t1 - t0).count()
                          << " ms)" << std::endl;
            }
            if (ttyfd >= 0) { ioctl(ttyfd, KDSETMODE, KD_TEXT); ::close(ttyfd); }
        } else {
            char kind; int src = 0, gv = 0;
            char nm[64];
            if (!inBmp.empty()) {
                kind = 'I';
                std::snprintf(nm, sizeof(nm), "fb_image.bmp");
            } else if (uniR >= 0) {
                kind = 'U';
                std::snprintf(nm, sizeof(nm), "fb_%03d_%03d_%03d.bmp", uniR, uniG, uniB);
            } else {
                kind = 'C';
                const int n = (renderR?1:0) + (renderG?1:0) + (renderB?1:0);
                if (n != 1) std::cerr << "[WARN] --fb 請給單一 --color,改用 R\n";
                else src = renderR ? 0 : (renderG ? 1 : 2);
                gv = (singleGray > 0) ? singleGray : 128;
                if (singleGray <= 0) std::cerr << "[WARN] 未指定 --gray,預設 128\n";
                std::snprintf(nm, sizeof(nm), "%c%03d.bmp", CH_TAG[src], gv);
            }

            const auto t0 = std::chrono::steady_clock::now();
            if (!build(kind, src, gv, uniR, uniG, uniB, inBmp)) return 17;
            fb.Blit(buf, M.cols, M.rows);
            const auto t1 = std::chrono::steady_clock::now();
            std::printf("[FB] shown in %.2f ms\n",
                        std::chrono::duration<double, std::milli>(t1 - t0).count());

            if (alsoBmp) {
                const fs::path op = outBmp.empty() ? (outFolder / nm) : outBmp;
                std::error_code e2; fs::create_directories(op.parent_path(), e2);
                if (WriteBMP24(op, M.cols, M.rows, buf))
                    std::cout << "[FB] also wrote " << op.string() << "\n";
            }
            if (ttyfd >= 0) ::close(ttyfd);   // 單張刻意不還原 KD_TEXT,畫面留在螢幕上
        }

        fb.Close();
        return 0;
    }

    // ============ 逐像素補償 ============
    if (!inBmp.empty() || uniR >= 0) {
        InitBlendLut();
        GammaLut gl; gl.Init(GAMMA);

        InImage in;
        if (!inBmp.empty()) {
            if (!ReadBMP(inBmp, in)) return 15;
        } else {
            if (uniR < 0 || uniR > 255 || uniG < 0 || uniG > 255 || uniB < 0 || uniB > 255) {
                std::cerr << "[ERROR] --test-uniform 需三個 0..255 的值\n"; return 1;
            }
            MakeUniform(M.cols, M.rows, uniR, uniG, uniB, in);
            std::printf("[IN] uniform (%d, %d, %d)  %dx%d\n", uniR, uniG, uniB, in.w, in.h);
        }

        if (in.w != M.cols || in.h != M.rows) {
            std::cerr << "[ERROR] 尺寸不符:輸入 " << in.w << "x" << in.h
                      << ",補償圖 " << M.cols << "x" << M.rows << "\n";
            return 16;
        }

        if (outBmp.empty()) outBmp = "comp_out.bmp";
        if (outBmp.has_parent_path()) {
            std::error_code ec2; fs::create_directories(outBmp.parent_path(), ec2);
        }

        std::printf("[Apply] gamma=%.4f  round=%s  clamp=%s\n", GAMMA,
                    rmode == RoundMode::Trunc ? "trunc" : "nearest",
                    cwhen == ClampWhen::Out ? "out" : "load");

        std::vector<uint8_t> obuf;
        const auto ta = std::chrono::steady_clock::now();
        const ApplyStat as = ApplyImage(M, in, gl, rmode, obuf);
        const auto tb = std::chrono::steady_clock::now();

        if (!WriteBMP24(outBmp, M.cols, M.rows, obuf)) return 14;

        std::printf("  sat>255 : %zu (%.3f%%)\n", as.over, 100.0 * as.over / M.npix);
        std::printf("  in>224  : %zu (%.3f%%)  [外插區]\n", as.hiIn, 100.0 * as.hiIn / M.npix);
        std::printf("[Done] %lld ms -> %s\n",
                    static_cast<long long>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(tb - ta).count()),
                    outBmp.string().c_str());
        return 0;
    }

    // --- 輸出 BMP ---
    std::error_code ec;
    fs::create_directories(outFolder, ec);
    if (ec) { std::cerr << "[ERROR] mkdir " << outFolder.string()
                        << ": " << ec.message() << "\n"; return 13; }

    std::vector<int> grays;
    if (singleGray > 0) grays.push_back(singleGray);
    else for (int i = 0; i < GL_COUNT; ++i) grays.push_back(LEVELS[i]);

    std::printf("[Render] %dx%d  round=%s  clamp=%s\n", M.cols, M.rows,
                rmode == RoundMode::Trunc ? "trunc" : "nearest",
                cwhen == ClampWhen::Out ? "out" : "load");

    std::vector<uint8_t> buf;
    const auto t0 = std::chrono::steady_clock::now();
    int written = 0;

    for (int g : grays) {
        for (int s = 0; s < 3; ++s) {
            if ((s == 0 && !renderR) || (s == 1 && !renderG) || (s == 2 && !renderB)) continue;
            const RenderStat rs = RenderToBGR(M, g, s, rmode, buf);
            char name[64];
            std::snprintf(name, sizeof(name), "%c%03d.bmp", CH_TAG[s], g);
            if (!WriteBMP24(outFolder / name, M.cols, M.rows, buf)) return 14;
            ++written;
            std::printf("  %-12s  sat>255: %6zu (%.3f%%)   <0: %zu\n", name,
                        rs.over, 100.0 * rs.over / M.npix, rs.under);
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    std::printf("[Done] %d BMP, %lld ms -> %s\n", written,
                static_cast<long long>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()),
                outFolder.string().c_str());
    return 0;
}