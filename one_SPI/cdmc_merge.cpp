// ============================================================================
//  cdmc_merge.cpp — 雙 panel CSV 合併補償
//
//  把兩個 (或多個) 1036x660 的 GLcsv 資料夾左右拼成 2072x660,
//  在合併後的座標上做補償, 輸出 BMP 或 pack。
//
//  g++ -O3 -march=native -std=c++17 -fopenmp cdmc_merge.cpp -o cdmc_merge
//    (Jetson / aarch64 請改 -mcpu=native)
//
//  ./cdmc_merge --tile ./1036x660/GLcsv --tile ./1036x660_2/GLcsv --white 200 --out w200.bmp
//  ./cdmc_merge --tile ./1036x660/GLcsv --tile ./1036x660_2/GLcsv --color all ./out
//  ./cdmc_merge --tile ./1036x660/GLcsv --tile ./1036x660_2/GLcsv --in pic.bmp --out comp.bmp
//  ./cdmc_merge --tile A --tile B --make-pack ./merged.pack
//      -> 之後: sudo ./cdmc --pack ./merged.pack --serve --vt
// ============================================================================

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
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace fs = std::filesystem;

// ============================================================================
// 規格常數 (與 cdmc.cpp 一致)
// ============================================================================
static constexpr int  GL_COUNT = 7;
static constexpr int  LEVELS[GL_COUNT] = { 24, 32, 64, 96, 128, 192, 224 };
static constexpr const char* GL_TAG[GL_COUNT] =
    { "024", "032", "064", "096", "128", "192", "224" };
static constexpr char CH_TAG[3]   = { 'R', 'G', 'B' };
static constexpr int  PLANE_COUNT = GL_COUNT * 9;      // 63

static constexpr int  TILE_ROWS = 660;
static constexpr int  TILE_COLS = 1036;

using Val    = float;
using Clock_ = std::chrono::steady_clock;

enum class RoundMode { Trunc, Nearest };
enum class ClampWhen { Load, Out };
enum class Layout    { Horizontal, Vertical };

inline int PlaneId(int lv, int src, int dst) { return lv * 9 + src * 3 + dst; }

static inline double MsSince(const Clock_::time_point& t) {
    return std::chrono::duration<double, std::milli>(Clock_::now() - t).count();
}

