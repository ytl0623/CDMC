// cdmc_csv_to_bmp.cpp
//
//   g++ -O3 -march=native -std=c++17 -fopenmp cdmc_csv_to_bmp.cpp -o cdmc_csv_to_bmp
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --make-pack ./maps.pack
//   ./cdmc_csv_to_bmp --pack ./maps.pack --play ./test --vt
//
// 用法:
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --stats
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --probe 0 0 --gray 224
//   ./cdmc_csv_to_bmp --csv-dir ../1036x660/GLcsv --make-pack ./maps.pack
//   ./cdmc_csv_to_bmp --pack ./maps.pack --color B --gray 192 ../1036x660/csv
//   ./cdmc_csv_to_bmp --pack ./maps.pack --in photo.jpg --out comp.bmp
//
//   sudo ./cdmc_csv_to_bmp --pack ./maps.pack --in auo.bmp --fb --vt --also-bmp
//   sudo ./cdmc_csv_to_bmp --pack ./maps.pack --play ./test --loop --vt 2>/tmp/play.log
//   sudo ./cdmc_csv_to_bmp --pack ./maps.pack --serve --vt
//       R 128 / G 224 / B 64 / W 128 / C 255 128 0 / I /path/any.mp4 / q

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

#include <cctype>
#include <cerrno>
#include <csignal>
#include <random>
#include <sstream>
#include <thread>

#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <linux/fb.h>
#include <linux/kd.h>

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

using Val   = float;
using Clock = std::chrono::steady_clock;

enum class RoundMode { Trunc, Nearest };
enum class ClampWhen { Load, Out };

inline int PlaneId(int lv, int src, int dst) { return lv * 9 + src * 3 + dst; }

static inline Clock::duration Sec(double s) {
    return std::chrono::duration_cast<Clock::duration>(
               std::chrono::duration<double>(s));
}
static inline double MsSince(const Clock::time_point& t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

// float -> 8bit。NaN / 負值 -> 0,>=255 -> 255。
inline uint8_t Quant(float v, RoundMode rm) {
    if (!(v > 0.0f))    return 0;
    if (v >= 255.0f)    return 255;
    const int i = (rm == RoundMode::Trunc) ? static_cast<int>(v)
                                           : static_cast<int>(v + 0.5f);
    return static_cast<uint8_t>(i);
}

// ===================== 中斷訊號 =====================
static volatile sig_atomic_t g_stop = 0;
static void OnSig(int) { g_stop = 1; }

static void InstallSignals() {
    struct sigaction sa{};
    sa.sa_handler = OnSig;
    sa.sa_flags   = 0;                 // 不要 SA_RESTART,讓 read() 能被打斷
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT,  &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);          // 關掉 ffmpeg pipe 時不要被砍
}

// ===================== Gamma (線性光合成) =====================
static float GAMMA = 2.2f;          // --gamma 可覆寫,預設 2.2

struct GammaLut {
    // 正向:驅動碼 -> 線性光,均勻取樣
    static constexpr int   N    = 8192;
    static constexpr float VMAX = 1024.0f;   // 涵蓋外插後的最大值 (實測上限 ~705)
    std::vector<float> fwd;

    // 反向:線性光 -> 驅動碼,sqrt 取樣 (暗部也夠密,且 sqrt 是硬體指令)
    static constexpr int   NI   = 4096;
    static constexpr float LMAX = 64.0f;     // >= Fwd(VMAX)*3
    std::vector<float> invLut;               // invLut[i] = Inv(LMAX*(i/NI)^2)

    float g = 2.2f, inv = 1.0f / 2.2f;

