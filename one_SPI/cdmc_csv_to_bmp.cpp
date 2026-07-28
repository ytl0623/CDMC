// cdmc_csv2bmp.cpp
//
// 讀取 63 個 GL{level}{SRC}{DST}.csv (TAB 分隔, float32),
// 依指定灰階做分段線性內插,輸出 24bpp BMP。
//
// 編譯 (Linux):
//   g++ -O3 -std=c++17 -fopenmp cdmc_csv2bmp.cpp -o cdmc_csv2bmp
//
// 用法:
//   ./cdmc_csv2bmp --csv-dir ./gl_csv --stats
//   ./cdmc_csv2bmp --csv-dir ./gl_csv --probe 0 0 --gray 224
//   ./cdmc_csv2bmp --csv-dir ./gl_csv --make-pack ./maps.pack
//   ./cdmc_csv2bmp --pack ./maps.pack --color B --gray 192 ./out
//   ./cdmc_csv2bmp --pack ./maps.pack --color all ./out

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
    return bl.fromZero ? A[p] * bl.t
                       : A[p] + (B[p] - A[p]) * bl.t;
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
    std::cerr 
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