inline uint8_t Quant(float v, RoundMode rm) {
    if (!(v > 0.0f)) return 0;
    if (v >= 255.0f) return 255;
    const int i = (rm == RoundMode::Trunc) ? static_cast<int>(v)
                                           : static_cast<int>(v + 0.5f);
    return static_cast<uint8_t>(i);
}
static inline uint8_t Clamp8i(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static volatile sig_atomic_t g_stop = 0;
static void OnSig(int) { g_stop = 1; }

// ============================================================================
// Blend
// ============================================================================
struct Blend {
    int   a = 0, b = 0;
    float t = 0.0f;
    bool  fromZero = false;
};

static Blend PickBlend(int gray) {
    Blend bl;
    if (gray <= 0) {
        bl.a = bl.b = 0; bl.t = 0.0f; bl.fromZero = true;
    } else if (gray < LEVELS[0]) {
        bl.a = bl.b = 0; bl.t = float(gray) / float(LEVELS[0]); bl.fromZero = true;
    } else {
        bl.a = GL_COUNT - 2; bl.b = GL_COUNT - 1;
        for (int i = 0; i < GL_COUNT - 1; ++i)
            if (gray <= LEVELS[i + 1]) { bl.a = i; bl.b = i + 1; break; }
        bl.t = float(gray - LEVELS[bl.a]) / float(LEVELS[bl.b] - LEVELS[bl.a]);
    }
    return bl;
}

// ============================================================================
// DG (輸入灰階重映射) — 精簡版, 與 cdmc.cpp 檔案格式相容
// ============================================================================
static void DgSplit(const std::string& in, std::vector<std::string>& out) {
    out.clear();
    std::string cur;
    for (char c : in) {
        if (c == ',' || c == ';' || c == ':' || c == '\t' || c == ' ' || c == '\r') {
            if (!cur.empty()) { out.push_back(cur); cur.clear(); }
        } else cur.push_back(c);
    }
    if (!cur.empty()) out.push_back(cur);
}
static bool DgIsNumber(const std::string& s) {
    if (s.empty()) return false;
    char* e = nullptr;
    std::strtod(s.c_str(), &e);
    return e != s.c_str() && *e == '\0';
}

struct DgCols {
    int src = -1, r = -1, g = -1, b = -1, v = -1;
    bool Ok()     const { return src >= 0 && ((r >= 0 && g >= 0 && b >= 0) || v >= 0); }
    int  MaxIdx() const { return std::max(std::max(src, v), std::max(std::max(r, g), b)); }
};

static bool DgParseHeader(const std::vector<std::string>& tok, DgCols& c) {
    c = DgCols{};
    for (int i = 0; i < static_cast<int>(tok.size()); ++i) {
        std::string t;
        for (char ch : tok[i])
            if (std::isalnum((unsigned char)ch))
                t.push_back(static_cast<char>(std::toupper((unsigned char)ch)));
        if (t=="GL"||t=="IN"||t=="INPUT"||t=="GRAY"||t=="GREY"||t=="LEVEL"||
            t=="SRC"||t=="CODE"||t=="X")                          c.src = i;
        else if (t=="R"||t=="RED"  ||t=="DSTR"||t=="OUTR")        c.r = i;
        else if (t=="G"||t=="GREEN"||t=="DSTG"||t=="OUTG")        c.g = i;
        else if (t=="B"||t=="BLUE" ||t=="DSTB"||t=="OUTB")        c.b = i;
        else if (t=="V"||t=="VAL"  ||t=="VALUE"||t=="DST"||
                 t=="OUT"||t=="Y")                                c.v = i;
    }
    return c.Ok();
}

struct DgLut {
    uint8_t     map[3][256];
    bool        active[3] = { false, false, false };
    bool        any = false;
    std::string source = "identity";

    DgLut() { Identity(); }

    void Identity() {
        for (int s = 0; s < 3; ++s) {
            for (int i = 0; i < 256; ++i) map[s][i] = static_cast<uint8_t>(i);
            active[s] = false;
        }
        any = false; source = "identity";
    }
    inline int At(int ch, int v) const { return map[ch][v & 0xFF]; }

    void ApplyAnchors(int ch, std::vector<std::pair<int,int>> a, bool interp) {
        std::sort(a.begin(), a.end());
        a.erase(std::unique(a.begin(), a.end(),
                [](const std::pair<int,int>& x, const std::pair<int,int>& y) {
                    return x.first == y.first; }), a.end());
        if (a.empty()) return;
        for (const auto& kv : a) map[ch][kv.first] = Clamp8i(kv.second);
        if (!interp) return;
        for (size_t k = 0; k + 1 < a.size(); ++k) {
            const int x0 = a[k].first, y0 = a[k].second;
            const int x1 = a[k+1].first, y1 = a[k+1].second;
            for (int x = x0 + 1; x < x1; ++x) {
                const double t = double(x - x0) / double(x1 - x0);
                map[ch][x] = Clamp8i(static_cast<int>(std::lround(y0 + (y1 - y0) * t)));
            }
        }
        const int d0 = a.front().second - a.front().first;
        for (int x = 0; x < a.front().first; ++x) map[ch][x] = Clamp8i(x + d0);
        const int d1 = a.back().second - a.back().first;
        for (int x = a.back().first + 1; x < 256; ++x) map[ch][x] = Clamp8i(x + d1);
    }

    void Finish(const std::string& src) {
        any = false;
        for (int s = 0; s < 3; ++s) {
            active[s] = false;
            for (int i = 0; i < 256; ++i) if (map[s][i] != i) { active[s] = true; break; }
            any = any || active[s];
        }
        source = src;
        std::printf("[DG] %s   R=%s  G=%s  B=%s\n", src.c_str(),
                    active[0]?"on":"id", active[1]?"on":"id", active[2]?"on":"id");
        for (int s = 0; s < 3; ++s) {
            if (!active[s]) continue;
            int nonMono = 0;
            for (int i = 1; i < 256; ++i) if (map[s][i] < map[s][i-1]) ++nonMono;
            std::printf("[DG]   %c: 0->%u  24->%u  128->%u  224->%u  255->%u\n",
                        CH_TAG[s], map[s][0], map[s][24], map[s][128],
                        map[s][224], map[s][255]);
            if (nonMono)
                std::cerr << "[WARN] DG " << CH_TAG[s] << " 非單調 (" << nonMono << " 處)\n";
        }
    }

    bool LoadInline(const std::string& s, int chMask, bool interp) {
        std::string t = s;
        for (auto& c : t) if (c == ',' || c == ';' || c == ':' || c == '\t') c = ' ';
        std::istringstream iss(t);
        std::vector<std::pair<int,int>> a;
        int x, y;
        while (iss >> x) {
            if (!(iss >> y)) { std::cerr << "[ERROR] --dg-map: 數值須成對\n"; return false; }
            if (x < 0 || x > 255) { std::cerr << "[ERROR] --dg-map: " << x << " 超界\n"; return false; }
            a.emplace_back(x, y);
        }
        if (a.empty()) { std::cerr << "[ERROR] --dg-map: 空\n"; return false; }
        for (int s = 0; s < 3; ++s) if (chMask & (1 << s)) ApplyAnchors(s, a, interp);
        Finish(source == "identity" ? "inline" : source + " +inline");
        return true;
    }

    bool LoadFile(const fs::path& p, bool interp) {
        std::ifstream ifs(p);
        if (!ifs) { std::cerr << "[ERROR] cannot open DG " << p.string() << "\n"; return false; }

        DgCols col; bool haveHeader = false;
        std::vector<std::vector<int>> rows;
        std::vector<std::string> tok;
        std::string ln;
        bool firstLine = true;

        while (std::getline(ifs, ln)) {
            if (firstLine) {
                if (ln.size() >= 3 && (unsigned char)ln[0]==0xEF &&
                    (unsigned char)ln[1]==0xBB && (unsigned char)ln[2]==0xBF) ln.erase(0,3);
                firstLine = false;
            }
            const size_t h = ln.find('#');  if (h  != std::string::npos) ln.erase(h);
            const size_t c2= ln.find("//"); if (c2 != std::string::npos) ln.erase(c2);
            DgSplit(ln, tok);
            if (tok.empty()) continue;

            bool numeric = true;
            for (const auto& t : tok) if (!DgIsNumber(t)) { numeric = false; break; }
            if (!numeric) {
                if (!haveHeader && rows.empty() && DgParseHeader(tok, col)) haveHeader = true;
                continue;
            }
            std::vector<int> v; v.reserve(tok.size());
            for (const auto& t : tok)
                v.push_back(static_cast<int>(std::lround(std::strtod(t.c_str(), nullptr))));
            rows.push_back(std::move(v));
        }
        if (rows.empty()) { std::cerr << "[ERROR] DG 檔沒有資料列\n"; return false; }

        Identity();
        std::vector<std::pair<int,int>> a[3];
        auto push = [&](int src, int dr, int dg, int db) -> bool {
            if (src < 0 || src > 255) { std::cerr << "[ERROR] DG src " << src << " 超界\n"; return false; }
            a[0].emplace_back(src, dr); a[1].emplace_back(src, dg); a[2].emplace_back(src, db);
            return true;
        };

        if (haveHeader) {
            const int need = col.MaxIdx() + 1;
            for (const auto& v : rows) {
                if (static_cast<int>(v.size()) < need) {
                    std::cerr << "[ERROR] DG 欄數不足\n"; return false; }
                const int s = v[col.src];
                if (col.v >= 0 && col.r < 0) { if (!push(s, v[col.v], v[col.v], v[col.v])) return false; }
                else                         { if (!push(s, v[col.r], v[col.g], v[col.b])) return false; }
            }
        } else {
            bool all4 = true, all2 = true;
            for (const auto& v : rows) { if (v.size()!=4) all4=false; if (v.size()!=2) all2=false; }
            if (all4)      { for (const auto& v : rows) if (!push(v[0],v[1],v[2],v[3])) return false; }
            else if (all2) { for (const auto& v : rows) if (!push(v[0],v[1],v[1],v[1])) return false; }
            else {
                std::vector<int> flat;
                for (const auto& v : rows) flat.insert(flat.end(), v.begin(), v.end());
                if (flat.size() == 768) {
                    for (int s = 0; s < 3; ++s)
                        for (int i = 0; i < 256; ++i) map[s][i] = Clamp8i(flat[s*256+i]);
                    Finish(p.filename().string()); return true;
                }
                if (flat.size() == 256) {
                    for (int s = 0; s < 3; ++s)
                        for (int i = 0; i < 256; ++i) map[s][i] = Clamp8i(flat[i]);
                    Finish(p.filename().string()); return true;
                }
                std::cerr << "[ERROR] DG 格式無法辨識 (" << flat.size() << " 值)\n";
                return false;
            }
        }
        for (int s = 0; s < 3; ++s) ApplyAnchors(s, std::move(a[s]), interp);
        Finish(p.filename().string());
        return true;
    }

    void Dump() const {
        std::printf("--- DG table (%s) ---\n%4s %5s %5s %5s\n", source.c_str(), "in","R","G","B");
        for (int i = 0; i < 256; ++i)
            std::printf("%4d %5u %5u %5u\n", i, map[0][i], map[1][i], map[2][i]);
    }
};

static DgLut g_dg;
static Blend g_blend[3][256];

static void InitBlendLut() {
    for (int s = 0; s < 3; ++s)
        for (int i = 0; i < 256; ++i) g_blend[s][i] = PickBlend(g_dg.At(s, i));
}
static inline const Blend& BlendOf(int ch, int gray) { return g_blend[ch][gray & 0xFF]; }

// ============================================================================
// Gamma — 線性光合成
// ============================================================================
static float GAMMA = 2.2f;

struct GammaLut {
    static constexpr int   N    = 8192;
    static constexpr float VMAX = 1024.0f;
    static constexpr int   NI   = 4096;
    static constexpr float LMAX = 64.0f;
    std::vector<float> fwd, invLut;
    float g = 2.2f, inv = 1.0f / 2.2f;

    void Init(float gamma) {
        if (!(gamma > 0.05f) || gamma > 10.0f) {
            std::cerr << "[WARN] gamma=" << gamma << " 不合理, 改用 2.2\n"; gamma = 2.2f; }
        g = gamma; inv = 1.0f / gamma;
        fwd.resize(N + 1);
        for (int i = 0; i <= N; ++i) fwd[i] = std::pow((VMAX * i / N) / 255.0f, g);
        invLut.resize(NI + 1);
        for (int i = 0; i <= NI; ++i) {
            const float t = static_cast<float>(i) / NI;
            invLut[i] = 255.0f * std::pow(LMAX * t * t, inv);
        }
    }
    inline float Fwd(float v) const {
        if (v <= 0.0f) return 0.0f;
        if (v >= VMAX) return std::pow(v / 255.0f, g);
        const float x = v * (N / VMAX);
        const int i = static_cast<int>(x);
        return fwd[i] + (fwd[i+1] - fwd[i]) * (x - i);
    }
    inline float Inv(float L) const {
        if (L <= 0.0f) return 0.0f;
        if (L >= LMAX) return 255.0f * std::pow(L, inv);
        const float x = std::sqrt(L / LMAX) * NI;
        const int i = static_cast<int>(x);
        return invLut[i] + (invLut[i+1] - invLut[i]) * (x - i);
    }
    inline float Add3(float a, float b, float c) const {
        int nz = 0; float only = 0.0f;
        if (a > 0.0f) { ++nz; only = a; }
        if (b > 0.0f) { ++nz; only = b; }
        if (c > 0.0f) { ++nz; only = c; }
        if (nz <= 1) return only;
        return Inv(Fwd(a) + Fwd(b) + Fwd(c));
    }
};

// ============================================================================
// BMP
// ============================================================================
struct InImage { int w = 0, h = 0; std::vector<uint8_t> bgr; };

#pragma pack(push, 1)
struct BMPFileHeader {
    uint16_t bfType{ 0x4D42 }; uint32_t bfSize{ 0 };
    uint16_t r1{ 0 }, r2{ 0 }; uint32_t bfOffBits{ 54 };
};
struct BMPInfoHeader {
    uint32_t biSize{ 40 }; int32_t biWidth{ 0 }, biHeight{ 0 };
    uint16_t biPlanes{ 1 }, biBitCount{ 24 };
    uint32_t biCompression{ 0 }, biSizeImage{ 0 };
    int32_t  xppm{ 2835 }, yppm{ 2835 };
    uint32_t biClrUsed{ 0 }, biClrImportant{ 0 };
};
struct DibCore {
    int32_t  width, height; uint16_t planes, bitCount;
    uint32_t compression, sizeImage; int32_t xppm, yppm;
    uint32_t clrUsed, clrImportant;
};
#pragma pack(pop)

static bool WriteBMP24(const fs::path& path, int width, int height,
                       const std::vector<uint8_t>& bgrTopDown) {
    if (width <= 0 || height <= 0) { std::cerr << "[ERROR] BMP 尺寸不合法\n"; return false; }
    if (bgrTopDown.size() < static_cast<size_t>(width) * height * 3) {
        std::cerr << "[ERROR] BMP 緩衝過小\n"; return false; }
    const int rowSize = ((width * 3 + 3) / 4) * 4;
    const int padding = rowSize - width * 3;

    BMPFileHeader fh; BMPInfoHeader ih;
    ih.biWidth = width; ih.biHeight = height;
    ih.biSizeImage = static_cast<uint32_t>(rowSize) * static_cast<uint32_t>(height);
    fh.bfSize = 54 + ih.biSizeImage;

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) { std::cerr << "[ERROR] cannot write " << path.string() << "\n"; return false; }
    ofs.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    ofs.write(reinterpret_cast<const char*>(&ih), sizeof(ih));
    const uint8_t pad[3] = { 0, 0, 0 };
    for (int y = height - 1; y >= 0; --y) {
        ofs.write(reinterpret_cast<const char*>(&bgrTopDown[static_cast<size_t>(y)*width*3]),
                  static_cast<std::streamsize>(width) * 3);
        if (padding) ofs.write(reinterpret_cast<const char*>(pad), padding);
    }
    return static_cast<bool>(ofs);
}