    void Init(float gamma) {
        if (!(gamma > 0.05f) || gamma > 10.0f) {
            std::cerr << "[WARN] gamma=" << gamma << " 不合理,改用 2.2\n";
            gamma = 2.2f;
        }
        g = gamma; inv = 1.0f / gamma;

        fwd.resize(N + 1);
        for (int i = 0; i <= N; ++i)
            fwd[i] = std::pow((VMAX * i / N) / 255.0f, g);

        invLut.resize(NI + 1);           // <<< 原版漏掉這段,Inv() 會越界
        for (int i = 0; i <= NI; ++i) {
            const float t = static_cast<float>(i) / NI;
            invLut[i] = 255.0f * std::pow(LMAX * t * t, inv);
        }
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
        if (L <= 0.0f)   return 0.0f;
        if (L >= LMAX)   return 255.0f * std::pow(L, inv);   // 保險用的慢路徑
        const float x = std::sqrt(L / LMAX) * NI;
        const int   i = static_cast<int>(x);
        return invLut[i] + (invLut[i + 1] - invLut[i]) * (x - i);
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
        if (map)     { munmap(map, maplen); map = nullptr; }
        if (fd >= 0) { ::close(fd); fd = -1; }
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
    const auto t0 = Clock::now();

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

    const double sec = std::chrono::duration<double>(Clock::now() - t0).count();

    double gmn = 1e30, gmx = -1e30;
    size_t tOver = 0, tUnder = 0, nMissing = 0;
    for (const auto& st : stats) {
        if (st.missing) { ++nMissing; continue; }
        gmn = std::min(gmn, st.mn);
        gmx = std::max(gmx, st.mx);
        tOver += st.over; tUnder += st.under;
    }
    std::printf("[CSV] %d planes (%zu missing), %.2f s, %.1f MiB\n",
                PLANE_COUNT, nMissing, sec,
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
    h.rows       = static_cast<uint32_t>(M.rows);
    h.cols       = static_cast<uint32_t>(M.cols);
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
    if (M.fd < 0) {
        std::cerr << "[ERROR] open pack: " << std::strerror(errno) << "\n"; return false; }
    struct stat stt{};
    if (fstat(M.fd, &stt) < 0) { std::cerr << "[ERROR] fstat failed\n"; return false; }
    M.maplen = static_cast<size_t>(stt.st_size);
    if (M.maplen < sizeof(PackHeader)) { std::cerr << "[ERROR] pack too small\n"; return false; }

    M.map = mmap(nullptr, M.maplen, PROT_READ, MAP_SHARED, M.fd, 0);
    if (M.map == MAP_FAILED) {
        M.map = nullptr; std::cerr << "[ERROR] mmap failed\n"; return false; }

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

    if (M.rows <= 0 || M.cols <= 0 ||
        M.maplen < sizeof(PackHeader) + M.npix * PLANE_COUNT * sizeof(Val)) {
        std::cerr << "[ERROR] pack 檔太短或尺寸不合法\n"; return false;
    }
    std::printf("[PACK] mmap %dx%d, %d planes%s\n", M.rows, M.cols, PLANE_COUNT,
                clampedAtLoad ? " (資料已於載入時 clamp)" : "");
    return true;
}

// ===================== BMP 輸出 (24bpp) =====================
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
    if (bgrTopDown.size() < static_cast<size_t>(width) * height * 3) {
        std::cerr << "[ERROR] WriteBMP24: 緩衝過小\n"; return false;
    }
    const int rowSize = ((width * 3 + 3) / 4) * 4;
    const int padding = rowSize - width * 3;

    BMPFileHeader fh; BMPInfoHeader ih;
    ih.biWidth     = width;
    ih.biHeight    = height;
    ih.biSizeImage = static_cast<uint32_t>(rowSize) * static_cast<uint32_t>(height);
    fh.bfSize      = 54 + ih.biSizeImage;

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

// ===================== 影像來源 (統一經由 ffmpeg) =====================
struct InImage {
    int w = 0, h = 0;
    std::vector<uint8_t> bgr;      // top-down, 3 bytes/pixel
};

// ffmpeg 是否可用 (回傳 false 代表 execvp 失敗)
static bool HaveFfmpeg() {
    const pid_t p = fork();
    if (p < 0) return true;                       // 無法判斷,當作有
    if (p == 0) {
        const int dn = ::open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, STDOUT_FILENO); dup2(dn, STDERR_FILENO); ::close(dn); }
        execlp("ffmpeg", "ffmpeg", "-version", static_cast<char*>(nullptr));
        _exit(127);
    }
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    return !(WIFEXITED(st) && WEXITSTATUS(st) == 127);
}

// fork 一支 ffmpeg,把 bgr24 rawvideo 從 pipe 讀進來。
// 縮放 / letterbox / fps 全部交給 ffmpeg,輸出保證是 w*h*3 bytes。
struct FfmpegSource {
    pid_t  pid = -1;
    int    fd  = -1;
    size_t frameBytes = 0;