static bool ReadBMP(const fs::path& path, InImage& img, bool quiet) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    BMPFileHeader fh{};
    ifs.read(reinterpret_cast<char*>(&fh), sizeof(fh));
    if (!ifs || fh.bfType != 0x4D42) return false;
    uint32_t dibSize = 0;
    ifs.read(reinterpret_cast<char*>(&dibSize), 4);
    if (!ifs || dibSize < 40) return false;
    DibCore ih{};
    ifs.read(reinterpret_cast<char*>(&ih), sizeof(ih));
    if (!ifs || (ih.bitCount != 24 && ih.bitCount != 32)) return false;
    if (ih.compression != 0 && ih.compression != 3) return false;

    const bool topDown = (ih.height < 0);
    img.w = ih.width; img.h = topDown ? -ih.height : ih.height;
    if (img.w <= 0 || img.h <= 0) return false;

    const int bpp = ih.bitCount / 8;
    const size_t stride = ((static_cast<size_t>(img.w) * bpp + 3) / 4) * 4;
    img.bgr.assign(static_cast<size_t>(img.w) * img.h * 3, 0);
    std::vector<uint8_t> row(stride);
    ifs.seekg(fh.bfOffBits, std::ios::beg);
    if (!ifs) return false;
    for (int i = 0; i < img.h; ++i) {
        if (!ifs.read(reinterpret_cast<char*>(row.data()),
                      static_cast<std::streamsize>(stride))) return false;
        const int y = topDown ? i : (img.h - 1 - i);
        uint8_t* dst = img.bgr.data() + static_cast<size_t>(y) * img.w * 3;
        const uint8_t* s = row.data();
        for (int x = 0; x < img.w; ++x, dst += 3, s += bpp) {
            dst[0] = s[0]; dst[1] = s[1]; dst[2] = s[2];
        }
    }
    if (!quiet)
        std::printf("[IN] %s  %dx%d  %ubpp (原生)\n", path.filename().string().c_str(),
                    img.w, img.h, ih.bitCount);
    return true;
}

static void MakeUniform(int w, int h, int r, int g, int b, InImage& img) {
    img.w = w; img.h = h;
    img.bgr.assign(static_cast<size_t>(w) * h * 3, 0);
    for (size_t i = 0; i + 2 < img.bgr.size(); i += 3) {
        img.bgr[i+0] = static_cast<uint8_t>(b);
        img.bgr[i+1] = static_cast<uint8_t>(g);
        img.bgr[i+2] = static_cast<uint8_t>(r);
    }
}

static void ZoomIntBGR(std::vector<uint8_t>& buf, int& w, int& h, int z) {
    if (z <= 1 || w <= 0 || h <= 0) return;
    const int nw = w * z, nh = h * z;
    std::vector<uint8_t> out(static_cast<size_t>(nw) * nh * 3);
    for (int y = 0; y < nh; ++y) {
        const uint8_t* s = buf.data() + static_cast<size_t>(y / z) * w * 3;
        uint8_t* d = out.data() + static_cast<size_t>(y) * nw * 3;
        for (int x = 0; x < nw; ++x, d += 3) {
            const uint8_t* p = s + static_cast<size_t>(x / z) * 3;
            d[0]=p[0]; d[1]=p[1]; d[2]=p[2];
        }
    }
    buf.swap(out); w = nw; h = nh;
}

// ---- ffmpeg 解一格 (尺寸不符的輸入) ----
static bool DecodeOneFrame(const fs::path& file, int w, int h, InImage& img) {
    const size_t frameBytes = static_cast<size_t>(w) * h * 3;
    char vf[512];
    std::snprintf(vf, sizeof(vf),
        "scale=%d:%d:force_original_aspect_ratio=decrease:flags=bicubic,"
        "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black", w, h, w, h);

    std::vector<std::string> args = {
        "ffmpeg","-nostdin","-hide_banner","-loglevel","error",
        "-i", file.string(), "-an","-sn","-vf", vf,
        "-pix_fmt","bgr24","-f","rawvideo","-frames:v","1","-" };
    std::vector<char*> av;
    for (auto& s : args) av.push_back(const_cast<char*>(s.c_str()));
    av.push_back(nullptr);

    int pfd[2];
    if (pipe(pfd) < 0) { std::perror("pipe"); return false; }
    const pid_t pid = fork();
    if (pid < 0) { ::close(pfd[0]); ::close(pfd[1]); return false; }
    if (pid == 0) {
        ::close(pfd[0]); dup2(pfd[1], STDOUT_FILENO); ::close(pfd[1]);
        const int dn = ::open("/dev/null", O_RDONLY);
        if (dn >= 0) { dup2(dn, STDIN_FILENO); ::close(dn); }
        execvp("ffmpeg", av.data());
        _exit(127);
    }
    ::close(pfd[1]);
    img.w = w; img.h = h; img.bgr.resize(frameBytes);
    size_t got = 0;
    while (got < frameBytes) {
        const ssize_t r = ::read(pfd[0], img.bgr.data() + got, frameBytes - got);
        if (r > 0) { got += static_cast<size_t>(r); continue; }
        if (r < 0 && errno == EINTR) continue;
        break;
    }
    ::close(pfd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (got != frameBytes) {
        std::cerr << "[ERROR] ffmpeg 解不出畫面: " << file.string()
                  << " (沒裝 ffmpeg / 格式不支援)\n";
        return false;
    }
    std::printf("[IN] %s -> %dx%d bgr24 (ffmpeg)\n",
                file.filename().string().c_str(), w, h);
    return true;
}

static bool LoadFrame(const fs::path& file, int w, int h, InImage& img) {
    std::string e = file.extension().string();
    for (auto& c : e) c = static_cast<char>(std::tolower((unsigned char)c));
    if (e == ".bmp") {
        InImage tmp;
        if (ReadBMP(file, tmp, true)) {
            if (tmp.w == w && tmp.h == h) {
                img = std::move(tmp);
                std::printf("[IN] %s  %dx%d (原生, 未重取樣)\n",
                            file.filename().string().c_str(), w, h);
                return true;
            }
            std::cerr << "[WARN] " << file.filename().string() << " 為 " << tmp.w << "x"
                      << tmp.h << ", 與 " << w << "x" << h << " 不符, 改用 ffmpeg\n";
        }
    }
    return DecodeOneFrame(file, w, h, img);
}

// ============================================================================
// 合併後的 plane 來源
// ============================================================================
struct PlaneStat {
    double mn = 1e30, mx = -1e30, sum = 0.0;
    size_t zero = 0, over = 0, under = 0;
    bool   missing = false;
};

struct MergedPlanes {
    int    rows = 0, cols = 0;
    size_t npix = 0;
    std::vector<Val> owned;
    const Val* base = nullptr;
    bool clampedAtLoad = false;
    std::vector<PlaneStat> stats;

    inline float PlaneValue(size_t p, int lv, int src, int dst) const {
        return base[static_cast<size_t>(PlaneId(lv, src, dst)) * npix + p];
    }
    inline void Contrib3(size_t p, int src, const Blend& bl, float o[3]) const {
        const Val* pa = base + static_cast<size_t>(PlaneId(bl.a, src, 0)) * npix;
        if (bl.fromZero) { for (int d=0; d<3; ++d) o[d] = pa[d*npix + p] * bl.t; return; }
        if (bl.t == 0.0f) { for (int d=0; d<3; ++d) o[d] = pa[d*npix + p]; return; }
        const Val* pb = base + static_cast<size_t>(PlaneId(bl.b, src, 0)) * npix;
        if (bl.t == 1.0f) { for (int d=0; d<3; ++d) o[d] = pb[d*npix + p]; return; }
        for (int d = 0; d < 3; ++d) {
            const float va = pa[d*npix + p];
            o[d] = va + (pb[d*npix + p] - va) * bl.t;
        }
    }
};

struct CsvTile {
    fs::path dir;
    int      ox = 0, oy = 0;          // 在合併座標中的左上角
    std::vector<PlaneStat> stats;
};

// ---- 檢查 CSV 是不是 row-major (每列 cols 個值) ----
static int CsvFirstLineCount(const fs::path& p) {
    std::ifstream ifs(p);
    std::string ln;
    while (std::getline(ifs, ln)) {
        int n = 0; bool in = false;
        for (char c : ln) {
            const bool sep = (c==','||c=='\t'||c==';'||c==' '||c=='\r');
            if (sep) in = false;
            else if (!in) { in = true; ++n; }
        }
        if (n > 0) return n;
    }
    return -1;
}

// ---- 解析單一 CSV, 直接散佈到合併 plane 的正確位置 ----
static bool ParseCsvPlaneInto(const fs::path& p, int rows, int cols,
                              Val* dst, int dstStride, int ox, int oy,
                              bool clampLoad, PlaneStat& st) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) { std::cerr << "[ERROR] cannot open " << p.string() << "\n"; return false; }
    const std::streamsize n = ifs.tellg();
    ifs.seekg(0);
    std::vector<char> txt(static_cast<size_t>(n) + 1);
    if (n > 0 && !ifs.read(txt.data(), n)) {
        std::cerr << "[ERROR] read failed " << p.string() << "\n"; return false; }
    txt[static_cast<size_t>(n)] = '\0';

    const char* s = txt.data();
    const size_t need = static_cast<size_t>(rows) * cols;
    size_t k = 0;
    while (k < need) {
        while (*s=='\t'||*s==','||*s=='\n'||*s=='\r'||*s==' '||*s==';') ++s;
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

        // 逐列落到合併座標
        dst[static_cast<size_t>(oy + int(k / cols)) * dstStride + ox + int(k % cols)]
            = static_cast<Val>(v);
        ++k;
    }
    if (k != need) {
        std::cerr << "[ERROR] " << p.filename().string() << ": 解析到 " << k
                  << " 個值, 需要 " << need << "\n";
        return false;
    }
    return true;
}