    bool Open(const fs::path& file, int w, int h, double fps, int maxFrames) {
        Close();
        frameBytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 3;

        char vf[512];
        int n = std::snprintf(vf, sizeof(vf),
            "scale=%d:%d:force_original_aspect_ratio=decrease:flags=bicubic,"
            "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black", w, h, w, h);
        if (n < 0 || n >= static_cast<int>(sizeof(vf))) {
            std::cerr << "[ERROR] filter 字串過長\n"; return false; }
        if (fps > 0.0) {
            const int m = std::snprintf(vf + n, sizeof(vf) - n, ",fps=%.4f", fps);
            if (m < 0 || m >= static_cast<int>(sizeof(vf)) - n) {
                std::cerr << "[ERROR] filter 字串過長\n"; return false; }
        }

        // argv 必須在 fork 之前全部建好 (child 內不可再配置記憶體)
        std::vector<std::string> args = {
            "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error",
            "-i", file.string(), "-an", "-sn", "-vf", vf,
            "-pix_fmt", "bgr24", "-f", "rawvideo"
        };
        if (maxFrames > 0) {
            args.emplace_back("-frames:v");
            args.emplace_back(std::to_string(maxFrames));
        }
        args.emplace_back("-");

        std::vector<char*> av;
        av.reserve(args.size() + 1);
        for (auto& s : args) av.push_back(const_cast<char*>(s.c_str()));
        av.push_back(nullptr);

        int pfd[2];
        if (pipe(pfd) < 0) { std::perror("pipe"); return false; }

        pid = fork();
        if (pid < 0) {
            std::perror("fork"); ::close(pfd[0]); ::close(pfd[1]); return false; }
        if (pid == 0) {
            ::close(pfd[0]);
            dup2(pfd[1], STDOUT_FILENO);
            ::close(pfd[1]);
            const int dn = ::open("/dev/null", O_RDONLY);
            if (dn >= 0) { dup2(dn, STDIN_FILENO); ::close(dn); }
            signal(SIGPIPE, SIG_DFL);          // 讓 ffmpeg 在我們關 pipe 時自然結束
            execvp("ffmpeg", av.data());
            _exit(127);                        // 不可用 exit(),避免 flush 父行程的緩衝
        }
        ::close(pfd[1]);
        fd = pfd[0];
        return true;
    }

    // 讀滿一格;EOF 或錯誤回傳 false
    bool ReadFrame(std::vector<uint8_t>& buf) {
        if (fd < 0) return false;
        buf.resize(frameBytes);
        size_t got = 0;
        while (got < frameBytes) {
            const ssize_t r = ::read(fd, buf.data() + got, frameBytes - got);
            if (r > 0) { got += static_cast<size_t>(r); continue; }
            if (r < 0 && errno == EINTR) {
                if (g_stop) return false;      // 被 Ctrl-C 打斷就別再重試
                continue;
            }
            return false;
        }
        return true;
    }

    void Close() {
        if (fd >= 0) { ::close(fd); fd = -1; }   // 先關 pipe,ffmpeg 會吃到 SIGPIPE
        if (pid > 0) {
            ::kill(pid, SIGTERM);
            int st = 0;
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
            pid = -1;
        }
    }
    ~FfmpegSource() { Close(); }
};

// 解一格出來 (影片取第一格)。成功時 img 保證是 w*h*3
static bool DecodeFrame(const fs::path& file, int w, int h, InImage& img) {
    FfmpegSource src;
    if (!src.Open(file, w, h, 0.0, 1)) return false;
    img.w = w; img.h = h;
    if (!src.ReadFrame(img.bgr)) {
        std::cerr << "[ERROR] ffmpeg 解不出畫面: " << file.string()
                  << " (格式不支援 / 檔案損壞 / 沒安裝 ffmpeg)\n";
        return false;
    }
    std::printf("[IN] %s -> %dx%d bgr24\n", file.filename().string().c_str(), w, h);
    return true;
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
            std::cerr << "[ERROR] open " << dev << ": " << std::strerror(errno)
                      << " (需要 root 或 video group,且不能在 X/Wayland 下)\n";
            return false;
        }
        if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 ||
            ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0) {
            std::cerr << "[ERROR] FBIOGET_*SCREENINFO failed\n";
            ::close(fd); fd = -1; return false;
        }
        sw  = var.xres;
        sh  = var.yres;
        bpp = var.bits_per_pixel / 8;
        stride = fix.line_length;
        if (bpp < 1 || bpp > 4 || sw <= 0 || sh <= 0 || stride == 0) {
            std::cerr << "[ERROR] 不支援的 framebuffer 格式 ("
                      << var.bits_per_pixel << " bpp)\n";
            ::close(fd); fd = -1; return false;
        }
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

    // BGR top-down buffer -> 螢幕置中 (不縮放,超出就裁掉)
    void Blit(const std::vector<uint8_t>& bgr, int w, int h) {
        if (!mem) return;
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
    ~Framebuffer() { Close(); }
};

// console 圖形模式:離開時自動還原 (單張顯示可設 restore=false 把畫面留著)
struct VtGuard {
    int  fd = -1;
    bool restore = true;