static bool LoadTiles(std::vector<CsvTile>& tiles, int tRows, int tCols,
                      int outRows, int outCols, bool clampLoad, MergedPlanes& M) {
    const int nT = static_cast<int>(tiles.size());
    M.rows = outRows; M.cols = outCols;
    M.npix = static_cast<size_t>(outRows) * outCols;
    M.clampedAtLoad = clampLoad;

    // row-major 檢查 (只驗第一片的第一個檔)
    {
        char nm[64];
        std::snprintf(nm, sizeof(nm), "GL%s%c%c.csv", GL_TAG[0], CH_TAG[0], CH_TAG[0]);
        const int c = CsvFirstLineCount(tiles[0].dir / nm);
        if (c > 0 && c != tCols) {
            std::cerr << "[WARN] " << nm << " 第一列有 " << c << " 個值, 但 --cols="
                      << tCols << "\n"
                      << "       CSV 可能是轉置的; 若合併後左右錯亂請檢查此處\n";
        } else if (c > 0) {
            std::printf("[CSV] row-major 檢查通過 (每列 %d 值)\n", c);
        }
    }

    const double mib = double(M.npix) * PLANE_COUNT * sizeof(Val) / 1048576.0;
    std::printf("[CSV] %d tiles -> %dx%d, %d planes (%.1f MiB)\n",
                nT, M.cols, M.rows, PLANE_COUNT, mib);
    try { M.owned.assign(M.npix * PLANE_COUNT, Val(0)); }
    catch (const std::bad_alloc&) { std::cerr << "[ERROR] 記憶體不足\n"; return false; }
    M.base = M.owned.data();
    M.stats.assign(PLANE_COUNT, PlaneStat{});
    for (auto& t : tiles) t.stats.assign(PLANE_COUNT, PlaneStat{});

    std::vector<int> failed(PLANE_COUNT, 0);
    const auto t0 = Clock_::now();

#ifdef _OPENMP
#pragma omp parallel for schedule(dynamic)
#endif
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const int lv = id / 9, src = (id % 9) / 3, dst = id % 3;
        char name[64];
        std::snprintf(name, sizeof(name), "GL%s%c%c.csv", GL_TAG[lv], CH_TAG[src], CH_TAG[dst]);
        Val* plane = M.owned.data() + static_cast<size_t>(id) * M.npix;

        for (int t = 0; t < nT; ++t) {
            const fs::path p = tiles[t].dir / name;
            if (!fs::exists(p)) {
                tiles[t].stats[id].missing = true;
                tiles[t].stats[id].zero = static_cast<size_t>(tRows) * tCols;
                tiles[t].stats[id].mn = tiles[t].stats[id].mx = 0.0;
#ifdef _OPENMP
#pragma omp critical
#endif
                std::cerr << "[WARN] tile" << t << " 缺 " << name << " -> 該片全 0\n";
                continue;
            }
            if (!ParseCsvPlaneInto(p, tRows, tCols, plane, M.cols,
                                   tiles[t].ox, tiles[t].oy, clampLoad, tiles[t].stats[id]))
                failed[id] = 1;
        }
    }

    // 彙總各片統計
    for (int id = 0; id < PLANE_COUNT; ++id) {
        PlaneStat& g = M.stats[id];
        bool allMissing = true;
        for (const auto& t : tiles) {
            const PlaneStat& s = t.stats[id];
            if (s.missing) continue;
            allMissing = false;
            g.mn = std::min(g.mn, s.mn);
            g.mx = std::max(g.mx, s.mx);
            g.sum += s.sum; g.zero += s.zero; g.over += s.over; g.under += s.under;
        }
        g.missing = allMissing;
        if (allMissing) { g.mn = g.mx = 0.0; g.zero = M.npix; }
    }

    double gmn = 1e30, gmx = -1e30; size_t tOver = 0, tUnder = 0;
    for (const auto& st : M.stats) {
        if (st.missing) continue;
        gmn = std::min(gmn, st.mn); gmx = std::max(gmx, st.mx);
        tOver += st.over; tUnder += st.under;
    }
    std::printf("[CSV] %.2f s   全域值域 [%.4f, %.4f]  >255: %zu  <0: %zu  (%s)\n",
                std::chrono::duration<double>(Clock_::now() - t0).count(),
                gmn, gmx, tOver, tUnder, clampLoad ? "載入時已截斷" : "保留原值");

    for (int id = 0; id < PLANE_COUNT; ++id) if (failed[id]) return false;
    return true;
}

// ============================================================================
// 接縫診斷
// ============================================================================
static void ReportSeam(const std::vector<CsvTile>& tiles, int tRows, int tCols,
                       const MergedPlanes& M, Layout lay) {
    if (tiles.size() != 2) return;
    const double tileN = double(tRows) * tCols;

    std::printf("\n--- 兩片 plane 均值比較 ---\n");
    std::printf("%-10s %10s %10s %+10s %8s\n", "plane", "mean[0]", "mean[1]", "diff", "diff%");
    double worst = 0.0; char worstName[16] = "-";
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const PlaneStat& A = tiles[0].stats[id];
        const PlaneStat& B = tiles[1].stats[id];
        if (A.missing || B.missing) continue;
        const double mA = A.sum / tileN, mB = B.sum / tileN;
        const double d = mB - mA;
        const double pct = (std::fabs(mA) > 1e-6) ? 100.0 * d / mA : 0.0;
        const int lv = id / 9, s = (id % 9) / 3, t = id % 3;
        char nm[16];
        std::snprintf(nm, sizeof(nm), "GL%s%c%c", GL_TAG[lv], CH_TAG[s], CH_TAG[t]);
        std::printf("%-10s %10.4f %10.4f %+10.4f %+7.2f%%\n", nm, mA, mB, d, pct);
        if (std::fabs(pct) > std::fabs(worst)) { worst = pct; std::strcpy(worstName, nm); }
    }
    std::printf("最大差異: %s  %+.2f%%\n", worstName, worst);
    if (std::fabs(worst) > 3.0)
        std::cerr << "[WARN] 兩片基準相差超過 3%, 中央會有可見接縫\n";

    // 接縫兩側的實際欄 (列) 均值
    if (lay != Layout::Horizontal) return;
    const int xa = tCols - 1, xb = tCols;
    std::printf("\n--- 接縫欄均值 (x=%d | x=%d) ---\n", xa, xb);
    std::printf("%-10s %10s %10s %+10s\n", "plane", "left", "right", "jump");
    for (int lv = 0; lv < GL_COUNT; ++lv) {
        for (int s = 0; s < 3; ++s) {
            const int id = PlaneId(lv, s, s);       // 只看主對角 (RR/GG/BB)
            double sa = 0.0, sb = 0.0;
            const Val* pl = M.base + static_cast<size_t>(id) * M.npix;
            for (int y = 0; y < M.rows; ++y) {
                sa += pl[static_cast<size_t>(y) * M.cols + xa];
                sb += pl[static_cast<size_t>(y) * M.cols + xb];
            }
            sa /= M.rows; sb /= M.rows;
            char nm[16];
            std::snprintf(nm, sizeof(nm), "GL%s%c%c", GL_TAG[lv], CH_TAG[s], CH_TAG[s]);
            std::printf("%-10s %10.4f %10.4f %+10.4f\n", nm, sa, sb, sb - sa);
        }
    }
    std::printf("(片內相鄰欄本來就有 mura 起伏, 要看 jump 是否明顯大於片內波動)\n\n");
}

static void PrintStats(const MergedPlanes& M) {
    std::printf("%-10s %12s %12s %12s %8s %8s\n",
                "plane", "min", "max", "mean", "zero%", ">255");
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const int lv = id / 9, s = (id % 9) / 3, d = id % 3;
        char nm[16];
        std::snprintf(nm, sizeof(nm), "GL%s%c%c", GL_TAG[lv], CH_TAG[s], CH_TAG[d]);
        const PlaneStat& st = M.stats[id];
        std::printf("%-10s %12.5f %12.5f %12.5f %7.2f%% %8zu\n",
                    nm, st.mn, st.mx, st.sum / M.npix, 100.0 * st.zero / M.npix, st.over);
    }
}