    void Enter(bool enable) {
        if (!enable) return;
        fd = ::open("/dev/tty0", O_RDWR);
        if (fd >= 0) ioctl(fd, KDSETMODE, KD_GRAPHICS);
        else std::cerr << "[WARN] --vt: cannot open /dev/tty0: "
                       << std::strerror(errno) << "\n";
    }
    void Leave() {
        if (fd < 0) return;
        if (restore) ioctl(fd, KDSETMODE, KD_TEXT);
        ::close(fd); fd = -1;
    }
    ~VtGuard() { Leave(); }
};

// ===================== 播放清單 =====================
static const char* IMG_EXT[] = { ".jpg",".jpeg",".png",".bmp",".webp",".tif",".tiff" };
static const char* VID_EXT[] = { ".mp4",".mov",".mkv",".avi",".m4v",".webm" };

enum class MediaKind { None, Image, Video };

static MediaKind KindOf(const fs::path& p) {
    std::string e = p.extension().string();
    for (auto& c : e) c = static_cast<char>(std::tolower((unsigned char)c));
    for (auto x : IMG_EXT) if (e == x) return MediaKind::Image;
    for (auto x : VID_EXT) if (e == x) return MediaKind::Video;
    return MediaKind::None;
}

struct PlayItem { fs::path path; MediaKind kind; };

static std::vector<PlayItem> ScanFolder(const fs::path& dir, bool recurse) {
    std::vector<PlayItem> v;
    std::error_code ec;
    auto add = [&](const fs::path& p) {
        const MediaKind k = KindOf(p);
        if (k != MediaKind::None) v.push_back({ p, k });
    };
    if (recurse) {
        for (fs::recursive_directory_iterator it(dir,
                 fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) add(it->path());
    } else {
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) add(it->path());
    }
    std::sort(v.begin(), v.end(), [](const PlayItem& a, const PlayItem& b) {
        return a.path.filename().string() < b.path.filename().string(); });
    return v;
}

// ===================== 渲染:單通道補償圖 =====================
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
    if (in.bgr.size() < M.npix * 3) {
        std::cerr << "[ERROR] ApplyImage: 輸入緩衝過小 ("
                  << in.bgr.size() << " < " << M.npix * 3 << ")\n";
        return {};
    }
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

// ===================== 鍵盤 (non-blocking tty) =====================
struct RawTty {
    termios old{};
    bool on = false;

    void Enable() {
        if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &old) < 0) return;
        termios t = old;
        t.c_lflag &= ~(ICANON | ECHO);
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &t) == 0) on = true;
    }
    void Disable() { if (on) { tcsetattr(STDIN_FILENO, TCSANOW, &old); on = false; } }
    // 未進 raw 模式時一律回 0,避免 stdin 被重導時 read() 卡死
    int Poll() {
        if (!on) return 0;
        char c;
        return (::read(STDIN_FILENO, &c, 1) == 1) ? static_cast<unsigned char>(c) : 0;
    }
    ~RawTty() { Disable(); }
};

enum class Act { None, Next, Prev, Quit, Resync };