static void Probe(const MergedPlanes& M, int row, int col, int gray, RoundMode rm) {
    if (row < 0 || row >= M.rows || col < 0 || col >= M.cols) {
        std::cerr << "[ERROR] probe 座標超出範圍\n"; return; }
    const size_t p = static_cast<size_t>(row) * M.cols + col;
    std::printf("pixel (row=%d, col=%d)  index=%zu\n\n", row, col, p);
    std::printf("%-6s", "GL");
    for (int s = 0; s < 3; ++s) for (int d = 0; d < 3; ++d)
        std::printf("%12c%c", CH_TAG[s], CH_TAG[d]);
    std::printf("\n");
    for (int lv = 0; lv < GL_COUNT; ++lv) {
        std::printf("%-6s", GL_TAG[lv]);
        for (int s = 0; s < 3; ++s) for (int d = 0; d < 3; ++d)
            std::printf("%13.5f", static_cast<double>(M.PlaneValue(p, lv, s, d)));
        std::printf("\n");
    }
    if (gray <= 0) return;
    for (int s = 0; s < 3; ++s) {
        const int dv = g_dg.At(s, gray);
        const Blend bl = BlendOf(s, gray);
        std::printf("\n%c: gray=%d", CH_TAG[s], gray);
        if (dv != gray) std::printf("  --DG--> %d", dv);
        std::printf("  -> lerp(GL%s, GL%s, t=%.6f)%s\n", GL_TAG[bl.a], GL_TAG[bl.b], bl.t,
                    bl.fromZero ? "  [由 0 拉線]" : (bl.t > 1.0f ? "  [外插]" : ""));
        float v[3];
        M.Contrib3(p, s, bl, v);
        std::printf("   ");
        for (int d = 0; d < 3; ++d)
            std::printf("  %c=%10.5f ->%4u", CH_TAG[d], v[d], Quant(v[d], rm));
        std::printf("\n");
    }
}

// ============================================================================
// pack 輸出 (與 cdmc.cpp 的 CDMCPK03 相容)
// ============================================================================
#pragma pack(push, 1)
struct PackHeader {
    char     magic[8];
    uint32_t rows, cols, valSize, planeCount, flags;
    int32_t  levels[GL_COUNT];
};
#pragma pack(pop)

static bool SavePack(const fs::path& p, const MergedPlanes& M) {
    PackHeader h{};
    std::memcpy(h.magic, "CDMCPK03", 8);
    h.rows = static_cast<uint32_t>(M.rows);
    h.cols = static_cast<uint32_t>(M.cols);
    h.valSize = sizeof(Val);
    h.planeCount = PLANE_COUNT;
    h.flags = M.clampedAtLoad ? 1u : 0u;
    for (int i = 0; i < GL_COUNT; ++i) h.levels[i] = LEVELS[i];

    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) { std::cerr << "[ERROR] cannot write pack\n"; return false; }
    ofs.write(reinterpret_cast<const char*>(&h), sizeof(h));
    ofs.write(reinterpret_cast<const char*>(M.base),
              static_cast<std::streamsize>(M.npix * PLANE_COUNT * sizeof(Val)));
    if (!ofs) { std::cerr << "[ERROR] pack write failed\n"; return false; }
    std::printf("[PACK] saved %s (%.1f MiB, %dx%d)\n", p.string().c_str(),
                (sizeof(h) + M.npix * PLANE_COUNT * sizeof(Val)) / 1048576.0,
                M.cols, M.rows);
    return true;
}

// ============================================================================
// 渲染
// ============================================================================
struct RenderStat { size_t over = 0, under = 0; };
struct ApplyStat  { size_t over = 0, hiIn = 0; bool ok = false; };

static RenderStat RenderChannel(const MergedPlanes& M, int gray, int src,
                                RoundMode rm, std::vector<uint8_t>& out) {
    const Blend bl = BlendOf(src, gray);
    out.resize(M.npix * 3);
    size_t over = 0, under = 0;
#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,under)
#endif
    for (int y = 0; y < M.rows; ++y) {
        size_t p = static_cast<size_t>(y) * M.cols, o = p * 3;
        float v[3];
        for (int x = 0; x < M.cols; ++x, ++p, o += 3) {
            M.Contrib3(p, src, bl, v);
            if (v[0]>255.f||v[1]>255.f||v[2]>255.f) ++over;
            if (v[0]<0.f  ||v[1]<0.f  ||v[2]<0.f)   ++under;
            out[o+0] = Quant(v[2], rm);   // BGR
            out[o+1] = Quant(v[1], rm);
            out[o+2] = Quant(v[0], rm);
        }
    }
    return { over, under };
}

static ApplyStat ApplyImage(const MergedPlanes& M, const InImage& in,
                            const GammaLut& gl, RoundMode rm,
                            std::vector<uint8_t>& out) {
    ApplyStat st;
    if (in.w != M.cols || in.h != M.rows) {
        std::cerr << "[ERROR] 尺寸不符 (" << in.w << "x" << in.h << " vs "
                  << M.cols << "x" << M.rows << ")\n";
        return st;
    }
    out.resize(M.npix * 3);
    size_t over = 0, hiIn = 0;
    const int topLv = LEVELS[GL_COUNT - 1];
#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,hiIn)
#endif
    for (int y = 0; y < M.rows; ++y) {
        size_t p = static_cast<size_t>(y) * M.cols, o = p * 3;
        float cr[3], cg[3], cb[3], ov[3];
        for (int x = 0; x < M.cols; ++x, ++p, o += 3) {
            const int tb = in.bgr[o+0], tg = in.bgr[o+1], tr = in.bgr[o+2];
            if (g_dg.At(0,tr) > topLv || g_dg.At(1,tg) > topLv ||
                g_dg.At(2,tb) > topLv) ++hiIn;
            M.Contrib3(p, 0, g_blend[0][tr], cr);
            M.Contrib3(p, 1, g_blend[1][tg], cg);
            M.Contrib3(p, 2, g_blend[2][tb], cb);
            for (int d = 0; d < 3; ++d) ov[d] = gl.Add3(cr[d], cg[d], cb[d]);
            if (ov[0]>255.f||ov[1]>255.f||ov[2]>255.f) ++over;
            out[o+0] = Quant(ov[2], rm);
            out[o+1] = Quant(ov[1], rm);
            out[o+2] = Quant(ov[0], rm);
        }
    }
    st.over = over; st.hiIn = hiIn; st.ok = true;
    return st;
}

static ApplyStat RenderUniform(const MergedPlanes& M, int r, int g, int b,
                               const GammaLut& gl, RoundMode rm,
                               std::vector<uint8_t>& out) {
    InImage in;
    MakeUniform(M.cols, M.rows, r, g, b, in);
    return ApplyImage(M, in, gl, rm, out);
}

static void RenderOri(int rows, int cols, int r, int g, int b,
                      std::vector<uint8_t>& out) {
    InImage img;
    MakeUniform(cols, rows, r, g, b, img);
    out.swap(img.bgr);
}

// ============================================================================
// Usage
// ============================================================================
static void Usage(const char* exe) {
    std::cerr <<
    "Usage: " << exe << " --tile <dirA> --tile <dirB> [內容] [輸出] [選項]\n"
    "\n來源:\n"
    "  --tile <dir>      GLcsv 資料夾, 可重複; 依給定順序排列\n"
    "  --rows N          單片列數 (預設 " << TILE_ROWS << ")\n"
    "  --cols N          單片欄數 (預設 " << TILE_COLS << ")\n"
    "  --vertical        改為上下堆疊 (預設左右並排)\n"
    "\n內容 (擇一, 預設 --color all):\n"
    "  --color R|G|B|all 單通道補償圖案\n"
    "  --gray N          1..255; 省略則掃全部 7 個 GL\n"
    "  --uniform R G B   均勻目標色 (線性光相加)\n"
    "  --white [N]       等同 --uniform N N N (預設 128)\n"
    "  --ori R G B       純色不補償 (基準畫面, 不套 DG)\n"
    "  --in <file>       任意影像/影片首格, 逐像素補償\n"
    "\nDG:\n"
    "  --dg <file>       dg.txt / dg.csv\n"
    "  --dg-map <list>   \"1:2,192:193\" (三通道共用)\n"
    "  --dg-map-r/-g/-b <list>\n"
    "  --dg-fill identity|interp   預設 identity\n"
    "  --dg-dump\n"
    "\n輸出:\n"
    "  [outFolder]       位置參數, 預設 .\n"
    "  --out <bmp>       單張輸出路徑\n"
    "  --make-pack <p>   輸出合併後的 CDMCPK03, 供 cdmc --pack 使用\n"
    "  --zoom N          整數倍最近鄰放大\n"
    "\n數值 / 診斷:\n"
    "  --gamma G         預設 2.2\n"
    "  --round trunc|nearest     預設 trunc\n"
    "  --clamp out|load          預設 out\n"
    "  --stats           印每張 plane 統計\n"
    "  --probe R C       印該 pixel 的 63 個值 (合併座標)\n"
    "  --no-seam         不印接縫診斷\n"
    "\n範例:\n"
    "  " << exe << " --tile ./1036x660/GLcsv --tile ./1036x660_2/GLcsv --white 200 --out w200.bmp\n"
    "  " << exe << " --tile ./1036x660/GLcsv --tile ./1036x660_2/GLcsv --color all ./out2072\n"
    "  " << exe << " --tile A --tile B --make-pack ./merged.pack\n";
}