static Act PumpKeys(RawTty& tty) {
    const int k = tty.Poll();
    if (k == 0)   return Act::None;
    if (k == 'q') return Act::Quit;
    if (k == 'n') return Act::Next;
    if (k == 'b') return Act::Prev;
    if (k == ' ') {                                  // 暫停:定格在當前畫面
        for (;;) {
            if (g_stop) return Act::Quit;
            const int k2 = tty.Poll();
            if (k2 == ' ') return Act::Resync;
            if (k2 == 'q') return Act::Quit;
            if (k2 == 'n') return Act::Next;
            if (k2 == 'b') return Act::Prev;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    return Act::None;
}

// ===================== 模式一:資料夾輪播 =====================
static int RunSlideshow(const CompMaps& M, const GammaLut& gl, RoundMode rm,
                        Framebuffer& fb, const fs::path& dir,
                        double dwell, double fps, bool loop, bool shuffle,
                        bool recurse, bool noComp) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        std::cerr << "[ERROR] 不是資料夾: " << dir.string() << "\n"; return 41; }

    std::vector<PlayItem> items = ScanFolder(dir, recurse);
    if (items.empty()) {
        std::cerr << "[ERROR] " << dir.string() << " 內沒有可播放的檔案\n"; return 41; }
    if (!HaveFfmpeg()) {
        std::cerr << "[ERROR] 找不到 ffmpeg,無法解碼 (apt install ffmpeg)\n"; return 42; }

    const long n = static_cast<long>(items.size());
    std::printf("[PLAY] %ld 檔  fps=%.2f  dwell=%.1fs%s%s%s\n",
                n, fps, dwell, loop ? "  loop" : "",
                shuffle ? "  shuffle" : "", noComp ? "  [不補償]" : "");
    std::printf("[KEY]  n=下一個  b=上一個  space=暫停  q=離開\n");

    RawTty tty; tty.Enable();
    std::mt19937 rng(std::random_device{}());
    if (shuffle) std::shuffle(items.begin(), items.end(), rng);

    std::vector<uint8_t> buf;
    InImage in; in.w = M.cols; in.h = M.rows;
    const auto frameDT = Sec(fps > 0.0 ? 1.0 / fps : 0.0);

    long idx = 0, consecutiveFail = 0;

    while (!g_stop) {
        const PlayItem& it = items[idx];
        const bool isVid = (it.kind == MediaKind::Video);
        long   step    = 1;
        size_t nf      = 0;
        size_t dropped = 0;
        double compMs  = 0.0;
        Act    act     = Act::None;

        FfmpegSource src;
        if (!src.Open(it.path, M.cols, M.rows, isVid ? fps : 0.0, isVid ? 0 : 1)) {
            std::cerr << "[WARN] 無法啟動解碼,跳過 "
                      << it.path.filename().string() << "\n";
        } else if (isVid) {
            auto next  = Clock::now();
            bool first = true;
            while (!g_stop) {
                act = PumpKeys(tty);
                if (act == Act::Resync) { next = Clock::now(); act = Act::None; }
                if (act != Act::None) break;

                if (!src.ReadFrame(in.bgr)) break;          // EOF

                if (first) { next = Clock::now(); first = false; }
                else if (frameDT.count() > 0 && Clock::now() > next + frameDT) {
                    ++dropped; next += frameDT; continue;   // 補償跟不上就整格丟掉
                }

                const auto c0 = Clock::now();
                if (noComp) buf = in.bgr;
                else        ApplyImage(M, in, gl, rm, buf);
                compMs += MsSince(c0);

                if (frameDT.count() > 0) {
                    std::this_thread::sleep_until(next);
                    next += frameDT;
                }
                fb.Blit(buf, M.cols, M.rows);
                ++nf;
            }
        } else {
            if (src.ReadFrame(in.bgr)) {
                const auto c0 = Clock::now();
                if (noComp) buf = in.bgr;
                else        ApplyImage(M, in, gl, rm, buf);
                compMs += MsSince(c0);
                fb.Blit(buf, M.cols, M.rows);
                nf = 1;

                auto until = Clock::now() + Sec(dwell);
                while (!g_stop && Clock::now() < until) {
                    act = PumpKeys(tty);
                    if (act == Act::Resync) {              // 解除暫停 -> 重新計時
                        until = Clock::now() + Sec(dwell);
                        act = Act::None;
                        continue;
                    }
                    if (act != Act::None) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
            } else {
                std::cerr << "[WARN] 解碼失敗,跳過 "
                          << it.path.filename().string() << "\n";
            }
        }
        src.Close();

        if (act == Act::Quit) g_stop = 1;
        if (act == Act::Prev) step = -1;

        std::printf("[PLAY] %3ld/%ld  %-28s %5zu frame  comp %6.2f ms/f  drop %zu\n",
                    idx + 1, n, it.path.filename().string().c_str(),
                    nf, nf ? compMs / nf : 0.0, dropped);
        std::fflush(stdout);

        // 全部檔案都解不出來時不要空轉
        consecutiveFail = (nf == 0) ? consecutiveFail + 1 : 0;
        if (consecutiveFail >= n) {
            std::cerr << "[ERROR] 連續 " << n << " 個檔案都無法播放,停止\n";
            tty.Disable();
            return 43;
        }

        idx += step;
        if (idx >= n) {
            if (!loop) break;
            idx = 0;
            if (shuffle) std::shuffle(items.begin(), items.end(), rng);
        } else if (idx < 0) {
            idx = loop ? n - 1 : 0;
        }
    }

    tty.Disable();
    return 0;
}

// ===================== 模式二:常駐 stdin 服務 =====================
static int RunServe(const CompMaps& M, const GammaLut& gl, RoundMode rm,
                    Framebuffer& fb) {
    std::cerr << "[SERVE] R|G|B <gray> / W <gray> / C <r> <g> <b> / I <file> / q\n";
    std::cout << "READY" << std::endl;

    std::vector<uint8_t> buf;
    InImage in;
    std::string line;

    while (!g_stop && std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string tok;
        if (!(iss >> tok)) continue;
        if (tok == "q" || tok == "quit" || tok == "exit") break;

        const char c = static_cast<char>(std::toupper((unsigned char)tok[0]));
        const auto t0 = Clock::now();
        bool ok = false;

        if (c == 'R' || c == 'G' || c == 'B') {
            int v = 0;
            if (!(iss >> v) || v < 1 || v > 255) { std::cout << "ERR arg" << std::endl; continue; }
            RenderToBGR(M, v, (c == 'R') ? 0 : (c == 'G') ? 1 : 2, rm, buf);
            ok = true;
        } else if (c == 'W' || c == 'C') {
            int r = 0, g = 0, b = 0;
            if (c == 'W') { if (!(iss >> r)) { std::cout << "ERR arg" << std::endl; continue; }
                            g = b = r; }
            else          { if (!(iss >> r >> g >> b)) { std::cout << "ERR arg" << std::endl; continue; } }
            if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
                std::cout << "ERR range" << std::endl; continue; }
            MakeUniform(M.cols, M.rows, r, g, b, in);
            ApplyImage(M, in, gl, rm, buf);
            ok = true;
        } else if (c == 'I') {
            std::string rest;
            std::getline(iss, rest);                       // 允許路徑含空白
            const size_t s = rest.find_first_not_of(" \t");
            if (s == std::string::npos) { std::cout << "ERR arg" << std::endl; continue; }
            rest = rest.substr(s, rest.find_last_not_of(" \t\r") - s + 1);
            if (DecodeFrame(rest, M.cols, M.rows, in)) {
                ApplyImage(M, in, gl, rm, buf);
                ok = true;
            }
        } else { std::cout << "ERR cmd" << std::endl; continue; }

        if (!ok) { std::cout << "ERR build" << std::endl; continue; }
        fb.Blit(buf, M.cols, M.rows);
        std::cout << "OK " << line << " (" << MsSince(t0) << " ms)" << std::endl;
    }
    return 0;
}

// ===================== 模式三:單張顯示 =====================
struct OnceReq {
    fs::path inFile;
    int  uniR = -1, uniG = -1, uniB = -1;
    int  src = 0, gray = 0;
    bool patternMode = false;     // 顯示單通道補償圖
    bool alsoBmp = false;
    fs::path outBmp, outFolder = ".";
};

static int ShowOnce(const CompMaps& M, const GammaLut& gl, RoundMode rm,
                    Framebuffer& fb, const OnceReq& req, bool& keepScreen) {
    std::vector<uint8_t> buf;
    InImage in;
    char nm[64];

    const auto t0 = Clock::now();

    if (req.patternMode) {
        RenderToBGR(M, req.gray, req.src, rm, buf);
        std::snprintf(nm, sizeof(nm), "%c%03d.bmp", CH_TAG[req.src], req.gray);
    } else {
        if (!req.inFile.empty()) {
            if (!DecodeFrame(req.inFile, M.cols, M.rows, in)) return 17;
            std::snprintf(nm, sizeof(nm), "fb_image.bmp");
        } else {
            MakeUniform(M.cols, M.rows, req.uniR, req.uniG, req.uniB, in);
            std::snprintf(nm, sizeof(nm), "fb_%03d_%03d_%03d.bmp",
                          req.uniR, req.uniG, req.uniB);
        }
        ApplyImage(M, in, gl, rm, buf);
    }

    fb.Blit(buf, M.cols, M.rows);
    std::printf("[FB] shown in %.2f ms\n", MsSince(t0));

    if (req.alsoBmp) {
        const fs::path op = req.outBmp.empty() ? (req.outFolder / nm) : req.outBmp;
        if (op.has_parent_path()) {
            std::error_code e2; fs::create_directories(op.parent_path(), e2); }
        if (WriteBMP24(op, M.cols, M.rows, buf))
            std::printf("[FB] also wrote %s\n", op.string().c_str());
    }
    keepScreen = true;            // 單張刻意不還原 KD_TEXT,畫面留在螢幕上
    return 0;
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
        "\nRender (輸出單通道補償圖):\n"
        "  --color R|G|B|all 預設 all\n"
        "  --gray N          1..255;省略則掃全部 7 個 GL\n"
        "  --round trunc|nearest   預設 trunc (與上游 BMP 一致)\n"
        "  --clamp out|load        預設 out (只在寫 8-bit 時截)\n"
        "\nApply (逐像素補償):\n"
        "  --in <file>       輸入目標;jpg/png/bmp/mp4/mov... 任何 ffmpeg 支援的格式\n"
        "                    尺寸自動縮放 + letterbox 到補償圖尺寸;影片取第一格\n"
        "  --out <bmp>       輸出路徑 (預設 comp_out.bmp)\n"
        "  --gamma G         線性光合成用的 gamma (預設 2.2)\n"
        "  --test-uniform R G B   以純色當輸入,做自我驗證\n"
        "\nFramebuffer 直顯:\n"
        "  --fb              渲染後直接寫入 framebuffer\n"
        "  --serve           常駐: 資料只讀一次, stdin 每行即時顯示\n"
        "  --play <dir>      輪播資料夾內的圖片/影片 (需要 ffmpeg)\n"
        "  --dwell S         靜態圖停留秒數 (預設 5)\n"
        "  --fps F           影片播放 fps (預設 30;0 = 全速不控時)\n"
        "  --loop            播完從頭\n"
        "  --shuffle         隨機順序\n"
        "  --recursive       含子資料夾\n"
        "  --no-comp         略過補償,直接顯示原畫面 (A/B 對照)\n"
        "  --fbdev <path>    預設 /dev/fb0\n"
        "  --vt              顯示前把 console 切到圖形模式\n"
        "  --also-bmp        --fb 單張時順便存檔\n"
        "\nDiagnostics:\n"
        "  --stats           印每張平面的 min/max/mean/zero%/>255\n"
        "  --probe R C       印該 pixel 的 63 個值,配合 --gray 顯示內插結果\n"
        "\nLevels = { 24, 32, 64, 96, 128, 192, 224 }\n";
}