// ============================================================================
// Main
// ============================================================================
int main(int argc, char* argv[]) {
    if (argc < 2) { Usage(argv[0]); return 1; }

    std::vector<fs::path> tileDirs;
    std::vector<std::string> positional;
    int  tRows = TILE_ROWS, tCols = TILE_COLS;
    Layout layout = Layout::Horizontal;

    enum class Content { Pattern, Uniform, Ori, InFile } content = Content::Pattern;
    bool colorGiven = false, uniformGiven = false, oriGiven = false;
    bool renderR = true, renderG = true, renderB = true;
    int  src = 0, gray = 0;
    int  uniR = -1, uniG = -1, uniB = -1;

    fs::path inFile, outBmp, outFolder = ".", makePack;
    fs::path dgFile;
    std::string dgInline, dgInlineR, dgInlineG, dgInlineB;
    bool dgInterp = false, dgDump = false;

    int  zoom = 1;
    RoundMode rmode = RoundMode::Trunc;
    ClampWhen cwhen = ClampWhen::Out;
    bool doStats = false, noSeam = false;
    int  probeRow = -1, probeCol = -1;

    auto need = [&](int& i, const char* n) -> const char* {
        if (++i >= argc) { std::cerr << "[ERROR] " << n << " needs an argument.\n"; std::exit(1); }
        return argv[i];
    };
    auto need3 = [&](int& i, const char* n, int& a, int& b, int& c) {
        a = std::atoi(need(i,n)); b = std::atoi(need(i,n)); c = std::atoi(need(i,n));
    };

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if      (a == "--tile")     tileDirs.push_back(need(i, "--tile"));
        else if (a == "--rows")     tRows = std::atoi(need(i, "--rows"));
        else if (a == "--cols")     tCols = std::atoi(need(i, "--cols"));
        else if (a == "--vertical") layout = Layout::Vertical;
        else if (a == "--color") {
            const std::string c = need(i, "--color");
            renderR = renderG = renderB = false;
            if      (c=="R"||c=="r") { renderR = true; src = 0; }
            else if (c=="G"||c=="g") { renderG = true; src = 1; }
            else if (c=="B"||c=="b") { renderB = true; src = 2; }
            else if (c=="all"||c=="ALL"||c=="All") renderR = renderG = renderB = true;
            else { std::cerr << "[ERROR] --color must be R|G|B|all\n"; return 1; }
            colorGiven = true;
        }
        else if (a == "--gray") {
            gray = std::atoi(need(i, "--gray"));
            if (gray < 1 || gray > 255) { std::cerr << "[ERROR] --gray 1..255\n"; return 1; }
        }
        else if (a == "--uniform") { need3(i, "--uniform", uniR, uniG, uniB); uniformGiven = true; }
        else if (a == "--white") {
            int v = 128;
            if (i + 1 < argc && argv[i+1][0] != '-') v = std::atoi(argv[++i]);
            uniR = uniG = uniB = v; uniformGiven = true;
        }
        else if (a == "--ori") {
            if (i + 3 < argc && argv[i+1][0] != '-') need3(i, "--ori", uniR, uniG, uniB);
            oriGiven = true;
        }
        else if (a == "--in")        inFile   = need(i, "--in");
        else if (a == "--out")       outBmp   = need(i, "--out");
        else if (a == "--make-pack") makePack = need(i, "--make-pack");
        else if (a == "--dg")        dgFile   = need(i, "--dg");
        else if (a == "--dg-map")    dgInline = need(i, "--dg-map");
        else if (a == "--dg-map-r")  dgInlineR= need(i, "--dg-map-r");
        else if (a == "--dg-map-g")  dgInlineG= need(i, "--dg-map-g");
        else if (a == "--dg-map-b")  dgInlineB= need(i, "--dg-map-b");
        else if (a == "--dg-dump")   dgDump   = true;
        else if (a == "--dg-fill") {
            const std::string m = need(i, "--dg-fill");
            if      (m=="identity"||m=="id") dgInterp = false;
            else if (m=="interp")            dgInterp = true;
            else { std::cerr << "[ERROR] --dg-fill must be identity|interp\n"; return 1; }
        }
        else if (a == "--zoom")  zoom = std::atoi(need(i, "--zoom"));
        else if (a == "--gamma") GAMMA = static_cast<float>(std::atof(need(i, "--gamma")));
        else if (a == "--round") {
            const std::string m = need(i, "--round");
            if      (m=="trunc")   rmode = RoundMode::Trunc;
            else if (m=="nearest") rmode = RoundMode::Nearest;
            else { std::cerr << "[ERROR] --round must be trunc|nearest\n"; return 1; }
        }
        else if (a == "--clamp") {
            const std::string m = need(i, "--clamp");
            if      (m=="out")  cwhen = ClampWhen::Out;
            else if (m=="load") cwhen = ClampWhen::Load;
            else { std::cerr << "[ERROR] --clamp must be out|load\n"; return 1; }
        }
        else if (a == "--stats")   doStats = true;
        else if (a == "--no-seam") noSeam = true;
        else if (a == "--probe") { probeRow = std::atoi(need(i,"--probe"));
                                   probeCol = std::atoi(need(i,"--probe")); }
        else if (a == "-h" || a == "--help") { Usage(argv[0]); return 0; }
        else positional.push_back(a);
    }

    if (!positional.empty()) outFolder = positional.front();

    if (tileDirs.size() < 2) {
        std::cerr << "[ERROR] 至少需要兩個 --tile\n\n"; Usage(argv[0]); return 1; }
    if (tRows <= 0 || tCols <= 0) { std::cerr << "[ERROR] rows/cols must be > 0\n"; return 1; }
    if (zoom < 1 || zoom > 16)    { std::cerr << "[ERROR] --zoom 1..16\n"; return 1; }
    for (const auto& d : tileDirs)
        if (!fs::is_directory(d)) {
            std::cerr << "[ERROR] 不是資料夾: " << d.string() << "\n"; return 2; }

    // ---- 決定內容 ----
    if      (!inFile.empty()) content = Content::InFile;
    else if (oriGiven)        content = Content::Ori;
    else if (uniformGiven)    content = Content::Uniform;
    else                      content = Content::Pattern;
    (void)colorGiven;

    if (content == Content::Uniform) {
        const int def = (gray > 0) ? gray : 128;
        if (uniR < 0) uniR = def;
        if (uniG < 0) uniG = def;
        if (uniB < 0) uniB = def;
        if (uniR>255||uniG>255||uniB>255) { std::cerr << "[ERROR] uniform 0..255\n"; return 1; }
    }
    if (content == Content::Ori) {
        if (uniR < 0) uniR = 0;
        if (uniG < 0) uniG = 0;
        if (uniB < 0) uniB = 0;
    }

    // ---- DG 必須在 InitBlendLut 之前 ----
    if (!dgFile.empty()    && !g_dg.LoadFile(dgFile, dgInterp))                return 5;
    if (!dgInline.empty()  && !g_dg.LoadInline(dgInline,  0b111, dgInterp))    return 5;
    if (!dgInlineR.empty() && !g_dg.LoadInline(dgInlineR, 0b001, dgInterp))    return 5;
    if (!dgInlineG.empty() && !g_dg.LoadInline(dgInlineG, 0b010, dgInterp))    return 5;
    if (!dgInlineB.empty() && !g_dg.LoadInline(dgInlineB, 0b100, dgInterp))    return 5;
    if (dgDump) g_dg.Dump();
    if (g_dg.any && content == Content::Ori)
        std::cerr << "[WARN] --ori 不套 DG\n";
    if (g_dg.any && !makePack.empty())
        std::cerr << "[WARN] --make-pack 存原始 plane, 不含 DG\n";

    InitBlendLut();
    GammaLut gl; gl.Init(GAMMA);
    signal(SIGINT, OnSig); signal(SIGTERM, OnSig);
    std::printf("[GAMMA] %.4f\n", GAMMA);

    // ---- 建立 tile 佈局 ----
    const int nT = static_cast<int>(tileDirs.size());
    std::vector<CsvTile> tiles(nT);
    int outRows, outCols;
    if (layout == Layout::Horizontal) {
        outRows = tRows; outCols = tCols * nT;
        for (int t = 0; t < nT; ++t) { tiles[t].dir = tileDirs[t]; tiles[t].ox = t * tCols; tiles[t].oy = 0; }
    } else {
        outRows = tRows * nT; outCols = tCols;
        for (int t = 0; t < nT; ++t) { tiles[t].dir = tileDirs[t]; tiles[t].ox = 0; tiles[t].oy = t * tRows; }
    }
    for (int t = 0; t < nT; ++t)
        std::printf("[TILE%d] %-40s @ (x=%d, y=%d)\n", t,
                    tiles[t].dir.string().c_str(), tiles[t].ox, tiles[t].oy);

    // ---- 載入 ----
    MergedPlanes M;
    if (!LoadTiles(tiles, tRows, tCols, outRows, outCols,
                   cwhen == ClampWhen::Load, M)) return 11;
    if (!noSeam) ReportSeam(tiles, tRows, tCols, M, layout);

    if (!makePack.empty()) return SavePack(makePack, M) ? 0 : 12;
    if (doStats)  { PrintStats(M); return 0; }
    if (probeRow >= 0) { Probe(M, probeRow, probeCol, gray, rmode); return 0; }

    // ---- 輸出 ----
    std::error_code ec;
    std::vector<uint8_t> buf;
    int w = M.cols, h = M.rows;
    char nm[128];

    auto finish = [&](const fs::path& path) -> int {
        if (zoom > 1) ZoomIntBGR(buf, w, h, zoom);
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
        if (!WriteBMP24(path, w, h, buf)) return 14;
        std::printf("[Done] %s (%dx%d)\n", path.string().c_str(), w, h);
        return 0;
    };

    if (content == Content::InFile) {
        InImage in;
        if (!LoadFrame(inFile, M.cols, M.rows, in)) return 15;
        std::printf("[Apply] gamma=%.4f  round=%s  DG=%s\n", GAMMA,
                    rmode == RoundMode::Trunc ? "trunc" : "nearest",
                    g_dg.any ? g_dg.source.c_str() : "off");
        const auto ta = Clock_::now();
        const ApplyStat as = ApplyImage(M, in, gl, rmode, buf);
        if (!as.ok) return 16;
        std::printf("  sat>255 : %zu (%.3f%%)\n", as.over, 100.0*as.over/M.npix);
        std::printf("  in>%d   : %zu (%.3f%%)\n", LEVELS[GL_COUNT-1], as.hiIn,
                    100.0*as.hiIn/M.npix);
        std::printf("[Apply] %.0f ms\n", MsSince(ta));
        std::snprintf(nm, sizeof(nm), "%s_comp.bmp", inFile.stem().string().c_str());
        return finish(outBmp.empty() ? (outFolder / nm) : outBmp);
    }

    if (content == Content::Uniform) {
        const ApplyStat as = RenderUniform(M, uniR, uniG, uniB, gl, rmode, buf);
        if (!as.ok) return 16;
        std::printf("  sat>255 : %zu (%.3f%%)   in>%d: %zu\n",
                    as.over, 100.0*as.over/M.npix, LEVELS[GL_COUNT-1], as.hiIn);
        if (uniR == uniG && uniG == uniB) std::snprintf(nm, sizeof(nm), "W%03d.bmp", uniR);
        else std::snprintf(nm, sizeof(nm), "Wr%03dg%03db%03d.bmp", uniR, uniG, uniB);
        return finish(outBmp.empty() ? (outFolder / nm) : outBmp);
    }

    if (content == Content::Ori) {
        RenderOri(M.rows, M.cols, uniR, uniG, uniB, buf);
        std::snprintf(nm, sizeof(nm), "ori_r%03d_g%03d_b%03d.bmp", uniR, uniG, uniB);
        return finish(outBmp.empty() ? (outFolder / nm) : outBmp);
    }

    // ---- Pattern: 批次輸出單通道補償圖案 ----
    fs::create_directories(outFolder, ec);
    if (ec && !fs::is_directory(outFolder)) {
        std::cerr << "[ERROR] mkdir " << outFolder.string() << ": " << ec.message() << "\n";
        return 13;
    }
    std::vector<int> grays;
    if (gray > 0) grays.push_back(gray);
    else for (int i = 0; i < GL_COUNT; ++i) grays.push_back(LEVELS[i]);

    std::printf("[Render] %dx%d  round=%s  zoom=%d  DG=%s\n", M.cols, M.rows,
                rmode == RoundMode::Trunc ? "trunc" : "nearest", zoom,
                g_dg.any ? g_dg.source.c_str() : "off");

    const auto t0 = Clock_::now();
    int written = 0;
    for (int gv : grays) {
        for (int s = 0; s < 3; ++s) {
            if ((s==0 && !renderR) || (s==1 && !renderG) || (s==2 && !renderB)) continue;
            const RenderStat rs = RenderChannel(M, gv, s, rmode, buf);
            w = M.cols; h = M.rows;
            if (zoom > 1) ZoomIntBGR(buf, w, h, zoom);
            std::snprintf(nm, sizeof(nm), "%c%03d.bmp", CH_TAG[s], gv);
            if (!WriteBMP24(outFolder / nm, w, h, buf)) return 14;
            ++written;
            std::printf("  %-12s (%dx%d)  DG %3d->%3d  sat>255: %6zu (%.3f%%)  <0: %zu\n",
                        nm, w, h, gv, g_dg.At(s, gv), rs.over,
                        100.0*rs.over/M.npix, rs.under);
        }
    }
    std::printf("[Done] %d BMP, %.0f ms -> %s\n", written, MsSince(t0),
                outFolder.string().c_str());
    return 0;
}