// ===================== Main =====================
int main(int argc, char* argv[]) {
    if (argc < 2) { Usage(argv[0]); return 1; }

    fs::path csvDir, packPath, makePack, outFolder = ".";
    fs::path inFile, outBmp, playDir;
    int  rows = DEFAULT_ROWS, cols = DEFAULT_COLS;
    int  singleGray = 0;
    bool renderR = true, renderG = true, renderB = true;
    bool doStats = false;
    int  probeRow = -1, probeCol = -1;
    RoundMode rmode = RoundMode::Trunc;
    ClampWhen cwhen = ClampWhen::Out;
    int  uniR = -1, uniG = -1, uniB = -1;
    bool fbMode = false, serveMode = false, alsoBmp = false, vtGraphics = false;
    double dwell = 5.0, playFps = 30.0;
    bool loopPlay = false, shufflePlay = false, recursePlay = false, noComp = false;
    std::string fbDev = "/dev/fb0";
    std::vector<std::string> positional;

    auto need = [&](int& i, const char* n) -> const char* {
        if (++i >= argc) {
            std::cerr << "[ERROR] " << n << " needs an argument.\n"; std::exit(1); }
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
        else if (a == "--fb")        fbMode = true;
        else if (a == "--serve")   { serveMode = true; fbMode = true; }
        else if (a == "--play")    { playDir = need(i, "--play"); fbMode = true; }
        else if (a == "--dwell")     dwell   = std::atof(need(i, "--dwell"));
        else if (a == "--fps")       playFps = std::atof(need(i, "--fps"));
        else if (a == "--loop")      loopPlay = true;
        else if (a == "--shuffle")   shufflePlay = true;
        else if (a == "--recursive") recursePlay = true;
        else if (a == "--no-comp")   noComp = true;
        else if (a == "--also-bmp")  alsoBmp = true;
        else if (a == "--vt")        vtGraphics = true;
        else if (a == "--fbdev")     fbDev = need(i, "--fbdev");
        else if (a == "--in")        inFile = need(i, "--in");
        else if (a == "--out")       outBmp = need(i, "--out");
        else if (a == "--gamma")     GAMMA  = static_cast<float>(std::atof(need(i, "--gamma")));
        else if (a == "--test-uniform") {
            uniR = std::atoi(need(i, "--test-uniform"));
            uniG = std::atoi(need(i, "--test-uniform"));
            uniB = std::atoi(need(i, "--test-uniform"));
        }
        else if (a == "-h" || a == "--help") { Usage(argv[0]); return 0; }
        else positional.push_back(a);
    }

    if (csvDir.empty() && packPath.empty()) {
        std::cerr << "[ERROR] 需要 --csv-dir 或 --pack\n\n"; Usage(argv[0]); return 1; }
    if (rows <= 0 || cols <= 0) { std::cerr << "[ERROR] rows/cols must be > 0\n"; return 1; }
    if (!(dwell >= 0.0) || dwell > 3600.0) {
        std::cerr << "[ERROR] --dwell 需為 0..3600\n"; return 1; }
    if (!(playFps >= 0.0) || playFps > 240.0) {
        std::cerr << "[ERROR] --fps 需為 0..240\n"; return 1; }
    if (!playDir.empty() && serveMode) {
        std::cerr << "[WARN] --play 與 --serve 同時給定,採用 --play\n"; serveMode = false; }
    if (!positional.empty()) outFolder = positional[0];

    // --- 載入補償資料 ---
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

    if (!makePack.empty())  return SavePack(makePack, M, clampedAtLoad) ? 0 : 12;
    if (doStats)       { PrintStats(M, stats.empty() ? nullptr : &stats); return 0; }
    if (probeRow >= 0) { Probe(M, probeRow, probeCol, singleGray, rmode); return 0; }

    // ============ Framebuffer 直顯 ============
    if (fbMode) {
        InitBlendLut();
        GammaLut gl; gl.Init(GAMMA);
        InstallSignals();

        Framebuffer fb;
        if (!fb.Open(fbDev.c_str())) return 40;

        VtGuard vt;
        vt.Enter(vtGraphics);
        fb.Clear(0);

        int rc = 0;
        if (!playDir.empty()) {
            rc = RunSlideshow(M, gl, rmode, fb, playDir, dwell, playFps,
                              loopPlay, shufflePlay, recursePlay, noComp);
            fb.Clear(0);
        } else if (serveMode) {
            rc = RunServe(M, gl, rmode, fb);
        } else {
            OnceReq req;
            req.inFile    = inFile;
            req.uniR      = uniR; req.uniG = uniG; req.uniB = uniB;
            req.alsoBmp   = alsoBmp;
            req.outBmp    = outBmp;
            req.outFolder = outFolder;

            if (inFile.empty() && uniR < 0) {
                req.patternMode = true;
                const int n = (renderR?1:0) + (renderG?1:0) + (renderB?1:0);
                if (n != 1) std::cerr << "[WARN] --fb 請給單一 --color,改用 R\n";
                else req.src = renderR ? 0 : (renderG ? 1 : 2);
                req.gray = (singleGray > 0) ? singleGray : 128;
                if (singleGray <= 0) std::cerr << "[WARN] 未指定 --gray,預設 128\n";
            } else if (inFile.empty()) {
                if (uniR > 255 || uniG < 0 || uniG > 255 || uniB < 0 || uniB > 255) {
                    std::cerr << "[ERROR] --test-uniform 需三個 0..255 的值\n";
                    return 1;
                }
            }
            bool keep = false;
            rc = ShowOnce(M, gl, rmode, fb, req, keep);
            vt.restore = !keep;
        }

        vt.Leave();
        fb.Close();
        return rc;
    }

    // ============ 離線逐像素補償 -> BMP ============
    if (!inFile.empty() || uniR >= 0) {
        InitBlendLut();
        GammaLut gl; gl.Init(GAMMA);
        InstallSignals();

        InImage in;
        if (!inFile.empty()) {
            if (!DecodeFrame(inFile, M.cols, M.rows, in)) return 15;
        } else {
            if (uniR > 255 || uniG < 0 || uniG > 255 || uniB < 0 || uniB > 255) {
                std::cerr << "[ERROR] --test-uniform 需三個 0..255 的值\n"; return 1; }
            MakeUniform(M.cols, M.rows, uniR, uniG, uniB, in);
            std::printf("[IN] uniform (%d, %d, %d)  %dx%d\n", uniR, uniG, uniB, in.w, in.h);
        }

        if (outBmp.empty()) outBmp = "comp_out.bmp";
        if (outBmp.has_parent_path()) {
            std::error_code ec2; fs::create_directories(outBmp.parent_path(), ec2); }

        std::printf("[Apply] gamma=%.4f  round=%s  clamp=%s\n", GAMMA,
                    rmode == RoundMode::Trunc ? "trunc" : "nearest",
                    cwhen == ClampWhen::Out ? "out" : "load");

        std::vector<uint8_t> obuf;
        const auto ta = Clock::now();
        const ApplyStat as = ApplyImage(M, in, gl, rmode, obuf);
        const double ms = MsSince(ta);

        if (!WriteBMP24(outBmp, M.cols, M.rows, obuf)) return 14;

        std::printf("  sat>255 : %zu (%.3f%%)\n", as.over, 100.0 * as.over / M.npix);
        std::printf("  in>224  : %zu (%.3f%%)  [外插區]\n", as.hiIn, 100.0 * as.hiIn / M.npix);
        std::printf("[Done] %.0f ms -> %s\n", ms, outBmp.string().c_str());
        return 0;
    }

    // ============ 批次輸出單通道補償圖 ============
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
    const auto t0 = Clock::now();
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

    std::printf("[Done] %d BMP, %.0f ms -> %s\n", written, MsSince(t0),
                outFolder.string().c_str());
    return 0;
}