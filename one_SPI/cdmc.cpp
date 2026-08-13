//
//   補償資料來源二選一:
//     plane  表 : --csv-dir <dir>  /  --pack <file>       (63 x rows x cols float)
//     cluster表 : --bin <file>     /  --flash             (14-bit Index + 16384x21 Rule)
//
//   DG : 輸入灰階重映射, 每通道獨立 256 筆 (共 768), 作用在 Blend 之前
//
//   g++ -O3 -march=native -std=c++17 -fopenmp cdmc.cpp -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. -o cdmc
//
//   ./cdmc --csv-dir ./1036x660/GLcsv --make-pack ./maps.pack
//   ./cdmc --pack ./maps.pack --color all ./1036x660/csv
//   ./cdmc --bin  ./test.bin --color all ./1036x660/bin
//   ./cdmc --bin  ./test.bin --in ./test/auo.bmp --out comp.bmp
//   ./cdmc --bin  ./test.bin --dg ./dg.txt --in auo.bmp --out comp.bmp
//
//   sudo ./cdmc --pack ./maps.pack --play ./test --loop --vt
//   sudo ./cdmc --flash --serve --vt
//   sudo ./cdmc --fb --vt --show ./pics --delay 3000

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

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

#ifndef NO_FLASH
extern "C" {
#include "ftd2xx.h"
#include "libft4222.h"
}
#endif

#include <poll.h>
#include <linux/gpio.h>

namespace fs = std::filesystem;

// ============================================================================
// 規格常數
// ============================================================================
static constexpr int  GL_COUNT = 7;
static constexpr int  LEVELS[GL_COUNT] = { 24, 32, 64, 96, 128, 192, 224 };
static constexpr const char* GL_TAG[GL_COUNT] =
    { "024", "032", "064", "096", "128", "192", "224" };
static constexpr char CH_TAG[3]   = { 'R', 'G', 'B' };
static constexpr int  PLANE_COUNT = GL_COUNT * 9;      // 63

static constexpr int  DEFAULT_ROWS = 660;
static constexpr int  DEFAULT_COLS = 1036;

// cluster (BIN) 專用
static constexpr int  INDEX_BITS     = 14;
static constexpr int  RULE_ROWS      = 16384;          // 1 << 14
static constexpr int  RULE_COLS      = 21;             // 7 lv * 3 dst
static constexpr int  CHECKSUM_BYTES = 4;

#ifndef NO_FLASH
#define CMD_QUAD_READ_6B 0x6B
#define FLASH_CHUNK      32768
#endif

using Val   = float;
using Clock_ = std::chrono::steady_clock;

enum class RoundMode { Trunc, Nearest };
enum class ClampWhen { Load, Out };

inline int PlaneId(int lv, int src, int dst) { return lv * 9 + src * 3 + dst; }

static inline Clock_::duration Sec(double s) {
    return std::chrono::duration_cast<Clock_::duration>(std::chrono::duration<double>(s));
}
static inline double MsSince(const Clock_::time_point& t) {
    return std::chrono::duration<double, std::milli>(Clock_::now() - t).count();
}

// float -> 8bit。NaN / 負值 -> 0, >=255 -> 255。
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

// ============================================================================
// 中斷訊號
// ============================================================================
static volatile sig_atomic_t g_stop = 0;
static void OnSig(int) { g_stop = 1; }

static void InstallSignals() {
    struct sigaction sa{};
    sa.sa_handler = OnSig;
    sa.sa_flags   = 0;                  // 不要 SA_RESTART, 讓 read() 能被打斷
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT,  &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);           // 關掉 ffmpeg pipe 時不要被砍
}

// ============================================================================
// Blend — 灰階 -> (planeA, planeB, t) 的分段線性內插
//   gray < LEVELS[0]  : 由 0 拉線到 plane[0]
//   gray > LEVELS[6]  : 用最後兩點外插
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
        bl.a = GL_COUNT - 2; bl.b = GL_COUNT - 1;          // 預設: 外插
        for (int i = 0; i < GL_COUNT - 1; ++i)
            if (gray <= LEVELS[i + 1]) { bl.a = i; bl.b = i + 1; break; }
        bl.t = float(gray - LEVELS[bl.a]) / float(LEVELS[bl.b] - LEVELS[bl.a]);
    }
    return bl;
}

// ---- DG CSV/TXT 解析輔助 ----
// 分隔符: 逗號 / 分號 / 冒號 / TAB / 空白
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

// 表頭欄位對應
struct DgCols {
    int src = -1, r = -1, g = -1, b = -1, v = -1, ncol = 0;
    bool Ok() const { return src >= 0 && ((r >= 0 && g >= 0 && b >= 0) || v >= 0); }
    int  MaxIdx() const { return std::max(std::max(src, v), std::max(std::max(r, g), b)); }
};

static bool DgParseHeader(const std::vector<std::string>& tok, DgCols& c) {
    c = DgCols{};
    c.ncol = static_cast<int>(tok.size());
    for (int i = 0; i < c.ncol; ++i) {
        std::string t;
        for (char ch : tok[i])
            if (std::isalnum((unsigned char)ch))
                t.push_back(static_cast<char>(std::toupper((unsigned char)ch)));
        if (t == "GL"   || t == "IN"   || t == "INPUT" || t == "GRAY" ||
            t == "GREY" || t == "LEVEL"|| t == "SRC"   || t == "CODE" || t == "X")
            c.src = i;
        else if (t == "R" || t == "RED"   || t == "DSTR" || t == "OUTR") c.r = i;
        else if (t == "G" || t == "GREEN" || t == "DSTG" || t == "OUTG") c.g = i;
        else if (t == "B" || t == "BLUE"  || t == "DSTB" || t == "OUTB") c.b = i;
        else if (t == "V" || t == "VAL"   || t == "VALUE"||
                 t == "DST" || t == "OUT" || t == "Y")                   c.v = i;
    }
    return c.Ok();
}

// ============================================================================
// DG — 輸入灰階一對一重映射 (0..255 -> 0..255), 每通道獨立, 共 3 x 256 = 768 筆
//
//   作用位置: gray --DG--> PickBlend --> Contrib3
//   套用範圍: --in / --uniform / --white / --color / --play / serve 的 R G B W C I
//   不套用  : --ori (校正前基準畫面) / --show (純顯示) / --make-pack (存原始 plane)
// ============================================================================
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

    // 熱路徑: ch = 0/1/2 (R/G/B)
    inline int At(int ch, int v) const { return map[ch][v & 0xFF]; }

    // ---- 對單一通道寫入 anchor; interp = 未指定的點是否線性內插 ----
    void ApplyAnchors(int ch, std::vector<std::pair<int, int>> a, bool interp) {
        std::sort(a.begin(), a.end());
        a.erase(std::unique(a.begin(), a.end(),
                [](const std::pair<int,int>& x, const std::pair<int,int>& y) {
                    return x.first == y.first; }), a.end());
        if (a.empty()) return;

        for (const auto& kv : a) map[ch][kv.first] = Clamp8i(kv.second);
        if (!interp) return;

        for (size_t k = 0; k + 1 < a.size(); ++k) {
            const int x0 = a[k].first,     y0 = a[k].second;
            const int x1 = a[k + 1].first, y1 = a[k + 1].second;
            for (int x = x0 + 1; x < x1; ++x) {
                const double t = double(x - x0) / double(x1 - x0);
                map[ch][x] = Clamp8i(static_cast<int>(std::lround(y0 + (y1 - y0) * t)));
            }
        }
        // 兩端外側: 沿用最近錨點的位移量
        const int d0 = a.front().second - a.front().first;
        for (int x = 0; x < a.front().first; ++x) map[ch][x] = Clamp8i(x + d0);
        const int d1 = a.back().second - a.back().first;
        for (int x = a.back().first + 1; x < 256; ++x) map[ch][x] = Clamp8i(x + d1);
    }

    void Finish(const std::string& src) {
        any = false;
        for (int s = 0; s < 3; ++s) {
            active[s] = false;
            for (int i = 0; i < 256; ++i)
                if (map[s][i] != i) { active[s] = true; break; }
            any = any || active[s];
        }
        source = src;

        std::printf("[DG] %s   R=%s  G=%s  B=%s\n", src.c_str(),
                    active[0] ? "on" : "id",
                    active[1] ? "on" : "id",
                    active[2] ? "on" : "id");
        for (int s = 0; s < 3; ++s) {
            if (!active[s]) continue;
            int nonMono = 0, clipHi = 0, clipLo = 0;
            for (int i = 1; i < 256; ++i) if (map[s][i] <  map[s][i - 1]) ++nonMono;
            for (int i = 0; i < 255; ++i) if (map[s][i] == 255) ++clipHi;
            for (int i = 1; i < 256; ++i) if (map[s][i] == 0)   ++clipLo;
            std::printf("[DG]   %c: 0->%u  24->%u  128->%u  224->%u  255->%u\n",
                        CH_TAG[s], map[s][0], map[s][24], map[s][128],
                        map[s][224], map[s][255]);
            if (nonMono)
                std::cerr << "[WARN] DG " << CH_TAG[s] << " 非單調遞增 (" << nonMono
                          << " 處), 影像可能出現反轉或色帶\n";
            if (clipHi)
                std::cerr << "[WARN] DG " << CH_TAG[s] << " 有 " << clipHi
                          << " 個輸入被壓到 255, 高階失去層次\n";
            if (clipLo)
                std::cerr << "[WARN] DG " << CH_TAG[s] << " 有 " << clipLo
                          << " 個非零輸入被壓到 0, 暗部失去層次\n";
        }
    }

    // ---- inline: "1:2,192:193,200:202"; chMask bit0=R bit1=G bit2=B ----
    bool LoadInline(const std::string& s, int chMask, bool interp) {
        std::string t = s;
        for (auto& c : t) if (c == ',' || c == ';' || c == ':' || c == '\t') c = ' ';
        std::istringstream iss(t);
        std::vector<std::pair<int, int>> a;
        int x, y;
        while (iss >> x) {
            if (!(iss >> y)) { std::cerr << "[ERROR] --dg-map: 數值須成對\n"; return false; }
            if (x < 0 || x > 255) {
                std::cerr << "[ERROR] --dg-map: 來源 " << x << " 超出 0..255\n"; return false; }
            a.emplace_back(x, y);
        }
        if (a.empty()) { std::cerr << "[ERROR] --dg-map: 沒有解析到任何對應\n"; return false; }
        for (int s = 0; s < 3; ++s)
            if (chMask & (1 << s)) ApplyAnchors(s, a, interp);
        Finish(source == "identity" ? "inline" : source + " +inline");
        return true;
    }

    // ---- 檔案 (.csv / .txt) ----
    //   有表頭 : GL,R,G,B  或  GL,V  (欄位順序依表頭決定, 大小寫不拘)
    //   無表頭 : 4 欄/行 = src dstR dstG dstB
    //            2 欄/行 = src dst (三通道共用)
    //            768 值  = R256 + G256 + B256 完整表
    //            256 值  = 三通道共用完整表
    //   支援 # 與 // 註解、UTF-8 BOM、CRLF
    bool LoadFile(const fs::path& p, bool interp) {
        std::ifstream ifs(p);
        if (!ifs) { std::cerr << "[ERROR] cannot open DG file " << p.string() << "\n"; return false; }

        DgCols col;
        bool   haveHeader = false;
        std::vector<std::vector<int>> rows;
        std::vector<std::string> tok;
        std::string ln;
        int lineNo = 0, badLines = 0;
        bool firstLine = true;

        while (std::getline(ifs, ln)) {
            ++lineNo;
            if (firstLine) {                                  // 去 UTF-8 BOM
                if (ln.size() >= 3 && (unsigned char)ln[0] == 0xEF &&
                    (unsigned char)ln[1] == 0xBB && (unsigned char)ln[2] == 0xBF)
                    ln.erase(0, 3);
                firstLine = false;
            }
            const size_t h  = ln.find('#');   if (h  != std::string::npos) ln.erase(h);
            const size_t c2 = ln.find("//");  if (c2 != std::string::npos) ln.erase(c2);

            DgSplit(ln, tok);
            if (tok.empty()) continue;

            bool numeric = true;
            for (const auto& t : tok) if (!DgIsNumber(t)) { numeric = false; break; }

            if (!numeric) {
                if (!haveHeader && rows.empty() && DgParseHeader(tok, col)) {
                    haveHeader = true;
                    if (col.v >= 0 && col.r < 0)
                        std::printf("[DG] CSV 表頭: 第 %d 欄=GL, 第 %d 欄=共用值\n",
                                    col.src, col.v);
                    else
                        std::printf("[DG] CSV 表頭: 第 %d 欄=GL, R=%d G=%d B=%d\n",
                                    col.src, col.r, col.g, col.b);
                } else if (++badLines <= 5) {
                    std::cerr << "[WARN] DG 第 " << lineNo << " 行無法解析, 略過\n";
                }
                continue;
            }

            std::vector<int> v;
            v.reserve(tok.size());
            for (const auto& t : tok)
                v.push_back(static_cast<int>(std::lround(std::strtod(t.c_str(), nullptr))));
            rows.push_back(std::move(v));
        }
        if (badLines > 5)
            std::cerr << "[WARN] DG 另有 " << (badLines - 5) << " 行無法解析\n";
        if (rows.empty()) { std::cerr << "[ERROR] DG 檔沒有資料列\n"; return false; }

        Identity();
        std::vector<std::pair<int, int>> a[3];
        std::vector<uint8_t> seen(256, 0);
        int dup = 0;

        auto push = [&](int src, int dr, int dg, int db) -> bool {
            if (src < 0 || src > 255) {
                std::cerr << "[ERROR] DG 來源 " << src << " 超出 0..255\n"; return false; }
            if (seen[src]) ++dup;
            seen[src] = 1;
            a[0].emplace_back(src, dr);
            a[1].emplace_back(src, dg);
            a[2].emplace_back(src, db);
            return true;
        };

        if (haveHeader) {
            const int need = col.MaxIdx() + 1;
            for (size_t k = 0; k < rows.size(); ++k) {
                const auto& v = rows[k];
                if (static_cast<int>(v.size()) < need) {
                    std::cerr << "[ERROR] DG 資料列 " << (k + 1) << " 只有 " << v.size()
                              << " 欄, 表頭需要 " << need << " 欄\n";
                    return false;
                }
                const int s = v[col.src];
                if (col.v >= 0 && col.r < 0) { if (!push(s, v[col.v], v[col.v], v[col.v])) return false; }
                else                         { if (!push(s, v[col.r], v[col.g], v[col.b])) return false; }
            }
        } else {
            bool all4 = true, all2 = true;
            for (const auto& v : rows) {
                if (v.size() != 4) all4 = false;
                if (v.size() != 2) all2 = false;
            }
            if (all4) {
                for (const auto& v : rows) if (!push(v[0], v[1], v[2], v[3])) return false;
            } else if (all2) {
                std::cerr << "[NOTE] DG 為 2 欄格式, 三通道共用同一條曲線\n";
                for (const auto& v : rows) if (!push(v[0], v[1], v[1], v[1])) return false;
            } else {
                std::vector<int> flat;
                for (const auto& v : rows) flat.insert(flat.end(), v.begin(), v.end());
                if (flat.size() == 768) {
                    for (int s = 0; s < 3; ++s)
                        for (int i = 0; i < 256; ++i) map[s][i] = Clamp8i(flat[s * 256 + i]);
                    std::printf("[DG] 完整表 768 值 (R256 + G256 + B256)\n");
                    Finish(p.filename().string());
                    return true;
                }
                if (flat.size() == 256) {
                    std::cerr << "[NOTE] DG 為 256 值, 三通道共用\n";
                    for (int s = 0; s < 3; ++s)
                        for (int i = 0; i < 256; ++i) map[s][i] = Clamp8i(flat[i]);
                    Finish(p.filename().string());
                    return true;
                }
                std::cerr << "[ERROR] DG 格式無法辨識: 需要表頭 GL,R,G,B, 或每行 4 欄 / 2 欄, "
                             "或共 768 (256) 個值; 實際 " << rows.size()
                          << " 列 / " << flat.size() << " 值\n";
                return false;
            }
        }

        if (dup) std::cerr << "[WARN] DG 有 " << dup << " 個重複的 GL, 後者覆蓋前者\n";

        int cover = 0;
        for (int i = 0; i < 256; ++i) if (seen[i]) ++cover;
        if (cover == 256) {
            std::printf("[DG] %d 列, 0..255 全數指定 (完整表, --dg-fill 無作用)\n", cover);
        } else {
            std::printf("[DG] %d 列, 覆蓋 %d/256 階 (%s)\n",
                        static_cast<int>(rows.size()), cover,
                        interp ? "其餘線性內插" : "其餘維持原值");
        }

        for (int s = 0; s < 3; ++s) ApplyAnchors(s, std::move(a[s]), interp);
        Finish(p.filename().string());
        return true;
    }

    void Dump() const {
        std::printf("--- DG table (%s) ---\n", source.c_str());
        std::printf("%4s %5s %5s %5s\n", "in", "R", "G", "B");
        for (int i = 0; i < 256; ++i)
            std::printf("%4d %5u %5u %5u\n", i, map[0][i], map[1][i], map[2][i]);
    }
};

static DgLut g_dg;

// g_blend[ch][gray] 已含該通道的 DG, 等同 PickBlend(DG_ch(gray))
static Blend g_blend[3][256];

static void InitBlendLut() {
    for (int s = 0; s < 3; ++s)
        for (int i = 0; i < 256; ++i) g_blend[s][i] = PickBlend(g_dg.At(s, i));
}
static inline const Blend& BlendOf(int ch, int gray) { return g_blend[ch][gray & 0xFF]; }

// ============================================================================
// Gamma — 線性光合成
//   驅動碼經 gamma 才是亮度。光可相加, 碼不行。
//   直接把三個來源的碼相加會高估 25~35%。
// ============================================================================
static float GAMMA = 2.2f;

struct GammaLut {
    // 正向: 驅動碼 -> 線性光, 均勻取樣
    static constexpr int   N    = 8192;
    static constexpr float VMAX = 1024.0f;   // 涵蓋外插後的最大值 (實測上限 ~705)
    std::vector<float> fwd;

    // 反向: 線性光 -> 驅動碼, sqrt 取樣 (暗部夠密, 且 sqrt 是硬體指令)
    static constexpr int   NI   = 4096;
    static constexpr float LMAX = 64.0f;     // >= Fwd(VMAX)*3
    std::vector<float> invLut;

    float g = 2.2f, inv = 1.0f / 2.2f;

    void Init(float gamma) {
        if (!(gamma > 0.05f) || gamma > 10.0f) {
            std::cerr << "[WARN] gamma=" << gamma << " 不合理, 改用 2.2\n";
            gamma = 2.2f;
        }
        g = gamma; inv = 1.0f / gamma;

        fwd.resize(N + 1);
        for (int i = 0; i <= N; ++i)
            fwd[i] = std::pow((VMAX * i / N) / 255.0f, g);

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
        const int   i = static_cast<int>(x);
        return fwd[i] + (fwd[i + 1] - fwd[i]) * (x - i);
    }
    inline float Inv(float L) const {
        if (L <= 0.0f) return 0.0f;
        if (L >= LMAX) return 255.0f * std::pow(L, inv);   // 保險用的慢路徑
        const float x = std::sqrt(L / LMAX) * NI;
        const int   i = static_cast<int>(x);
        return invLut[i] + (invLut[i + 1] - invLut[i]) * (x - i);
    }

    // 只有一個來源有貢獻時直接取值 (Inv(Fwd(x)) == x), 保證純色路徑逐 byte 精確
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
// InImage / BMP
// ============================================================================
struct InImage {
    int w = 0, h = 0;
    std::vector<uint8_t> bgr;          // top-down, 3 bytes/pixel
};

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
struct DibCore {
    int32_t  width, height;
    uint16_t planes, bitCount;
    uint32_t compression, sizeImage;
    int32_t  xppm, yppm;
    uint32_t clrUsed, clrImportant;
};
#pragma pack(pop)

// bgrTopDown: row 0 = 影像最上排。BMP 以 bottom-up 儲存, 故倒著寫。
static bool WriteBMP24(const fs::path& path, int width, int height,
                       const std::vector<uint8_t>& bgrTopDown) {
    if (width <= 0 || height <= 0) { std::cerr << "[ERROR] WriteBMP24: 尺寸不合法\n"; return false; }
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

// 原生 BMP 讀取 (24/32bpp 未壓縮)。純顯示 / 尺寸相符時走這條, 像素值原封不動。
static bool ReadBMP(const fs::path& path, InImage& img, bool quiet = false) {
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
        std::cerr << "[ERROR] 原生讀取只支援 24/32bpp, 此檔為 " << ih.bitCount << " bpp\n";
        return false;
    }
    if (ih.compression != 0 && ih.compression != 3) {
        std::cerr << "[ERROR] 不支援壓縮格式 (compression=" << ih.compression << ")\n";
        return false;
    }
    if (ih.compression == 3 && !quiet)
        std::cerr << "[WARN] BI_BITFIELDS, 假設位序為 BGRA\n";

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
        if (!ifs.read(reinterpret_cast<char*>(row.data()),
                      static_cast<std::streamsize>(stride))) {
            std::cerr << "[ERROR] 像素資料不足 (row " << i << ")\n"; return false;
        }
        const int y = topDown ? i : (img.h - 1 - i);
        uint8_t* dst = img.bgr.data() + static_cast<size_t>(y) * img.w * 3;
        const uint8_t* s = row.data();
        for (int x = 0; x < img.w; ++x, dst += 3, s += bpp) {
            dst[0] = s[0]; dst[1] = s[1]; dst[2] = s[2];
        }
    }
    if (!quiet)
        std::printf("[IN] %s  %dx%d  %ubpp  %s (原生)\n",
                    path.filename().string().c_str(), img.w, img.h,
                    ih.bitCount, topDown ? "top-down" : "bottom-up");
    return true;
}

// 純色輸入 (自我驗證 / 均勻目標色)
static void MakeUniform(int w, int h, int r, int g, int b, InImage& img) {
    img.w = w; img.h = h;
    img.bgr.assign(static_cast<size_t>(w) * h * 3, 0);
    for (size_t i = 0; i + 2 < img.bgr.size(); i += 3) {
        img.bgr[i + 0] = static_cast<uint8_t>(b);
        img.bgr[i + 1] = static_cast<uint8_t>(g);
        img.bgr[i + 2] = static_cast<uint8_t>(r);
    }
}

// 最近鄰縮放 (top-down BGR)。純顯示刻意不做內插, 避免改動量測用的灰階值。
static void ScaleNearestBGR(const std::vector<uint8_t>& src, int sw, int sh,
                            std::vector<uint8_t>& dst, int dw, int dh) {
    dst.assign(static_cast<size_t>(dw) * dh * 3, 0);
    for (int y = 0; y < dh; ++y) {
        const int sy = static_cast<int>(static_cast<int64_t>(y) * sh / dh);
        const uint8_t* s = src.data() + static_cast<size_t>(sy) * sw * 3;
        uint8_t* d = dst.data() + static_cast<size_t>(y) * dw * 3;
        for (int x = 0; x < dw; ++x, d += 3) {
            const uint8_t* p = s + static_cast<size_t>(
                static_cast<int64_t>(x) * sw / dw) * 3;
            d[0] = p[0]; d[1] = p[1]; d[2] = p[2];
        }
    }
}

// 只縮小不放大 (--fit)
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

// 整數倍最近鄰放大
static void ZoomIntBGR(std::vector<uint8_t>& buf, int& w, int& h, int z) {
    if (z <= 1 || w <= 0 || h <= 0) return;
    const int nw = w * z, nh = h * z;
    std::vector<uint8_t> out(static_cast<size_t>(nw) * nh * 3);
    for (int y = 0; y < nh; ++y) {
        const uint8_t* s = buf.data() + static_cast<size_t>(y / z) * w * 3;
        uint8_t* d = out.data() + static_cast<size_t>(y) * nw * 3;
        for (int x = 0; x < nw; ++x, d += 3) {
            const uint8_t* p = s + static_cast<size_t>(x / z) * 3;
            d[0] = p[0]; d[1] = p[1]; d[2] = p[2];
        }
    }
    buf.swap(out); w = nw; h = nh;
}

// ============================================================================
// ffmpeg 解碼來源 (任意格式 / 影片)
// ============================================================================
static bool HaveFfmpeg() {
    const pid_t p = fork();
    if (p < 0) return true;                       // 無法判斷, 當作有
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
        if (pid < 0) { std::perror("fork"); ::close(pfd[0]); ::close(pfd[1]); return false; }
        if (pid == 0) {
            ::close(pfd[0]);
            dup2(pfd[1], STDOUT_FILENO);
            ::close(pfd[1]);
            const int dn = ::open("/dev/null", O_RDONLY);
            if (dn >= 0) { dup2(dn, STDIN_FILENO); ::close(dn); }
            signal(SIGPIPE, SIG_DFL);          // 讓 ffmpeg 在我們關 pipe 時自然結束
            execvp("ffmpeg", av.data());
            _exit(127);
        }
        ::close(pfd[1]);
        fd = pfd[0];
        return true;
    }

    bool ReadFrame(std::vector<uint8_t>& buf) {
        if (fd < 0) return false;
        buf.resize(frameBytes);
        size_t got = 0;
        while (got < frameBytes) {
            const ssize_t r = ::read(fd, buf.data() + got, frameBytes - got);
            if (r > 0) { got += static_cast<size_t>(r); continue; }
            if (r < 0 && errno == EINTR) { if (g_stop) return false; continue; }
            return false;
        }
        return true;
    }

    void Close() {
        if (fd >= 0) { ::close(fd); fd = -1; }   // 先關 pipe, ffmpeg 會吃到 SIGPIPE
        if (pid > 0) {
            ::kill(pid, SIGTERM);
            int st = 0;
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
            pid = -1;
        }
    }
    ~FfmpegSource() { Close(); }
};

static bool IsBmpPath(const fs::path& p) {
    std::string e = p.extension().string();
    for (auto& c : e) c = static_cast<char>(std::tolower((unsigned char)c));
    return e == ".bmp";
}

// 載入一格影像到指定尺寸。
//   尺寸相符的 BMP -> 原生讀取, 一個 byte 都不動
//   其他            -> ffmpeg (縮放 + letterbox)
static bool LoadFrame(const fs::path& file, int w, int h, InImage& img) {
    if (IsBmpPath(file)) {
        InImage tmp;
        if (ReadBMP(file, tmp, true)) {
            if (tmp.w == w && tmp.h == h) {
                img = std::move(tmp);
                std::printf("[IN] %s  %dx%d (原生, 未重取樣)\n",
                            file.filename().string().c_str(), w, h);
                return true;
            }
            std::cerr << "[WARN] " << file.filename().string() << " 為 "
                      << tmp.w << "x" << tmp.h << ", 與補償圖 " << w << "x" << h
                      << " 不符, 改用 ffmpeg 重取樣\n";
        }
    }
    FfmpegSource src;
    if (!src.Open(file, w, h, 0.0, 1)) return false;
    img.w = w; img.h = h;
    if (!src.ReadFrame(img.bgr)) {
        std::cerr << "[ERROR] ffmpeg 解不出畫面: " << file.string()
                  << " (格式不支援 / 檔案損壞 / 沒安裝 ffmpeg)\n";
        return false;
    }
    std::printf("[IN] %s -> %dx%d bgr24 (ffmpeg)\n",
                file.filename().string().c_str(), w, h);
    return true;
}

// ============================================================================
// Framebuffer / VT / tty
// ============================================================================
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
                      << " (需要 root 或 video group, 且不能在 X/Wayland 下)\n";
            return false;
        }
        if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 ||
            ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0) {
            std::cerr << "[ERROR] FBIOGET_*SCREENINFO failed: "
                      << std::strerror(errno) << "\n";
            ::close(fd); fd = -1; return false;
        }
        sw  = var.xres;  sh = var.yres;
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
            std::cerr << "[ERROR] mmap framebuffer failed: " << std::strerror(errno) << "\n";
            mem = nullptr; ::close(fd); fd = -1; return false;
        }
        std::printf("[FB] %dx%d  %dbpp  stride=%u  R[%u:%u] G[%u:%u] B[%u:%u]\n",
                    sw, sh, var.bits_per_pixel, stride,
                    var.red.offset,   var.red.length,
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

    // BGR top-down buffer -> 螢幕置中 (不縮放, 超出就裁掉)
    void Blit(const std::vector<uint8_t>& bgr, int w, int h) const {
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
    int Poll() {                       // 未進 raw 模式一律回 0, 避免 stdin 重導時卡死
        if (!on) return 0;
        char c;
        return (::read(STDIN_FILENO, &c, 1) == 1) ? static_cast<unsigned char>(c) : 0;
    }
    ~RawTty() { Disable(); }
};

// ============================================================================
// 來源 A: PlaneSource — 63 張 float plane (CSV 目錄 / pack mmap)
// ============================================================================
struct PlaneStat {
    double mn = 1e30, mx = -1e30, sum = 0.0;
    size_t zero = 0, over = 0, under = 0;
    bool   missing = false;
};

struct PlaneSource {
    int    rows = 0, cols = 0;
    size_t npix = 0;

    std::vector<Val> owned;
    const Val* base   = nullptr;
    int        fd     = -1;
    void*      map    = nullptr;
    size_t     maplen = 0;
    bool       clampedAtLoad = false;
    std::vector<PlaneStat> stats;      // 只有 CSV 路徑才有

    inline const Val* Plane(int lv, int src, int dst) const {
        return base + static_cast<size_t>(PlaneId(lv, src, dst)) * npix;
    }

    // 診斷用
    inline float PlaneValue(size_t p, int lv, int src, int dst) const {
        return Plane(lv, src, dst)[p];
    }

    // 熱路徑: 取 src 通道在 blend 下對 R/G/B 三個 dst 的貢獻
    inline void Contrib3(size_t p, int src, const Blend& bl, float o[3]) const {
        const Val* pa = base + static_cast<size_t>(PlaneId(bl.a, src, 0)) * npix;
        if (bl.fromZero) {
            for (int d = 0; d < 3; ++d) o[d] = pa[d * npix + p] * bl.t;
            return;
        }
        if (bl.t == 0.0f) { for (int d = 0; d < 3; ++d) o[d] = pa[d * npix + p]; return; }
        const Val* pb = base + static_cast<size_t>(PlaneId(bl.b, src, 0)) * npix;
        if (bl.t == 1.0f) { for (int d = 0; d < 3; ++d) o[d] = pb[d * npix + p]; return; }
        for (int d = 0; d < 3; ++d) {
            const float va = pa[d * npix + p];
            o[d] = va + (pb[d * npix + p] - va) * bl.t;
        }
    }

    void Close() {
        if (map)     { munmap(map, maplen); map = nullptr; }
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
    ~PlaneSource() { Close(); }
};

static bool ParseCsvPlane(const fs::path& p, size_t need, Val* out,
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
                  << ": 解析到 " << k << " 個值, 需要 " << need << "\n";
        return false;
    }
    return true;
}

static bool LoadCsvDir(const fs::path& dir, int rows, int cols,
                       bool clampLoad, PlaneSource& M) {
    M.rows = rows; M.cols = cols;
    M.npix = static_cast<size_t>(rows) * static_cast<size_t>(cols);
    M.owned.assign(M.npix * PLANE_COUNT, Val(0));
    M.base = M.owned.data();
    M.stats.assign(PLANE_COUNT, PlaneStat{});
    M.clampedAtLoad = clampLoad;

    std::vector<int> failed(PLANE_COUNT, 0);
    const auto t0 = Clock_::now();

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
            M.stats[id].missing = true;
            M.stats[id].mn = M.stats[id].mx = 0.0;
            M.stats[id].zero = M.npix;
#ifdef _OPENMP
#pragma omp critical
#endif
            std::cerr << "[WARN] missing " << name << " -> 視為全 0\n";
            continue;
        }
        if (!ParseCsvPlane(p, M.npix, M.owned.data() + static_cast<size_t>(id) * M.npix,
                           clampLoad, M.stats[id]))
            failed[id] = 1;
    }

    const double sec = std::chrono::duration<double>(Clock_::now() - t0).count();
    double gmn = 1e30, gmx = -1e30;
    size_t tOver = 0, tUnder = 0, nMissing = 0;
    for (const auto& st : M.stats) {
        if (st.missing) { ++nMissing; continue; }
        gmn = std::min(gmn, st.mn);
        gmx = std::max(gmx, st.mx);
        tOver += st.over; tUnder += st.under;
    }
    std::printf("[CSV] %d planes (%zu missing), %.2f s, %.1f MiB\n",
                PLANE_COUNT, nMissing, sec, M.owned.size() * sizeof(Val) / 1048576.0);
    std::printf("[CSV] 全域值域 [%.4f, %.4f]  >255: %zu  <0: %zu  (%s)\n",
                gmn, gmx, tOver, tUnder,
                clampLoad ? "載入時已截斷" : "保留原值");

    for (int id = 0; id < PLANE_COUNT; ++id) if (failed[id]) return false;
    return true;
}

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

static bool SavePack(const fs::path& p, const PlaneSource& M) {
    PackHeader h{};
    std::memcpy(h.magic, "CDMCPK03", 8);
    h.rows = static_cast<uint32_t>(M.rows);
    h.cols = static_cast<uint32_t>(M.cols);
    h.valSize    = sizeof(Val);
    h.planeCount = PLANE_COUNT;
    h.flags      = M.clampedAtLoad ? 1u : 0u;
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

static bool LoadPack(const fs::path& p, PlaneSource& M) {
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

    M.clampedAtLoad = (h->flags & 1u) != 0;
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
                M.clampedAtLoad ? " (資料已於載入時 clamp)" : "");
    return true;
}

// ============================================================================
// 來源 B: ClusterSource — 14-bit Index + 16384x21 Rule (BIN / SPI flash)
// ============================================================================
struct IndexMeta {
    int maxId = 0;
    std::vector<uint8_t> used;
};

struct ContribCache {                  // 固定灰階下, 每個 cluster 的 RGB 貢獻
    std::vector<std::array<float, 3>> data;
    int maxId = 0;
    inline void Get(int id, float o[3]) const {
        if (id < 0 || id > maxId) { o[0] = o[1] = o[2] = 0.0f; return; }
        const auto& v = data[id];
        o[0] = v[0]; o[1] = v[1]; o[2] = v[2];
    }
};

struct ClusterSource {
    int    rows = 0, cols = 0;
    size_t npix = 0;

    std::vector<uint16_t> index[3];        // cluster id, npix each
    std::vector<uint8_t>  rule[3];         // RULE_ROWS * RULE_COLS
    IndexMeta             meta[3];

    inline float PlaneValue(size_t p, int lv, int src, int dst) const {
        const int c = index[src][p];
        return static_cast<float>(rule[src][static_cast<size_t>(c) * RULE_COLS + lv * 3 + dst]);
    }
    inline void Contrib3(size_t p, int src, const Blend& bl, float o[3]) const {
        const uint8_t* row = rule[src].data()
                           + static_cast<size_t>(index[src][p]) * RULE_COLS;
        const int ba = bl.a * 3;
        if (bl.fromZero) {
            for (int d = 0; d < 3; ++d) o[d] = static_cast<float>(row[ba + d]) * bl.t;
            return;
        }
        if (bl.t == 0.0f) { for (int d = 0; d < 3; ++d) o[d] = row[ba + d]; return; }
        const int bb = bl.b * 3;
        if (bl.t == 1.0f) { for (int d = 0; d < 3; ++d) o[d] = row[bb + d]; return; }
        for (int d = 0; d < 3; ++d) {
            const float va = static_cast<float>(row[ba + d]);
            o[d] = va + (static_cast<float>(row[bb + d]) - va) * bl.t;
        }
    }

    void BuildMeta() {
        for (int s = 0; s < 3; ++s) {
            IndexMeta m;
            int mx = 0;
            for (size_t i = 0; i < index[s].size(); ++i)
                if (index[s][i] > mx) mx = index[s][i];
            if (mx >= RULE_ROWS) mx = RULE_ROWS - 1;
            m.maxId = mx;
            m.used.assign(static_cast<size_t>(mx) + 1, 0);
            for (size_t i = 0; i < index[s].size(); ++i) {
                const int v = index[s][i];
                if (v >= 0 && v <= mx) m.used[v] = 1;
            }
            meta[s] = std::move(m);
        }
    }

    // gray 會先過該通道的 DG (BlendOf 內含)
    ContribCache MakeCache(int src, int gray) const {
        const Blend bl = BlendOf(src, gray);
        const IndexMeta& m = meta[src];
        ContribCache cc;
        cc.maxId = m.maxId;
        cc.data.assign(static_cast<size_t>(m.maxId) + 1, { 0.0f, 0.0f, 0.0f });
        for (int c = 0; c <= m.maxId; ++c) {
            if (!m.used[c]) continue;
            const uint8_t* row = rule[src].data() + static_cast<size_t>(c) * RULE_COLS;
            const int ba = bl.a * 3, bb = bl.b * 3;
            for (int d = 0; d < 3; ++d) {
                const float va = static_cast<float>(row[ba + d]);
                float v;
                if      (bl.fromZero)  v = va * bl.t;
                else if (bl.t == 0.0f) v = va;
                else                   v = va + (static_cast<float>(row[bb + d]) - va) * bl.t;
                cc.data[c][d] = v;
            }
        }
        return cc;
    }

    size_t ExpectedBytes() const {
        const size_t idxBits  = npix * static_cast<size_t>(INDEX_BITS);
        const size_t idxBytes = (idxBits + 7) / 8;
        return 3 * idxBytes + 3 * static_cast<size_t>(RULE_ROWS) * RULE_COLS;
    }
};

static inline int ReadBitsMsbFirst(const uint8_t* d, size_t availBits,
                                   size_t bitOffset, int width) {
    int value = 0;
    for (int i = 0; i < width; ++i) {
        const size_t pos = bitOffset + i;
        if (pos >= availBits) { value <<= 1; continue; }
        value = (value << 1) | ((d[pos >> 3] >> (7 - (pos & 7))) & 1);
    }
    return value;
}

static bool Unpack14(const uint8_t* d, size_t bytes, size_t count,
                     std::vector<uint16_t>& out) {
    const size_t needBits  = count * INDEX_BITS;
    const size_t needBytes = (needBits + 7) / 8;
    if (bytes < needBytes) {
        std::cerr << "[ERROR] 14-bit unpack: have " << bytes
                  << " bytes, need " << needBytes << "\n";
        return false;
    }
    out.resize(count);
    const size_t availBits = bytes * 8;
    size_t bitPos = 0;
    for (size_t i = 0; i < count; ++i, bitPos += INDEX_BITS)
        out[i] = static_cast<uint16_t>(ReadBitsMsbFirst(d, availBits, bitPos, INDEX_BITS));
    return true;
}

static bool ParseBin(const std::vector<uint8_t>& raw, ClusterSource& C,
                     int rows, int cols, int dumpHex) {
    C.rows = rows; C.cols = cols;
    C.npix = static_cast<size_t>(rows) * static_cast<size_t>(cols);

    const size_t idxBytes  = (C.npix * INDEX_BITS + 7) / 8;
    const size_t ruleBytes = static_cast<size_t>(RULE_ROWS) * RULE_COLS;
    const size_t expected  = C.ExpectedBytes();

    std::printf("[BIN] Index %dx%d (14-bit, %zu B/color)  Rule %dx%d (8-bit, %zu B/color)\n",
                rows, cols, idxBytes, RULE_ROWS, RULE_COLS, ruleBytes);
    std::printf("[BIN] expected %zu bytes, got %zu bytes\n", expected, raw.size());

    if (raw.size() < expected) {
        std::cerr << "[ERROR] 資料不足, 請確認 --rows / --cols\n";
        return false;
    }
    if (dumpHex > 0) {
        const int n = std::min<int>(dumpHex, static_cast<int>(raw.size()));
        std::printf("-- first %d bytes --\n", n);
        for (int i = 0; i < n; ++i) {
            std::printf("%02X ", raw[i]);
            if ((i & 15) == 15) std::printf("\n");
        }
        if (n & 15) std::printf("\n");
    }

    const uint8_t* p = raw.data();
    size_t off = 0;
    for (int s = 0; s < 3; ++s, off += idxBytes)
        if (!Unpack14(p + off, idxBytes, C.npix, C.index[s])) return false;
    for (int s = 0; s < 3; ++s, off += ruleBytes) {
        C.rule[s].assign(p + off, p + off + ruleBytes);
    }

    C.BuildMeta();
    std::printf("[BIN] used clusters: R=%d  G=%d  B=%d  (max id)\n",
                C.meta[0].maxId, C.meta[1].maxId, C.meta[2].maxId);
    return true;
}

static bool LoadBinFile(const fs::path& p, std::vector<uint8_t>& raw) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) { std::cerr << "[ERROR] cannot open " << p.string() << "\n"; return false; }
    const std::streamsize n = ifs.tellg();
    ifs.seekg(0);
    raw.resize(static_cast<size_t>(n));
    if (n > 0 && !ifs.read(reinterpret_cast<char*>(raw.data()), n)) {
        std::cerr << "[ERROR] read failed\n"; return false; }
    std::printf("[BIN] %s (%lld bytes)\n", p.string().c_str(), static_cast<long long>(n));
    return true;
}

#ifndef NO_FLASH
static bool ReadFlashViaFt4222(std::vector<uint8_t>& outBuf, size_t readBytes,
                               uint32_t startAddr, size_t flashSize) {
    FT_HANDLE ftHandle = nullptr;
    uint32 szTransferred = 0;

    if (readBytes == 0 || startAddr + readBytes > flashSize) {
        std::cerr << "[ERROR] Invalid flash read range\n"; return false; }
    if (FT_Open(0, &ftHandle) != FT_OK) {
        std::cerr << "[ERROR] Cannot open FT4222 device.\n"; return false; }

    FT4222_STATUS status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_QUAD, CLK_DIV_4,
                                                 CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        std::cerr << "[ERROR] SPI init failed, status=" << status << "\n";
        FT_Close(ftHandle); return false;
    }
    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);

    std::printf("--- QSPI 1-1-4 (CMD 0x6B)  start=0x%06X  len=%zu ---\n",
                startAddr, readBytes);

    outBuf.resize(readBytes);
    uint32_t checksum = 0, checksumRD = 0;
    const bool verify = (startAddr == 0 && readBytes == flashSize - CHECKSUM_BYTES);
    const size_t totalRead = verify ? readBytes + CHECKSUM_BYTES : readBytes;

    const auto t0 = Clock_::now();
    bool ok = true;
    uint8_t wbuf[5];
    std::vector<uint8_t> tmp;

    for (size_t off = 0; off < totalRead; off += FLASH_CHUNK) {
        const size_t chunk = std::min<size_t>(FLASH_CHUNK, totalRead - off);
        const uint32_t addr = startAddr + static_cast<uint32_t>(off);
        const bool finalFlag = verify && (off + chunk >= totalRead);

        wbuf[0] = CMD_QUAD_READ_6B;
        wbuf[1] = static_cast<uint8_t>((addr >> 16) & 0xFF);
        wbuf[2] = static_cast<uint8_t>((addr >>  8) & 0xFF);
        wbuf[3] = static_cast<uint8_t>( addr        & 0xFF);
        wbuf[4] = 0x00;

        tmp.resize(chunk);
        status = FT4222_SPIMaster_MultiReadWrite(ftHandle, tmp.data(), wbuf, 5, 0,
                                                 static_cast<uint16>(chunk), &szTransferred);
        if (status != FT4222_OK) {
            std::fprintf(stderr, "\n[ERROR] Read failed at 0x%06X, code=%d\n", addr, status);
            ok = false; break;
        }
        for (uint32 i = 0; i < szTransferred; ++i) {
            const size_t gp = off + i;
            if (gp < readBytes) { outBuf[gp] = tmp[i]; checksum += tmp[i]; }
            else if (finalFlag) checksumRD |= static_cast<uint32_t>(tmp[i]) << (8 * (3 - (gp - readBytes)));
        }
        if ((off & 0x7FFFF) == 0) {
            std::printf("\rReading: %.1f%% [0x%06X]",
                        static_cast<float>(off) / totalRead * 100.0f, addr);
            std::fflush(stdout);
        }
    }

    const double sec = std::chrono::duration<double>(Clock_::now() - t0).count();
    std::printf("\n[FLASH] %zu bytes, %.3f s, %.2f KB/s, checksum=0x%08X\n",
                readBytes, sec, (readBytes / 1024.0) / sec, checksum);
    if (ok && verify) {
        std::printf("[FLASH] checksum_RD=0x%08X -> %s\n", checksumRD,
                    (checksum == checksumRD) ? "OK" : "MISMATCH (資料可能有誤)");
    }
    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return ok;
}
#endif

// ============================================================================
// 渲染 — 對兩種來源共用 (灰階一律先過 DG)
// ============================================================================
struct RenderStat { size_t over = 0, under = 0; };
struct ApplyStat  { size_t over = 0, hiIn = 0; bool ok = false; };

// 單通道補償圖案: 單一來源, 不經 gamma (與上游 BMP 產生方式一致)
template <class Src>
static RenderStat RenderChannel(const Src& S, int gray, int src,
                                RoundMode rm, std::vector<uint8_t>& out) {
    const Blend bl = BlendOf(src, gray);            // <-- DG
    out.resize(S.npix * 3);
    size_t over = 0, under = 0;

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,under)
#endif
    for (int y = 0; y < S.rows; ++y) {
        size_t p = static_cast<size_t>(y) * S.cols;
        size_t o = p * 3;
        float v[3];
        for (int x = 0; x < S.cols; ++x, ++p, o += 3) {
            S.Contrib3(p, src, bl, v);
            if (v[0] > 255.f || v[1] > 255.f || v[2] > 255.f) ++over;
            if (v[0] < 0.f   || v[1] < 0.f   || v[2] < 0.f)   ++under;
            out[o + 0] = Quant(v[2], rm);      // BGR
            out[o + 1] = Quant(v[1], rm);
            out[o + 2] = Quant(v[0], rm);
        }
    }
    return { over, under };
}

// cluster 專用快速路徑: 每個 cluster 只算一次, 再逐 pixel 查表 (MakeCache 內含 DG)
static RenderStat RenderChannel(const ClusterSource& S, int gray, int src,
                                RoundMode rm, std::vector<uint8_t>& out) {
    const ContribCache cc = S.MakeCache(src, gray);
    out.resize(S.npix * 3);
    size_t over = 0, under = 0;

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,under)
#endif
    for (int y = 0; y < S.rows; ++y) {
        size_t p = static_cast<size_t>(y) * S.cols;
        size_t o = p * 3;
        float v[3];
        for (int x = 0; x < S.cols; ++x, ++p, o += 3) {
            cc.Get(S.index[src][p], v);
            if (v[0] > 255.f || v[1] > 255.f || v[2] > 255.f) ++over;
            if (v[0] < 0.f   || v[1] < 0.f   || v[2] < 0.f)   ++under;
            out[o + 0] = Quant(v[2], rm);
            out[o + 1] = Quant(v[1], rm);
            out[o + 2] = Quant(v[0], rm);
        }
    }
    return { over, under };
}

// 逐像素補償: R/G/B 各自過 DG -> Blend -> Contrib3, 三來源在線性光空間相加
template <class Src>
static ApplyStat ApplyImage(const Src& S, const InImage& in, const GammaLut& gl,
                            RoundMode rm, std::vector<uint8_t>& out) {
    ApplyStat st;
    if (in.w != S.cols || in.h != S.rows) {
        std::cerr << "[ERROR] ApplyImage: 尺寸不符 (" << in.w << "x" << in.h
                  << " vs " << S.cols << "x" << S.rows << ")\n";
        return st;
    }
    if (in.bgr.size() < S.npix * 3) {
        std::cerr << "[ERROR] ApplyImage: 輸入緩衝過小\n"; return st; }

    out.resize(S.npix * 3);
    size_t over = 0, hiIn = 0;
    const int topLv = LEVELS[GL_COUNT - 1];

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over,hiIn)
#endif
    for (int y = 0; y < S.rows; ++y) {
        size_t p = static_cast<size_t>(y) * S.cols;
        size_t o = p * 3;
        float cr[3], cg[3], cb[3], ov[3];
        for (int x = 0; x < S.cols; ++x, ++p, o += 3) {
            const int tb = in.bgr[o + 0];
            const int tg = in.bgr[o + 1];
            const int tr = in.bgr[o + 2];
            // 外插與否要看 DG 之後的值
            if (g_dg.At(0, tr) > topLv || g_dg.At(1, tg) > topLv ||
                g_dg.At(2, tb) > topLv) ++hiIn;

            S.Contrib3(p, 0, g_blend[0][tr], cr);   // <-- DG 已摺進 g_blend
            S.Contrib3(p, 1, g_blend[1][tg], cg);
            S.Contrib3(p, 2, g_blend[2][tb], cb);

            for (int d = 0; d < 3; ++d) ov[d] = gl.Add3(cr[d], cg[d], cb[d]);
            if (ov[0] > 255.f || ov[1] > 255.f || ov[2] > 255.f) ++over;

            out[o + 0] = Quant(ov[2], rm);     // BGR
            out[o + 1] = Quant(ov[1], rm);
            out[o + 2] = Quant(ov[0], rm);
        }
    }
    st.over = over; st.hiIn = hiIn; st.ok = true;
    return st;
}

// 均勻目標色: 通用版直接建純色影像
template <class Src>
static ApplyStat RenderUniform(const Src& S, int r, int g, int b, const GammaLut& gl,
                               RoundMode rm, std::vector<uint8_t>& out) {
    InImage in;
    MakeUniform(S.cols, S.rows, r, g, b, in);
    return ApplyImage(S, in, gl, rm, out);
}

// cluster 專用: 灰階固定 -> 沿用 cluster 層級快取, 比逐 pixel 內插快得多
static ApplyStat RenderUniform(const ClusterSource& S, int r, int g, int b,
                               const GammaLut& gl, RoundMode rm,
                               std::vector<uint8_t>& out) {
    const ContribCache cc[3] = { S.MakeCache(0, r), S.MakeCache(1, g), S.MakeCache(2, b) };
    out.resize(S.npix * 3);
    const int topLv = LEVELS[GL_COUNT - 1];
    size_t over = 0;

#ifdef _OPENMP
#pragma omp parallel for reduction(+:over)
#endif
    for (int y = 0; y < S.rows; ++y) {
        size_t p = static_cast<size_t>(y) * S.cols;
        size_t o = p * 3;
        float cr[3], cg[3], cb[3], ov[3];
        for (int x = 0; x < S.cols; ++x, ++p, o += 3) {
            cc[0].Get(S.index[0][p], cr);
            cc[1].Get(S.index[1][p], cg);
            cc[2].Get(S.index[2][p], cb);
            for (int d = 0; d < 3; ++d) ov[d] = gl.Add3(cr[d], cg[d], cb[d]);
            if (ov[0] > 255.f || ov[1] > 255.f || ov[2] > 255.f) ++over;
            out[o + 0] = Quant(ov[2], rm);
            out[o + 1] = Quant(ov[1], rm);
            out[o + 2] = Quant(ov[0], rm);
        }
    }
    ApplyStat st;
    st.over = over;
    st.hiIn = (g_dg.At(0, r) > topLv || g_dg.At(1, g) > topLv ||
               g_dg.At(2, b) > topLv) ? S.npix : 0;
    st.ok = true;
    return st;
}

// 純色填滿, 完全不補償, 也不過 DG (校正前基準畫面)
static void RenderOri(int rows, int cols, int r, int g, int b,
                      std::vector<uint8_t>& out) {
    InImage img;
    MakeUniform(cols, rows, r, g, b, img);
    out.swap(img.bgr);
}

// ============================================================================
// 診斷 (兩種來源共用)
// ============================================================================
template <class Src>
static void PrintStats(const Src& S, const std::vector<PlaneStat>* pre) {
    std::printf("%-10s %12s %12s %12s %8s %8s\n",
                "plane", "min", "max", "mean", "zero%", ">255");
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const int lv = id / 9, s = (id % 9) / 3, d = id % 3;
        char name[32];
        std::snprintf(name, sizeof(name), "GL%s%c%c", GL_TAG[lv], CH_TAG[s], CH_TAG[d]);

        double mn, mx, mean; size_t zero, over;
        if (pre && !(*pre)[id].missing) {
            const PlaneStat& st = (*pre)[id];
            mn = st.mn; mx = st.mx; mean = st.sum / S.npix; zero = st.zero; over = st.over;
        } else {
            mn = 1e30; mx = -1e30; double sum = 0.0; zero = 0; over = 0;
            for (size_t p = 0; p < S.npix; ++p) {
                const double v = S.PlaneValue(p, lv, s, d);
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                sum += v;
                if (v == 0.0)  ++zero;
                if (v > 255.0) ++over;
            }
            mean = sum / S.npix;
        }
        std::printf("%-10s %12.5f %12.5f %12.5f %7.2f%% %8zu\n",
                    name, mn, mx, mean, 100.0 * zero / S.npix, over);
    }
}

template <class Src>
static void Probe(const Src& S, int row, int col, int gray, RoundMode rm) {
    if (row < 0 || row >= S.rows || col < 0 || col >= S.cols) {
        std::cerr << "[ERROR] probe 座標超出範圍\n"; return; }
    const size_t p = static_cast<size_t>(row) * S.cols + col;
    std::printf("pixel (row=%d, col=%d)  linear index = %zu\n\n", row, col, p);

    std::printf("%-6s", "GL");
    for (int s = 0; s < 3; ++s)
        for (int d = 0; d < 3; ++d) std::printf("%12c%c", CH_TAG[s], CH_TAG[d]);
    std::printf("\n");
    for (int lv = 0; lv < GL_COUNT; ++lv) {
        std::printf("%-6s", GL_TAG[lv]);
        for (int s = 0; s < 3; ++s)
            for (int d = 0; d < 3; ++d)
                std::printf("%13.5f", static_cast<double>(S.PlaneValue(p, lv, s, d)));
        std::printf("\n");
    }
    if (gray <= 0) return;

    // 三通道的 DG 可能不同, 因此逐通道各印一次
    for (int s = 0; s < 3; ++s) {
        const int   dv = g_dg.At(s, gray);
        const Blend bl = BlendOf(s, gray);
        std::printf("\n%c: gray=%d", CH_TAG[s], gray);
        if (dv != gray) std::printf("  --DG-->  %d", dv);
        std::printf("   -> lerp(GL%s, GL%s, t=%.6f)%s\n",
                    GL_TAG[bl.a], GL_TAG[bl.b], bl.t,
                    bl.fromZero ? "   [由 0 拉線]"
                                : (bl.t > 1.0f ? "   [外插]" : ""));
        float v[3];
        S.Contrib3(p, s, bl, v);
        std::printf("   %c%03d.bmp :", CH_TAG[s], gray);
        for (int d = 0; d < 3; ++d)
            std::printf("  %c=%10.5f ->%4u", CH_TAG[d], v[d], Quant(v[d], rm));
        std::printf("\n");
    }
}

// cluster 額外印出 cluster id
static void ProbeExtra(const ClusterSource& S, int row, int col) {
    const size_t p = static_cast<size_t>(row) * S.cols + col;
    std::printf("cluster id: R=%u  G=%u  B=%u\n",
                S.index[0][p], S.index[1][p], S.index[2][p]);
}
static void ProbeExtra(const PlaneSource&, int, int) {}

// 把 cluster 表展開成 63 張 plane, 供 --make-pack 做交叉驗證 (與 DG 無關)
static bool ExpandToPlaneSource(const ClusterSource& C, PlaneSource& M) {
    M.rows = C.rows; M.cols = C.cols; M.npix = C.npix;
    const size_t total = M.npix * PLANE_COUNT;
    std::printf("[EXPAND] cluster -> %d planes (%.1f MiB)\n",
                PLANE_COUNT, total * sizeof(Val) / 1048576.0);
    try { M.owned.assign(total, Val(0)); }
    catch (const std::bad_alloc&) { std::cerr << "[ERROR] 記憶體不足\n"; return false; }
    M.base = M.owned.data();
    M.clampedAtLoad = false;

#ifdef _OPENMP
#pragma omp parallel for
#endif
    for (int id = 0; id < PLANE_COUNT; ++id) {
        const int lv = id / 9, s = (id % 9) / 3, d = id % 3;
        Val* out = M.owned.data() + static_cast<size_t>(id) * M.npix;
        for (size_t p = 0; p < M.npix; ++p) out[p] = C.PlaneValue(p, lv, s, d);
    }
    return true;
}

// ============================================================================
// 播放清單
// ============================================================================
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

// 純顯示清單: 檔案 -> 1 個; 資料夾 -> 依檔名排序的所有可播檔案
static bool BuildShowList(const fs::path& p, std::vector<PlayItem>& out) {
    out.clear();
    std::error_code ec;
    if (fs::is_directory(p, ec)) {
        out = ScanFolder(p, false);
        if (out.empty()) {
            std::cerr << "[ERROR] 資料夾內找不到可顯示的檔案: " << p.string() << "\n";
            return false;
        }
        std::printf("[SHOW] playlist: %zu 個  <- %s\n", out.size(), p.string().c_str());
        return true;
    }
    if (fs::exists(p, ec)) {
        MediaKind k = KindOf(p);
        if (k == MediaKind::None) k = MediaKind::Image;
        out.push_back({ p, k });
        return true;
    }
    std::cerr << "[ERROR] 找不到路徑: " << p.string() << "\n";
    return false;
}

// ============================================================================
// 純顯示: BMP 原生載入, 像素原值送到 framebuffer (不查 DG / 不查表 / 不過 gamma)
// ============================================================================
static bool LoadForShow(const PlayItem& it, int sw, int sh,
                        std::vector<uint8_t>& buf, int& w, int& h) {
    if (IsBmpPath(it.path)) {
        InImage in;
        if (!ReadBMP(it.path, in)) return false;
        buf.swap(in.bgr); w = in.w; h = in.h;
        return true;
    }
    if (sw <= 0 || sh <= 0) {
        std::cerr << "[ERROR] 純顯示的非 BMP 檔需要 --fb 以決定目標尺寸\n";
        return false;
    }
    std::cerr << "[WARN] " << it.path.filename().string()
              << " 非 BMP, 經 ffmpeg 解碼, 像素值會被重取樣\n";
    InImage in;
    if (!LoadFrame(it.path, sw, sh, in)) return false;
    buf.swap(in.bgr); w = in.w; h = in.h;
    return true;
}

// ============================================================================
// 按鍵 / GPIO 開關
// ============================================================================
enum class Act { None, Next, Prev, Quit, Resync };

// ---- 單一 GPIO 輸入線 ----
struct GpioLine {
    int  fd    = -1;        // char dev: line handle fd / sysfs: value fd
    bool sysfs = false;
    int  num   = -1;

    bool OpenChar(const std::string& chip, int line, bool pullUp) {
        const int cfd = ::open(chip.c_str(), O_RDONLY);
        if (cfd < 0) {
            std::cerr << "[ERROR] open " << chip << ": " << std::strerror(errno)
                      << " (需要 root)\n";
            return false;
        }
        struct gpiohandle_request req{};
        req.lineoffsets[0] = static_cast<uint32_t>(line);
        req.lines = 1;
        req.flags = GPIOHANDLE_REQUEST_INPUT;
#ifdef GPIOHANDLE_REQUEST_BIAS_PULL_UP
        if (pullUp) req.flags |= GPIOHANDLE_REQUEST_BIAS_PULL_UP;
#endif
        std::snprintf(req.consumer_label, sizeof(req.consumer_label), "cdmc-btn");

        if (ioctl(cfd, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
            req.flags = GPIOHANDLE_REQUEST_INPUT;          // 舊 kernel 不支援 bias
            if (ioctl(cfd, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
                std::cerr << "[ERROR] GET_LINEHANDLE " << chip << ":" << line
                          << " -> " << std::strerror(errno)
                          << " (線可能被其他程式佔用)\n";
                ::close(cfd); return false;
            }
            if (pullUp) std::cerr << "[WARN] kernel 不支援內部上拉, 請外接 10k 到 3.3V\n";
        }
        ::close(cfd);
        fd = req.fd; sysfs = false; num = line;
        std::printf("[GPIO] %s line %d 已開啟\n", chip.c_str(), line);
        return true;
    }

    bool OpenSysfs(int gpio) {
        char dir[128], path[160];
        std::snprintf(dir, sizeof(dir), "/sys/class/gpio/gpio%d", gpio);
        if (!fs::exists(dir)) {
            std::ofstream ex("/sys/class/gpio/export");
            if (!ex) { std::cerr << "[ERROR] 無法 export gpio (需要 root)\n"; return false; }
            ex << gpio; ex.close();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
        std::snprintf(path, sizeof(path), "%s/direction", dir);
        { std::ofstream d(path); if (d) d << "in"; }
        std::snprintf(path, sizeof(path), "%s/value", dir);
        fd = ::open(path, O_RDONLY);
        if (fd < 0) { std::cerr << "[ERROR] open " << path << ": "
                                << std::strerror(errno) << "\n"; return false; }
        sysfs = true; num = gpio;
        std::printf("[GPIO] sysfs gpio%d 已開啟\n", gpio);
        return true;
    }

    int Get() const {
        if (fd < 0) return -1;
        if (sysfs) {
            char c;
            if (::pread(fd, &c, 1, 0) != 1) return -1;
            return (c == '0') ? 0 : 1;
        }
        struct gpiohandle_data d{};
        if (ioctl(fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &d) < 0) return -1;
        return d.values[0];
    }
    void Close() { if (fd >= 0) { ::close(fd); fd = -1; } }
    ~GpioLine() { Close(); }
};

// ---- 設定 ----
struct ButtonCfg {
    std::string chip = "/dev/gpiochip0";
    bool   sysfs = false;
    bool   activeLow = true;       // 開關接 GND, 內部上拉 -> 按下為 0
    bool   toggle = false;         // 撥動開關: 任一狀態變化都算一次
    bool   pullUp = true;
    double debounceMs = 30.0;
    double holdQuitMs = 0.0;       // next 鍵長按幾 ms 視為離開 (0 = 關閉)
    int    nextLine = -1, prevLine = -1, quitLine = -1;
};

// ---- 去彈跳 ----
struct Button {
    GpioLine line;
    bool enabled = false;
    int  stable = -1, sample = -1;
    Clock_::time_point tSample{}, tPress{};
    bool pressed = false, holdFired = false;

    // 0 = 無事件, 1 = 觸發, 2 = 長按
    int Poll(const ButtonCfg& c) {
        if (!enabled) return 0;
        const int v = line.Get();
        if (v < 0) return 0;
        const auto now = Clock_::now();
        if (v != sample) { sample = v; tSample = now; }

        int ev = 0;
        if (sample != stable &&
            std::chrono::duration<double, std::milli>(now - tSample).count() >= c.debounceMs) {
            const int prev = stable;
            stable = sample;
            const bool active = c.activeLow ? (stable == 0) : (stable == 1);
            if (prev < 0)        ev = 0;          // 首次取樣, 不觸發
            else if (c.toggle)   ev = 1;          // 撥動開關: 每次撥都換
            else if (active)     ev = 1;          // 按鈕: 只在按下瞬間
            pressed = active; tPress = now; holdFired = false;
        }
        if (!c.toggle && c.holdQuitMs > 0 && pressed && !holdFired &&
            std::chrono::duration<double, std::milli>(now - tPress).count() >= c.holdQuitMs) {
            holdFired = true; return 2;
        }
        return ev;
    }
};

struct ButtonSet {
    ButtonCfg c;
    Button next, prev, quit;
    bool any = false;

    bool Init(const ButtonCfg& cfg) {
        c = cfg;
        auto open1 = [&](Button& b, int line, const char* tag) {
            if (line < 0) return;
            const bool ok = c.sysfs ? b.line.OpenSysfs(line)
                                    : b.line.OpenChar(c.chip, line, c.pullUp);
            if (!ok) { std::cerr << "[WARN] " << tag << " 按鍵開啟失敗, 略過\n"; return; }
            b.enabled = true; any = true;
        };
        open1(next, c.nextLine, "next");
        open1(prev, c.prevLine, "prev");
        open1(quit, c.quitLine, "quit");
        if (any)
            std::printf("[GPIO] mode=%s  active=%s  debounce=%.0f ms%s\n",
                        c.toggle ? "toggle(撥動)" : "edge(按下)",
                        c.activeLow ? "LOW" : "HIGH", c.debounceMs,
                        c.holdQuitMs > 0 ? "  長按=離開" : "");
        return any;
    }

    Act Poll() {
        if (!any) return Act::None;
        const int q = quit.Poll(c);
        if (q) return Act::Quit;
        const int p = prev.Poll(c);
        if (p) return Act::Prev;
        const int n = next.Poll(c);
        if (n == 2) return Act::Quit;              // 長按
        if (n == 1) return Act::Next;
        return Act::None;
    }
};

static bool ParseBtnSpec(const std::string& s, ButtonCfg& c, int& line) {
    const size_t k = s.find(':');
    if (k == std::string::npos) { line = std::atoi(s.c_str()); return line >= 0; }
    std::string chip = s.substr(0, k);
    line = std::atoi(s.c_str() + k + 1);
    if (chip.find('/') == std::string::npos)
        chip = (chip.rfind("gpiochip", 0) == 0) ? ("/dev/" + chip)
                                                : ("/dev/gpiochip" + chip);
    c.chip = chip;
    return line >= 0;
}

// ---- 鍵盤 + GPIO 統一輪詢 ----
//   n = 下一個, b/p = 上一個, space = 暫停/繼續, q/ESC = 離開
//   回傳 Resync 代表「時間基準需要重設」(暫停結束)
static Act PumpKeys(RawTty& tty, ButtonSet* btn) {
    if (btn) { const Act a = btn->Poll(); if (a != Act::None) return a; }

    const int k = tty.Poll();
    switch (k) {
    case 'q': case 'Q': case 27:  return Act::Quit;
    case 'n': case 'N':           return Act::Next;
    case 'b': case 'B':
    case 'p': case 'P':           return Act::Prev;
    case ' ': {
        std::printf("[PAUSE] 任意鍵繼續, q 離開\n"); std::fflush(stdout);
        while (!g_stop) {
            const int c = tty.Poll();
            if (c == 'q' || c == 'Q' || c == 27) return Act::Quit;
            if (c != 0) break;
            if (btn) {
                const Act a = btn->Poll();
                if (a == Act::Quit) return Act::Quit;
                if (a != Act::None) break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return Act::Resync;
    }
    default: return Act::None;
    }
}
static inline Act PumpKeys(RawTty& tty) { return PumpKeys(tty, nullptr); }

// 等待事件; timeoutMs <= 0 = 無限等 (純手動切換)
static Act WaitEvent(RawTty& tty, ButtonSet& btn, double timeoutMs) {
    const auto t0 = Clock_::now();
    for (;;) {
        if (g_stop) return Act::Quit;
        const Act a = PumpKeys(tty, &btn);
        if (a == Act::Resync) continue;
        if (a != Act::None)   return a;
        if (timeoutMs > 0 && MsSince(t0) >= timeoutMs) return Act::Next;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// 非阻塞讀 stdin 行 (--serve 用, 讓 GPIO 能同時被輪詢)
struct LineReader {
    std::string pending;
    int Get(std::string& out, int timeoutMs) {      // 1=有一行 0=無 -1=EOF
        for (;;) {
            const size_t nl = pending.find('\n');
            if (nl != std::string::npos) {
                out = pending.substr(0, nl);
                pending.erase(0, nl + 1);
                if (!out.empty() && out.back() == '\r') out.pop_back();
                return 1;
            }
            struct pollfd pf{ STDIN_FILENO, POLLIN, 0 };
            const int r = ::poll(&pf, 1, timeoutMs);
            if (r <= 0) return 0;
            char b[512];
            const ssize_t k = ::read(STDIN_FILENO, b, sizeof(b));
            if (k == 0) return -1;
            if (k < 0)  return (errno == EINTR) ? 0 : -1;
            pending.append(b, static_cast<size_t>(k));
        }
    }
};

// ============================================================================
// 設定
// ============================================================================
enum class Content { None, Pattern, Uniform, Ori, InFile, Play, Show };

struct Config {
    // 來源
    fs::path csvDir, packPath, makePack, binPath;
    bool     fromFlash = false;
    uint32_t flashOffset = 0;
    fs::path saveBinPath;
    int      rows = DEFAULT_ROWS, cols = DEFAULT_COLS;
    int      dumpHex = 0;

    // 內容
    Content  content = Content::None;
    int      src = 0, gray = 0;
    bool     colorAll = true;
    bool     renderR = true, renderG = true, renderB = true;
    int      uniR = -1, uniG = -1, uniB = -1;
    fs::path inFile, playDir, showPath, baseDir;

    // 輸出
    bool     fbMode = false, serveMode = false, alsoBmp = false, vtGraphics = false;
    std::string fbDev = "/dev/fb0";
    fs::path outBmp, outFolder = ".";
    int      zoom = 1;
    bool     fit = false;

    // 播放
    double   dwell = 5.0, playFps = 30.0, showDelayMs = 2000.0;
    bool     loopPlay = false, shufflePlay = false, recursePlay = false, noComp = false;

    // 數值
    RoundMode rmode = RoundMode::Trunc;
    ClampWhen cwhen = ClampWhen::Out;

    // DG
    fs::path    dgFile;
    std::string dgInline, dgInlineR, dgInlineG, dgInlineB;
    bool        dgInterp = false;
    bool        dgDump   = false;

    // 診斷
    bool doStats = false;
    int  probeRow = -1, probeCol = -1;
};

// ============================================================================
// 模式一: 資料夾輪播 (補償)
// ============================================================================
template <class Src>
static int RunSlideshow(const Src& S, const GammaLut& gl, const Config& cfg,
                        Framebuffer& fb) {
    std::error_code ec;
    if (!fs::is_directory(cfg.playDir, ec)) {
        std::cerr << "[ERROR] 不是資料夾: " << cfg.playDir.string() << "\n"; return 41; }

    std::vector<PlayItem> items = ScanFolder(cfg.playDir, cfg.recursePlay);
    if (items.empty()) {
        std::cerr << "[ERROR] " << cfg.playDir.string() << " 內沒有可播放的檔案\n"; return 41; }
    if (!HaveFfmpeg()) {
        std::cerr << "[ERROR] 找不到 ffmpeg, 無法解碼 (apt install ffmpeg)\n"; return 42; }

    const long n = static_cast<long>(items.size());
    std::printf("[PLAY] %ld 檔  fps=%.2f  dwell=%.1fs%s%s%s%s\n",
                n, cfg.playFps, cfg.dwell, cfg.loopPlay ? "  loop" : "",
                cfg.shufflePlay ? "  shuffle" : "", cfg.noComp ? "  [不補償]" : "",
                g_dg.any ? "  [DG on]" : "");
    std::printf("[KEY]  n=下一個  b=上一個  space=暫停  q=離開\n");

    RawTty tty; tty.Enable();
    std::mt19937 rng(std::random_device{}());
    if (cfg.shufflePlay) std::shuffle(items.begin(), items.end(), rng);

    std::vector<uint8_t> buf;
    InImage in; in.w = S.cols; in.h = S.rows;
    const auto frameDT = Sec(cfg.playFps > 0.0 ? 1.0 / cfg.playFps : 0.0);

    long idx = 0, consecutiveFail = 0;

    while (!g_stop) {
        const PlayItem& it = items[idx];
        const bool isVid = (it.kind == MediaKind::Video);
        long   step = 1;
        size_t nf = 0, dropped = 0;
        double compMs = 0.0;
        Act    act = Act::None;

        FfmpegSource src;
        if (!src.Open(it.path, S.cols, S.rows, isVid ? cfg.playFps : 0.0, isVid ? 0 : 1)) {
            std::cerr << "[WARN] 無法啟動解碼, 跳過 " << it.path.filename().string() << "\n";
        } else if (isVid) {
            auto next = Clock_::now();
            bool first = true;
            while (!g_stop) {
                act = PumpKeys(tty);
                if (act == Act::Resync) { next = Clock_::now(); act = Act::None; }
                if (act != Act::None) break;

                if (!src.ReadFrame(in.bgr)) break;              // EOF

                if (first) { next = Clock_::now(); first = false; }
                else if (frameDT.count() > 0 && Clock_::now() > next + frameDT) {
                    ++dropped; next += frameDT; continue;       // 補償跟不上就整格丟掉
                }

                const auto c0 = Clock_::now();
                if (cfg.noComp) buf = in.bgr;
                else            ApplyImage(S, in, gl, cfg.rmode, buf);
                compMs += MsSince(c0);

                if (frameDT.count() > 0) { std::this_thread::sleep_until(next); next += frameDT; }
                fb.Blit(buf, S.cols, S.rows);
                ++nf;
            }
        } else {
            if (src.ReadFrame(in.bgr)) {
                const auto c0 = Clock_::now();
                if (cfg.noComp) buf = in.bgr;
                else            ApplyImage(S, in, gl, cfg.rmode, buf);
                compMs += MsSince(c0);
                fb.Blit(buf, S.cols, S.rows);
                nf = 1;

                auto until = Clock_::now() + Sec(cfg.dwell);
                while (!g_stop && Clock_::now() < until) {
                    act = PumpKeys(tty);
                    if (act == Act::Resync) {
                        until = Clock_::now() + Sec(cfg.dwell); act = Act::None; continue; }
                    if (act != Act::None) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
            } else {
                std::cerr << "[WARN] 解碼失敗, 跳過 " << it.path.filename().string() << "\n";
            }
        }
        src.Close();

        if (act == Act::Quit) g_stop = 1;
        if (act == Act::Prev) step = -1;

        std::printf("[PLAY] %3ld/%ld  %-28s %5zu frame  comp %6.2f ms/f  drop %zu\n",
                    idx + 1, n, it.path.filename().string().c_str(),
                    nf, nf ? compMs / nf : 0.0, dropped);
        std::fflush(stdout);

        consecutiveFail = (nf == 0) ? consecutiveFail + 1 : 0;
        if (consecutiveFail >= n) {
            std::cerr << "[ERROR] 連續 " << n << " 個檔案都無法播放, 停止\n";
            tty.Disable(); return 43;
        }

        idx += step;
        if (idx >= n) {
            if (!cfg.loopPlay) break;
            idx = 0;
            if (cfg.shufflePlay) std::shuffle(items.begin(), items.end(), rng);
        } else if (idx < 0) {
            idx = cfg.loopPlay ? n - 1 : 0;
        }
    }
    tty.Disable();
    return 0;
}

// 純顯示輪播 (不需要補償資料, 也不套 DG)
static int RunShowLoop(Framebuffer& fb, const Config& cfg) {
    std::vector<PlayItem> pl;
    if (!BuildShowList(cfg.showPath, pl)) return 42;

    std::vector<uint8_t> buf;
    int w = 0, h = 0;
    bool any = false;
    const auto tAll0 = Clock_::now();

    for (size_t k = 0; k < pl.size() && !g_stop; ++k) {
        const auto t0 = Clock_::now();
        if (!LoadForShow(pl[k], fb.sw, fb.sh, buf, w, h)) continue;
        if (cfg.zoom > 1) ZoomIntBGR(buf, w, h, cfg.zoom);
        if (cfg.fit)      FitToScreen(buf, w, h, fb.sw, fb.sh);
        if (w > fb.sw || h > fb.sh)
            std::cerr << "[WARN] 影像 " << w << "x" << h << " 大於螢幕 "
                      << fb.sw << "x" << fb.sh << ", 超出部分被裁切"
                      << (cfg.fit ? "\n" : " (可加 --fit)\n");
        fb.Clear(0);                       // 小圖蓋大圖時清掉殘影
        fb.Blit(buf, w, h);
        any = true;

        std::printf("[SHOW] (%zu/%zu) %-28s %dx%d  %.2f ms\n",
                    k + 1, pl.size(), pl[k].path.filename().string().c_str(),
                    w, h, MsSince(t0));

        if (cfg.alsoBmp) {
            char nm[128];
            std::snprintf(nm, sizeof(nm), "%s_show.bmp", pl[k].path.stem().string().c_str());
            if (WriteBMP24(cfg.outFolder / nm, w, h, buf))
                std::printf("[SHOW] also wrote %s\n", nm);
        }
        if (k + 1 < pl.size() && cfg.showDelayMs > 0)
            std::this_thread::sleep_for(
                std::chrono::milliseconds(static_cast<long>(cfg.showDelayMs)));
    }
    if (!any) return 43;
    std::printf("[SHOW] done, total %.0f ms\n", MsSince(tAll0));
    return 0;
}

// ============================================================================
// 模式二: 常駐 stdin 服務
// ============================================================================
template <class Src>
static int RunServe(const Src* S, const GammaLut& gl, const Config& cfg,
                    Framebuffer& fb) {
    std::cerr << "[SERVE] R|G|B <gray> / W <gray> / W <r> <g> <b> / C <r> <g> <b>\n"
                 "        O <r> <g> <b> (不補償) / I <file> / S <file|dir> / N / P\n"
                 "        D off | D <file> | D [R|G|B] <a:b,c:d> (熱換 DG) / q\n";
    if (!S) std::cerr << "[SERVE] 無補償資料: 只有 S / N / P / O / D 可用\n";

    std::vector<uint8_t> buf;
    int bw = S ? S->cols : 0, bh = S ? S->rows : 0;
    std::vector<PlayItem> playlist;
    size_t plPos = 0;

    auto blitCur = [&](int w, int h) {
        std::vector<uint8_t> tmp;
        if (cfg.zoom > 1) { tmp = buf; ZoomIntBGR(tmp, w, h, cfg.zoom); fb.Blit(tmp, w, h); }
        else fb.Blit(buf, w, h);
    };

    auto doShow = [&](const PlayItem& it) -> bool {
        int w = 0, h = 0;
        if (!LoadForShow(it, fb.sw, fb.sh, buf, w, h)) return false;
        if (cfg.fit) FitToScreen(buf, w, h, fb.sw, fb.sh);
        fb.Clear(0);
        bw = w; bh = h;
        return true;
    };

    // 啟動時若已指定 --show, 先顯示第一張
    if (!cfg.showPath.empty() && BuildShowList(cfg.showPath, playlist) && !playlist.empty()) {
        if (doShow(playlist[0])) { plPos = 0; blitCur(bw, bh); }
    }

    std::cout << "READY" << std::endl;
    std::string line;

    while (!g_stop && std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string tok;
        if (!(iss >> tok)) continue;
        if (tok == "q" || tok == "quit" || tok == "exit") break;

        const char c = static_cast<char>(std::toupper((unsigned char)tok[0]));
        const auto t0 = Clock_::now();
        bool ok = false;

        // ---- DG 熱換 (不需補償資料) ----
        if (c == 'D') {
            std::string rest;
            std::getline(iss, rest);
            const size_t s0 = rest.find_first_not_of(" \t");
            if (s0 == std::string::npos) rest.clear();
            else rest = rest.substr(s0, rest.find_last_not_of(" \t\r") - s0 + 1);

            if (rest.empty() || rest == "off" || rest == "OFF") {
                g_dg.Identity(); InitBlendLut();
                std::cout << "OK DG off" << std::endl; continue;
            }
            // 可選的通道前綴: D R 1:2,...
            int mask = 0b111;
            if (rest.size() >= 2 && (rest[1] == ' ' || rest[1] == '\t')) {
                const char ch = static_cast<char>(std::toupper((unsigned char)rest[0]));
                if (ch == 'R' || ch == 'G' || ch == 'B') {
                    mask = (ch == 'R') ? 0b001 : (ch == 'G') ? 0b010 : 0b100;
                    rest = rest.substr(2);
                    const size_t s1 = rest.find_first_not_of(" \t");
                    rest = (s1 == std::string::npos) ? "" : rest.substr(s1);
                }
            }
            if (rest.empty()) { std::cout << "ERR arg" << std::endl; continue; }

            bool good;
            fs::path cand = rest;
            if (cand.is_relative() && !cfg.baseDir.empty()) cand = cfg.baseDir / cand;
            std::error_code ec;
            if (fs::is_regular_file(cand, ec)) {
                good = g_dg.LoadFile(cand, cfg.dgInterp);
            } else if (rest.find(':') != std::string::npos ||
                       rest.find(',') != std::string::npos) {
                good = g_dg.LoadInline(rest, mask, cfg.dgInterp);
            } else {
                std::cout << "ERR path" << std::endl; continue;
            }

            InitBlendLut();
            std::cout << "OK DG (畫面未自動重繪, 請再送一次顯示指令)" << std::endl;
            continue;
        }

        if ((c == 'R' || c == 'G' || c == 'B' || c == 'W' || c == 'C' || c == 'I') && !S) {
            std::cout << "ERR no comp data" << std::endl; continue;
        }

        if (c == 'R' || c == 'G' || c == 'B') {
            int v = 0;
            if (!(iss >> v) || v < 1 || v > 255) { std::cout << "ERR arg" << std::endl; continue; }
            RenderChannel(*S, v, (c == 'R') ? 0 : (c == 'G') ? 1 : 2, cfg.rmode, buf);
            bw = S->cols; bh = S->rows; ok = true;
        }
        else if (c == 'W' || c == 'C' || c == 'O') {
            int a = 0, b = 0, d = 0, r, g, bb;
            if (!(iss >> a)) { std::cout << "ERR arg" << std::endl; continue; }
            if (iss >> b >> d) { r = a; g = b; bb = d; }
            else if (c == 'W') { r = g = bb = a; }
            else { std::cout << "ERR arg" << std::endl; continue; }
            if (r < 0 || r > 255 || g < 0 || g > 255 || bb < 0 || bb > 255) {
                std::cout << "ERR range" << std::endl; continue; }
            if (c == 'O') {
                const int w = S ? S->cols : fb.sw, h = S ? S->rows : fb.sh;
                RenderOri(h, w, r, g, bb, buf);
                bw = w; bh = h;
            } else {
                RenderUniform(*S, r, g, bb, gl, cfg.rmode, buf);
                bw = S->cols; bh = S->rows;
            }
            ok = true;
        }
        else if (c == 'I' || c == 'S') {
            std::string rest;
            std::getline(iss, rest);                       // 允許路徑含空白
            const size_t s0 = rest.find_first_not_of(" \t");
            if (s0 == std::string::npos) { std::cout << "ERR arg" << std::endl; continue; }
            rest = rest.substr(s0, rest.find_last_not_of(" \t\r") - s0 + 1);
            fs::path p = rest;
            if (p.is_relative() && !cfg.baseDir.empty()) p = cfg.baseDir / p;

            if (c == 'I') {
                InImage in;
                if (LoadFrame(p, S->cols, S->rows, in)) {
                    ok = ApplyImage(*S, in, gl, cfg.rmode, buf).ok;
                    bw = S->cols; bh = S->rows;
                }
            } else {
                if (!BuildShowList(p, playlist)) { std::cout << "ERR path" << std::endl; continue; }
                plPos = 0;
                ok = doShow(playlist[plPos]);
            }
        }
        else if (c == 'N' || c == 'P') {
            if (playlist.empty()) { std::cout << "ERR no playlist" << std::endl; continue; }
            plPos = (c == 'N') ? (plPos + 1) % playlist.size()
                               : (plPos + playlist.size() - 1) % playlist.size();
            ok = doShow(playlist[plPos]);
        }
        else { std::cout << "ERR cmd" << std::endl; continue; }

        if (!ok) { std::cout << "ERR build" << std::endl; continue; }
        blitCur(bw, bh);
        std::cout << "OK " << line << " (" << MsSince(t0) << " ms)" << std::endl;
    }
    return 0;
}

// ============================================================================
// 模式三: 單次顯示到 framebuffer
// ============================================================================
template <class Src>
static int ShowOnce(const Src* S, const GammaLut& gl, const Config& cfg,
                    Framebuffer& fb, bool& keepScreen) {
    std::vector<uint8_t> buf;
    int w = S ? S->cols : fb.sw, h = S ? S->rows : fb.sh;
    char nm[128] = "fb_out.bmp";
    const auto t0 = Clock_::now();
    ApplyStat st; st.ok = true;

    switch (cfg.content) {
    case Content::Pattern: {
        const RenderStat rs = RenderChannel(*S, cfg.gray, cfg.src, cfg.rmode, buf);
        std::snprintf(nm, sizeof(nm), "%c%03d.bmp", CH_TAG[cfg.src], cfg.gray);
        std::printf("  sat>255: %zu  <0: %zu\n", rs.over, rs.under);
        break;
    }
    case Content::Uniform: {
        st = RenderUniform(*S, cfg.uniR, cfg.uniG, cfg.uniB, gl, cfg.rmode, buf);
        if (cfg.uniR == cfg.uniG && cfg.uniG == cfg.uniB)
            std::snprintf(nm, sizeof(nm), "W%03d.bmp", cfg.uniR);
        else
            std::snprintf(nm, sizeof(nm), "Wr%03dg%03db%03d.bmp",
                          cfg.uniR, cfg.uniG, cfg.uniB);
        break;
    }
    case Content::Ori: {
        RenderOri(h, w, cfg.uniR, cfg.uniG, cfg.uniB, buf);
        std::snprintf(nm, sizeof(nm), "ori_r%03d_g%03d_b%03d.bmp",
                      cfg.uniR, cfg.uniG, cfg.uniB);
        break;
    }
    case Content::InFile: {
        InImage in;
        if (!LoadFrame(cfg.inFile, S->cols, S->rows, in)) return 17;
        st = ApplyImage(*S, in, gl, cfg.rmode, buf);
        if (!st.ok) return 17;
        std::snprintf(nm, sizeof(nm), "%s_comp.bmp", cfg.inFile.stem().string().c_str());
        break;
    }
    default:
        std::cerr << "[ERROR] ShowOnce: 沒有內容\n"; return 18;
    }

    if (cfg.content == Content::Uniform || cfg.content == Content::InFile)
        std::printf("  sat>255: %zu (%.3f%%)   in>%d: %zu\n",
                    st.over, 100.0 * st.over / (static_cast<size_t>(w) * h),
                    LEVELS[GL_COUNT - 1], st.hiIn);

    if (cfg.zoom > 1) ZoomIntBGR(buf, w, h, cfg.zoom);
    fb.Blit(buf, w, h);
    std::printf("[FB] shown in %.2f ms\n", MsSince(t0));

    if (cfg.alsoBmp) {
        const fs::path op = cfg.outBmp.empty() ? (cfg.outFolder / nm) : cfg.outBmp;
        if (op.has_parent_path()) { std::error_code e2; fs::create_directories(op.parent_path(), e2); }
        if (WriteBMP24(op, w, h, buf))
            std::printf("[FB] also wrote %s\n", op.string().c_str());
    }
    keepScreen = true;            // 單張刻意不還原 KD_TEXT, 畫面留在螢幕上
    return 0;
}

// ============================================================================
// 離線輸出 BMP
// ============================================================================
template <class Src>
static int RunOffline(const Src& S, const GammaLut& gl, const Config& cfg) {
    std::error_code ec;
    std::vector<uint8_t> buf;
    int w = S.cols, h = S.rows;
    char nm[128];

    auto finish = [&](const fs::path& path) -> int {
        if (cfg.zoom > 1) ZoomIntBGR(buf, w, h, cfg.zoom);
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
        if (!WriteBMP24(path, w, h, buf)) return 14;
        std::printf("[Done] %s (%dx%d)\n", path.string().c_str(), w, h);
        return 0;
    };

    // --- 逐像素補償 ---
    if (cfg.content == Content::InFile) {
        InImage in;
        if (!LoadFrame(cfg.inFile, S.cols, S.rows, in)) return 15;
        std::printf("[Apply] gamma=%.4f  round=%s  DG=%s\n", GAMMA,
                    cfg.rmode == RoundMode::Trunc ? "trunc" : "nearest",
                    g_dg.any ? g_dg.source.c_str() : "off");
        const auto ta = Clock_::now();
        const ApplyStat as = ApplyImage(S, in, gl, cfg.rmode, buf);
        if (!as.ok) return 16;
        std::printf("  sat>255 : %zu (%.3f%%)\n", as.over, 100.0 * as.over / S.npix);
        std::printf("  in>%d   : %zu (%.3f%%)  [外插區, 已計入 DG]\n",
                    LEVELS[GL_COUNT - 1], as.hiIn, 100.0 * as.hiIn / S.npix);
        std::printf("[Apply] %.0f ms\n", MsSince(ta));
        std::snprintf(nm, sizeof(nm), "%s_comp.bmp", cfg.inFile.stem().string().c_str());
        return finish(cfg.outBmp.empty() ? (cfg.outFolder / nm) : cfg.outBmp);
    }

    // --- 均勻目標色 ---
    if (cfg.content == Content::Uniform) {
        const ApplyStat as = RenderUniform(S, cfg.uniR, cfg.uniG, cfg.uniB,
                                           gl, cfg.rmode, buf);
        if (!as.ok) return 16;
        std::printf("  sat>255 : %zu (%.3f%%)   in>%d: %zu\n",
                    as.over, 100.0 * as.over / S.npix, LEVELS[GL_COUNT - 1], as.hiIn);
        if (cfg.uniR == cfg.uniG && cfg.uniG == cfg.uniB)
            std::snprintf(nm, sizeof(nm), "W%03d.bmp", cfg.uniR);
        else
            std::snprintf(nm, sizeof(nm), "Wr%03dg%03db%03d.bmp",
                          cfg.uniR, cfg.uniG, cfg.uniB);
        return finish(cfg.outBmp.empty() ? (cfg.outFolder / nm) : cfg.outBmp);
    }

    // --- 純色不補償 ---
    if (cfg.content == Content::Ori) {
        if (!cfg.uniR && !cfg.uniG && !cfg.uniB)
            std::cerr << "[WARN] --ori 三通道皆 0, 畫面全黑\n";
        RenderOri(S.rows, S.cols, cfg.uniR, cfg.uniG, cfg.uniB, buf);
        std::snprintf(nm, sizeof(nm), "ori_r%03d_g%03d_b%03d.bmp",
                      cfg.uniR, cfg.uniG, cfg.uniB);
        return finish(cfg.outBmp.empty() ? (cfg.outFolder / nm) : cfg.outBmp);
    }

    // --- 批次輸出單通道補償圖案 ---
    fs::create_directories(cfg.outFolder, ec);
    if (ec && !fs::is_directory(cfg.outFolder)) {
        std::cerr << "[ERROR] mkdir " << cfg.outFolder.string()
                  << ": " << ec.message() << "\n"; return 13;
    }

    std::vector<int> grays;
    if (cfg.gray > 0) grays.push_back(cfg.gray);
    else for (int i = 0; i < GL_COUNT; ++i) grays.push_back(LEVELS[i]);

    std::printf("[Render] %dx%d  round=%s  zoom=%d  DG=%s\n", S.cols, S.rows,
                cfg.rmode == RoundMode::Trunc ? "trunc" : "nearest", cfg.zoom,
                g_dg.any ? g_dg.source.c_str() : "off");

    const auto t0 = Clock_::now();
    int written = 0;
    for (int g : grays) {
        for (int s = 0; s < 3; ++s) {
            if ((s == 0 && !cfg.renderR) || (s == 1 && !cfg.renderG) ||
                (s == 2 && !cfg.renderB)) continue;
            const RenderStat rs = RenderChannel(S, g, s, cfg.rmode, buf);
            w = S.cols; h = S.rows;
            if (cfg.zoom > 1) ZoomIntBGR(buf, w, h, cfg.zoom);
            std::snprintf(nm, sizeof(nm), "%c%03d.bmp", CH_TAG[s], g);
            if (!WriteBMP24(cfg.outFolder / nm, w, h, buf)) return 14;
            ++written;
            std::printf("  %-12s (%dx%d)  DG %3d->%3d  sat>255: %6zu (%.3f%%)   <0: %zu\n",
                        nm, w, h, g, g_dg.At(s, g), rs.over,
                        100.0 * rs.over / S.npix, rs.under);
        }
    }
    std::printf("[Done] %d BMP, %.0f ms -> %s\n", written, MsSince(t0),
                cfg.outFolder.string().c_str());
    return 0;
}

// ============================================================================
// 派送: 一份泛型主流程, 兩種來源共用
// ============================================================================
template <class Src>
static int RunWithSource(const Src* S, const GammaLut& gl, Config& cfg) {
    // 診斷
    if (cfg.doStats) {
        if (!S) { std::cerr << "[ERROR] --stats 需要補償資料\n"; return 1; }
        const std::vector<PlaneStat>* pre = nullptr;
        if constexpr (std::is_same_v<Src, PlaneSource>)
            if (!S->stats.empty()) pre = &S->stats;
        PrintStats(*S, pre);
        return 0;
    }
    if (cfg.probeRow >= 0) {
        if (!S) { std::cerr << "[ERROR] --probe 需要補償資料\n"; return 1; }
        ProbeExtra(*S, cfg.probeRow, cfg.probeCol);
        Probe(*S, cfg.probeRow, cfg.probeCol, cfg.gray, cfg.rmode);
        return 0;
    }

    // Framebuffer 路徑
    if (cfg.fbMode) {
        Framebuffer fb;
        if (!fb.Open(cfg.fbDev.c_str())) return 40;
        VtGuard vt; vt.Enter(cfg.vtGraphics);
        fb.Clear(0);

        int rc = 0;
        if (cfg.content == Content::Show) {
            rc = RunShowLoop(fb, cfg);
            vt.restore = false;                    // 讓最後一張留在螢幕上
        } else if (cfg.serveMode) {
            rc = RunServe(S, gl, cfg, fb);
            fb.Clear(0);
        } else if (cfg.content == Content::Play) {
            if (!S) { std::cerr << "[ERROR] --play 需要補償資料\n"; rc = 1; }
            else { rc = RunSlideshow(*S, gl, cfg, fb); fb.Clear(0); }
        } else {
            if (!S) { std::cerr << "[ERROR] 此模式需要補償資料\n"; rc = 1; }
            else {
                bool keep = false;
                rc = ShowOnce(S, gl, cfg, fb, keep);
                vt.restore = !keep;
            }
        }
        vt.Leave();
        fb.Close();
        return rc;
    }

    // 離線路徑
    if (cfg.content == Content::Show) {
        std::vector<PlayItem> pl;
        if (!BuildShowList(cfg.showPath, pl)) return 42;
        std::error_code ec;
        fs::create_directories(cfg.outFolder, ec);
        std::cerr << "[SHOW] 未指定 --fb, 改為輸出正規化 24bpp BMP 到 "
                  << cfg.outFolder.string() << "\n";
        for (const auto& it : pl) {
            std::vector<uint8_t> buf; int w = 0, h = 0;
            if (!LoadForShow(it, 0, 0, buf, w, h)) return 15;
            if (cfg.zoom > 1) ZoomIntBGR(buf, w, h, cfg.zoom);
            char nm[128];
            std::snprintf(nm, sizeof(nm), "%s_show.bmp", it.path.stem().string().c_str());
            if (!WriteBMP24(cfg.outFolder / nm, w, h, buf)) return 14;
            std::printf("[Done] %-24s (%dx%d)\n", nm, w, h);
        }
        return 0;
    }

    if (!S) { std::cerr << "[ERROR] 此模式需要 --csv-dir / --pack / --bin / --flash\n"; return 1; }
    return RunOffline(*S, gl, cfg);
}

// ============================================================================
// Usage
// ============================================================================
static void Usage(const char* exe) {
    std::cerr <<
    "Usage: " << exe << " <來源> <內容> [輸出] [選項]\n"
    "\n來源 (擇一; 全部省略 = 只能用 --show 純顯示):\n"
    "  --csv-dir <dir>   讀 63 個 GL<lvl><SRC><DST>.csv (TAB/逗號分隔, level 三位補零)\n"
    "  --pack <file>     從二進位快取 mmap 載入 (CDMCPK03)\n"
    "  --bin <file>      14-bit Index + 16384x21 Rule 的補償 bin\n"
#ifndef NO_FLASH
    "  --flash           從 FT4222 SPI Flash 讀取 (QSPI 1-1-4, CMD 0x6B)\n"
    "  --flash-offset O  起始位址 (預設 0)\n"
    "  --save-bin <p>    順便 dump bin (建議存 /dev/shm 當快取)\n"
#endif
    "  --make-pack <p>   把來源打包成 pack 後結束 (bin 也可, 會展開成 63 planes)\n"
    "  --rows N          預設 " << DEFAULT_ROWS << "        --cols N   預設 " << DEFAULT_COLS << "\n"
    "\n內容 (擇一):\n"
    "  --color R|G|B|all 單通道補償圖案 (預設 all)\n"
    "  --gray N          1..255; 省略則掃全部 7 個 GL\n"
    "  --uniform R G B   均勻目標色, 三來源在線性光空間相加\n"
    "  --white [N]       等同 --uniform N N N (預設 128)\n"
    "  --ori R G B       純色不補償 (校正前基準畫面, 不套 DG)\n"
    "  --in <file>       任意影像/影片首格, 逐像素補償\n"
    "                    尺寸相符的 BMP 走原生讀取 (不重取樣), 其餘經 ffmpeg\n"
    "  --play <dir>      輪播資料夾 (需 ffmpeg); n/b/space/q 控制\n"
    "  --show <file|dir> 純顯示: 不查 DG、不查表、不內插、不過 gamma\n"
    "  --dir <folder>    --show / --in 相對路徑的基底\n"
    "\nDG (輸入灰階重映射, 每通道 256 筆 / 共 768, 作用在 Blend 之前):\n"
    "  --dg <file>       .csv / .txt。有表頭時依表頭決定欄位順序:\n"
    "                      GL,R,G,B   每階三通道各自對應 (建議, 256 列 = 完整表)\n"
    "                      GL,V       三通道共用\n"
    "                    無表頭時: 每行 4 欄 (src dstR dstG dstB) 或 2 欄 (src dst),\n"
    "                    或共 768 個值 (R256+G256+B256), 或共 256 個值\n"
    "                    支援 # 與 // 註解、UTF-8 BOM、CRLF\n"
    "  --dg-map <list>   三通道共用的行內指定, 如 \"1:2,192:193,200:202\"\n"
    "  --dg-map-r <list> 只改 R 通道 (另有 --dg-map-g / --dg-map-b)\n"
    "  --dg-fill I|interp  稀疏 anchor 以外: identity(預設)維持原值 / interp 線性內插\n"
    "  --dg-dump         印出 256 x 3 對照表後繼續執行\n"
    "  (不影響 --ori / --show / --make-pack)\n"
    "\n輸出:\n"
    "  [outFolder]       位置參數, 預設 .\n"
    "  --out <bmp>       單張輸出路徑\n"
    "  --fb              渲染後直接寫入 framebuffer\n"
    "  --fbdev <path>    預設 /dev/fb0\n"
    "  --vt              顯示前把 console 切到圖形模式\n"
    "  --also-bmp        --fb 時順便存檔\n"
    "  --serve           常駐: 資料只讀一次, stdin 每行即時顯示\n"
    "      R|G|B <gray> / W <gray> / W <r> <g> <b> / C <r> <g> <b>\n"
    "      O <r> <g> <b> (不補償) / I <file> / S <file|dir> / N / P\n"
    "      D off | D <file> | D [R|G|B] <a:b,c:d>  (熱換 DG) / q\n"
    "  --zoom N          整數倍最近鄰放大\n"
    "  --fit             純顯示時影像大於螢幕就等比縮小 (最近鄰)\n"
    "\n播放:\n"
    "  --dwell S         靜態圖停留秒數 (預設 5)\n"
    "  --fps F           影片 fps (預設 30; 0 = 全速不控時)\n"
    "  --delay MS        --show 資料夾輪播間隔 (預設 2000)\n"
    "  --loop --shuffle --recursive --no-comp\n"
    "\n數值:\n"
    "  --gamma G         線性光合成 gamma (預設 2.2; 1.0 = 碼直接相加)\n"
    "  --round trunc|nearest   預設 trunc (與上游 BMP 一致)\n"
    "  --clamp out|load        預設 out (僅 CSV 來源有意義)\n"
    "\n診斷:\n"
    "  --stats           印每張平面的 min/max/mean/zero%/>255\n"
    "  --probe R C       印該 pixel 的 63 個值, 配合 --gray 顯示 DG + 內插結果\n"
    "  --dump-hex N      印出 bin 前 N bytes\n"
    "\nLevels = { 24, 32, 64, 96, 128, 192, 224 }\n"
    "\n範例:\n"
    "  " << exe << " --csv-dir ./GLcsv --make-pack ./maps.pack\n"
    "  " << exe << " --pack ./maps.pack --color all ./out\n"
    "  " << exe << " --bin ./test.bin --in auo.bmp --out comp.bmp\n"
    "  " << exe << " --bin ./test.bin --dg ./dg.txt --dg-fill interp --in auo.bmp\n"
    "  " << exe << " --bin ./test.bin --dg-map \"1:2,192:193,200:202\" --dg-dump --white 200\n"
    "  sudo " << exe << " --pack ./maps.pack --play ./test --loop --vt\n"
    "  sudo " << exe << " --flash --serve --vt\n"
    "  sudo " << exe << " --fb --vt --show ./pics --delay 3000\n";
}

// ============================================================================
// Main
// ============================================================================
int main(int argc, char* argv[]) {
    if (argc < 2) { Usage(argv[0]); return 1; }

    Config cfg;
    std::vector<std::string> positional;
    bool colorGiven = false, uniformGiven = false, oriGiven = false;

    auto need = [&](int& i, const char* n) -> const char* {
        if (++i >= argc) { std::cerr << "[ERROR] " << n << " needs an argument.\n"; std::exit(1); }
        return argv[i];
    };
    auto need3 = [&](int& i, const char* n, int& a, int& b, int& c) {
        a = std::atoi(need(i, n)); b = std::atoi(need(i, n)); c = std::atoi(need(i, n));
    };

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        // 來源
        if      (a == "--csv-dir")   cfg.csvDir      = need(i, "--csv-dir");
        else if (a == "--pack")      cfg.packPath    = need(i, "--pack");
        else if (a == "--bin")       cfg.binPath     = need(i, "--bin");
        else if (a == "--make-pack") cfg.makePack    = need(i, "--make-pack");
        else if (a == "--flash")     cfg.fromFlash   = true;
        else if (a == "--flash-offset")
            cfg.flashOffset = static_cast<uint32_t>(std::strtoul(need(i, "--flash-offset"), nullptr, 0));
        else if (a == "--save-bin")  cfg.saveBinPath = need(i, "--save-bin");
        else if (a == "--rows")      cfg.rows = std::atoi(need(i, "--rows"));
        else if (a == "--cols")      cfg.cols = std::atoi(need(i, "--cols"));
        else if (a == "--dump-hex")  cfg.dumpHex = std::atoi(need(i, "--dump-hex"));
        // 內容
        else if (a == "--color") {
            const std::string c = need(i, "--color");
            cfg.renderR = cfg.renderG = cfg.renderB = false;
            if      (c == "R" || c == "r") cfg.renderR = true, cfg.src = 0;
            else if (c == "G" || c == "g") cfg.renderG = true, cfg.src = 1;
            else if (c == "B" || c == "b") cfg.renderB = true, cfg.src = 2;
            else if (c == "W" || c == "w") { uniformGiven = true; }
            else if (c == "all" || c == "ALL" || c == "All")
                cfg.renderR = cfg.renderG = cfg.renderB = true;
            else { std::cerr << "[ERROR] --color must be R|G|B|W|all\n"; return 1; }
            colorGiven = true;
        }
        else if (a == "--gray") {
            cfg.gray = std::atoi(need(i, "--gray"));
            if (cfg.gray < 1 || cfg.gray > 255) {
                std::cerr << "[ERROR] --gray must be 1..255\n"; return 1; }
        }
        else if (a == "--uniform" || a == "--test-uniform") {
            need3(i, a.c_str(), cfg.uniR, cfg.uniG, cfg.uniB); uniformGiven = true;
        }
        else if (a == "--white") {
            int v = 128;
            if (i + 1 < argc && argv[i + 1][0] != '-') v = std::atoi(argv[++i]);
            cfg.uniR = cfg.uniG = cfg.uniB = v; uniformGiven = true;
        }
        else if (a == "--ori") {
            if (i + 3 < argc && argv[i + 1][0] != '-')
                need3(i, "--ori", cfg.uniR, cfg.uniG, cfg.uniB);
            oriGiven = true;
        }
        else if (a == "-r") { cfg.uniR = std::atoi(need(i, "-r")); oriGiven = true; }
        else if (a == "-g") { cfg.uniG = std::atoi(need(i, "-g")); oriGiven = true; }
        else if (a == "-b") { cfg.uniB = std::atoi(need(i, "-b")); oriGiven = true; }
        else if (a == "--gray-r") { cfg.uniR = std::atoi(need(i, "--gray-r")); uniformGiven = true; }
        else if (a == "--gray-g") { cfg.uniG = std::atoi(need(i, "--gray-g")); uniformGiven = true; }
        else if (a == "--gray-b") { cfg.uniB = std::atoi(need(i, "--gray-b")); uniformGiven = true; }
        else if (a == "--in")     cfg.inFile   = need(i, "--in");
        else if (a == "--play") { cfg.playDir  = need(i, "--play"); cfg.fbMode = true; }
        else if (a == "--show")   cfg.showPath = need(i, "--show");
        else if (a == "--dir")    cfg.baseDir  = need(i, "--dir");
        // DG
        else if (a == "--dg")       cfg.dgFile    = need(i, "--dg");
        else if (a == "--dg-map")   cfg.dgInline  = need(i, "--dg-map");
        else if (a == "--dg-map-r") cfg.dgInlineR = need(i, "--dg-map-r");
        else if (a == "--dg-map-g") cfg.dgInlineG = need(i, "--dg-map-g");
        else if (a == "--dg-map-b") cfg.dgInlineB = need(i, "--dg-map-b");
        else if (a == "--dg-dump")  cfg.dgDump    = true;
        else if (a == "--dg-fill") {
            const std::string m = need(i, "--dg-fill");
            if      (m == "identity" || m == "id") cfg.dgInterp = false;
            else if (m == "interp")                cfg.dgInterp = true;
            else { std::cerr << "[ERROR] --dg-fill must be identity|interp\n"; return 1; }
        }
        // 輸出
        else if (a == "--out")       cfg.outBmp = need(i, "--out");
        else if (a == "--fb")        cfg.fbMode = true;
        else if (a == "--serve")   { cfg.serveMode = true; cfg.fbMode = true; }
        else if (a == "--fbdev")     cfg.fbDev = need(i, "--fbdev");
        else if (a == "--vt")        cfg.vtGraphics = true;
        else if (a == "--also-bmp")  cfg.alsoBmp = true;
        else if (a == "--zoom")      cfg.zoom = std::atoi(need(i, "--zoom"));
        else if (a == "--fit")       cfg.fit = true;
        // 播放
        else if (a == "--dwell")     cfg.dwell   = std::atof(need(i, "--dwell"));
        else if (a == "--fps")       cfg.playFps = std::atof(need(i, "--fps"));
        else if (a == "--delay")     cfg.showDelayMs = std::atof(need(i, "--delay"));
        else if (a == "--loop")      cfg.loopPlay = true;
        else if (a == "--shuffle")   cfg.shufflePlay = true;
        else if (a == "--recursive") cfg.recursePlay = true;
        else if (a == "--no-comp")   cfg.noComp = true;
        // 數值
        else if (a == "--gamma")     GAMMA = static_cast<float>(std::atof(need(i, "--gamma")));
        else if (a == "--round") {
            const std::string m = need(i, "--round");
            if      (m == "trunc")   cfg.rmode = RoundMode::Trunc;
            else if (m == "nearest") cfg.rmode = RoundMode::Nearest;
            else { std::cerr << "[ERROR] --round must be trunc|nearest\n"; return 1; }
        }
        else if (a == "--clamp") {
            const std::string m = need(i, "--clamp");
            if      (m == "out")  cfg.cwhen = ClampWhen::Out;
            else if (m == "load") cfg.cwhen = ClampWhen::Load;
            else { std::cerr << "[ERROR] --clamp must be out|load\n"; return 1; }
        }
        // 診斷
        else if (a == "--stats") cfg.doStats = true;
        else if (a == "--probe") { cfg.probeRow = std::atoi(need(i, "--probe"));
                                   cfg.probeCol = std::atoi(need(i, "--probe")); }
        else if (a == "-h" || a == "--help") { Usage(argv[0]); return 0; }
        else positional.push_back(a);
    }

    // --- 相容: 位置參數若是 .bin 且未給來源, 視為 --bin ---
    if (!positional.empty() && cfg.binPath.empty() && cfg.csvDir.empty() &&
        cfg.packPath.empty() && !cfg.fromFlash) {
        const fs::path p0 = positional.front();
        if (p0.extension() == ".bin") {
            cfg.binPath = p0;
            positional.erase(positional.begin());
            std::cerr << "[NOTE] 位置參數 " << p0.string() << " 視為 --bin\n";
        }
    }
    if (!positional.empty()) cfg.outFolder = positional.front();

    // --- 路徑基底 ---
    if (!cfg.baseDir.empty()) {
        if (!cfg.showPath.empty() && cfg.showPath.is_relative()) cfg.showPath = cfg.baseDir / cfg.showPath;
        if (!cfg.inFile.empty()   && cfg.inFile.is_relative())   cfg.inFile   = cfg.baseDir / cfg.inFile;
        if (!cfg.playDir.empty()  && cfg.playDir.is_relative())  cfg.playDir  = cfg.baseDir / cfg.playDir;
        // 只給 --dir 而沒指定任何畫面內容 -> 純顯示輪播整個資料夾
        if (cfg.showPath.empty() && cfg.inFile.empty() && cfg.playDir.empty() &&
            !colorGiven && !uniformGiven && !oriGiven)
            cfg.showPath = cfg.baseDir;
    }

    // --- 決定內容 ---
    if      (!cfg.showPath.empty()) cfg.content = Content::Show;
    else if (!cfg.playDir.empty())  cfg.content = Content::Play;
    else if (!cfg.inFile.empty())   cfg.content = Content::InFile;
    else if (oriGiven)              cfg.content = Content::Ori;
    else if (uniformGiven)          cfg.content = Content::Uniform;
    else                            cfg.content = Content::Pattern;

    if (cfg.content == Content::Show && (colorGiven || uniformGiven || oriGiven))
        std::cerr << "[WARN] --show 為純顯示, 忽略 --color / --uniform / --ori / --gray\n";
    if (!cfg.playDir.empty() && cfg.serveMode) {
        std::cerr << "[WARN] --play 與 --serve 同時給定, 採用 --play\n"; cfg.serveMode = false; }

    // uniform / ori 的預設值
    if (cfg.content == Content::Uniform) {
        const int def = (cfg.gray > 0) ? cfg.gray : 128;
        if (cfg.uniR < 0) cfg.uniR = def;
        if (cfg.uniG < 0) cfg.uniG = def;
        if (cfg.uniB < 0) cfg.uniB = def;
        if (cfg.uniR > 255 || cfg.uniG > 255 || cfg.uniB > 255) {
            std::cerr << "[ERROR] uniform 值需為 0..255\n"; return 1; }
    }
    if (cfg.content == Content::Ori) {
        if (cfg.uniR < 0) cfg.uniR = 0;
        if (cfg.uniG < 0) cfg.uniG = 0;
        if (cfg.uniB < 0) cfg.uniB = 0;
    }
    // --fb 單張圖案模式需要唯一通道
    if (cfg.fbMode && !cfg.serveMode && cfg.content == Content::Pattern) {
        const int n = (cfg.renderR?1:0) + (cfg.renderG?1:0) + (cfg.renderB?1:0);
        if (n != 1) { std::cerr << "[WARN] --fb 請給單一 --color, 改用 R\n"; cfg.src = 0; }
        if (cfg.gray <= 0) { std::cerr << "[WARN] 未指定 --gray, 預設 128\n"; cfg.gray = 128; }
    }

    // --- 基本檢查 ---
    if (cfg.rows <= 0 || cfg.cols <= 0) { std::cerr << "[ERROR] rows/cols must be > 0\n"; return 1; }
    if (cfg.zoom < 1 || cfg.zoom > 16)  { std::cerr << "[ERROR] --zoom 需為 1..16\n"; return 1; }
    if (!(cfg.dwell >= 0.0) || cfg.dwell > 3600.0) {
        std::cerr << "[ERROR] --dwell 需為 0..3600\n"; return 1; }
    if (!(cfg.playFps >= 0.0) || cfg.playFps > 240.0) {
        std::cerr << "[ERROR] --fps 需為 0..240\n"; return 1; }
    if (cfg.showDelayMs < 0) cfg.showDelayMs = 0;

    const int nSrc = (!cfg.csvDir.empty() ? 1 : 0) + (!cfg.packPath.empty() ? 1 : 0)
                   + (!cfg.binPath.empty() ? 1 : 0) + (cfg.fromFlash ? 1 : 0);
    if (nSrc > 1) { std::cerr << "[ERROR] 來源只能擇一\n"; return 1; }
    if (nSrc == 0 && cfg.content != Content::Show) {
        std::cerr << "[ERROR] 需要 --csv-dir / --pack / --bin / --flash "
                     "(或用 --show 純顯示)\n\n";
        Usage(argv[0]); return 1;
    }

    // ------------------------------------------------------------------
    // DG 必須在 InitBlendLut() 之前載入完成
    // ------------------------------------------------------------------
    if (!cfg.dgFile.empty()    && !g_dg.LoadFile(cfg.dgFile, cfg.dgInterp))              return 5;
    if (!cfg.dgInline.empty()  && !g_dg.LoadInline(cfg.dgInline,  0b111, cfg.dgInterp))  return 5;
    if (!cfg.dgInlineR.empty() && !g_dg.LoadInline(cfg.dgInlineR, 0b001, cfg.dgInterp))  return 5;
    if (!cfg.dgInlineG.empty() && !g_dg.LoadInline(cfg.dgInlineG, 0b010, cfg.dgInterp))  return 5;
    if (!cfg.dgInlineB.empty() && !g_dg.LoadInline(cfg.dgInlineB, 0b100, cfg.dgInterp))  return 5;
    if (cfg.dgDump) g_dg.Dump();
    if (g_dg.any && (cfg.content == Content::Show || cfg.content == Content::Ori))
        std::cerr << "[WARN] 目前內容為純顯示 / --ori, DG 不會生效\n";
    if (g_dg.any && !cfg.makePack.empty())
        std::cerr << "[WARN] --make-pack 存的是原始 plane, 不含 DG\n";

    InitBlendLut();
    GammaLut gl; gl.Init(GAMMA);
    InstallSignals();
    if (nSrc > 0) std::printf("[GAMMA] %.4f (多來源走線性光相加)\n", GAMMA);

    // ------------------------------------------------------------------
    // 載入來源並派送
    // ------------------------------------------------------------------
    try {
        // ---- plane 來源 ----
        if (!cfg.csvDir.empty() || !cfg.packPath.empty()) {
            PlaneSource M;
            if (!cfg.packPath.empty()) {
                if (!LoadPack(cfg.packPath, M)) return 10;
                if (M.clampedAtLoad && cfg.cwhen == ClampWhen::Out)
                    std::cerr << "[WARN] pack 已於載入時 clamp, --clamp out 無法還原超界值\n";
            } else {
                if (!LoadCsvDir(cfg.csvDir, cfg.rows, cfg.cols,
                                cfg.cwhen == ClampWhen::Load, M)) return 11;
            }
            if (!cfg.makePack.empty()) return SavePack(cfg.makePack, M) ? 0 : 12;
            return RunWithSource(&M, gl, cfg);
        }

        // ---- cluster 來源 ----
        if (!cfg.binPath.empty() || cfg.fromFlash) {
            std::vector<uint8_t> raw;
            if (cfg.fromFlash) {
#ifdef NO_FLASH
                std::cerr << "[ERROR] Flash mode disabled at compile time (NO_FLASH).\n";
                return 30;
#else
                ClusterSource probeC;
                probeC.rows = cfg.rows; probeC.cols = cfg.cols;
                probeC.npix = static_cast<size_t>(cfg.rows) * cfg.cols;
                const size_t flashSize = probeC.ExpectedBytes() + CHECKSUM_BYTES;
                if (cfg.flashOffset >= flashSize - CHECKSUM_BYTES) {
                    std::cerr << "[ERROR] --flash-offset 超出資料區\n"; return 30; }
                const size_t dataBytes = flashSize - CHECKSUM_BYTES - cfg.flashOffset;
                if (!ReadFlashViaFt4222(raw, dataBytes, cfg.flashOffset, flashSize)) return 31;
                if (!cfg.saveBinPath.empty()) {
                    std::ofstream ofs(cfg.saveBinPath, std::ios::binary | std::ios::trunc);
                    if (!ofs) std::cerr << "[WARN] Cannot save bin to "
                                        << cfg.saveBinPath.string() << "\n";
                    else {
                        ofs.write(reinterpret_cast<const char*>(raw.data()),
                                  static_cast<std::streamsize>(raw.size()));
                        std::cout << "Raw bin saved: " << cfg.saveBinPath.string() << "\n";
                    }
                }
#endif
            } else {
                if (!fs::exists(cfg.binPath)) {
                    std::cerr << "[ERROR] File not found: " << cfg.binPath.string() << "\n"; return 2; }
                if (!LoadBinFile(cfg.binPath, raw)) return 3;
            }

            ClusterSource C;
            if (!ParseBin(raw, C, cfg.rows, cfg.cols, cfg.dumpHex)) return 20;
            raw.clear(); raw.shrink_to_fit();

            if (!cfg.makePack.empty()) {
                PlaneSource M;
                if (!ExpandToPlaneSource(C, M)) return 12;
                return SavePack(cfg.makePack, M) ? 0 : 12;
            }
            return RunWithSource(&C, gl, cfg);
        }

        // ---- 無來源: 純顯示 ----
        const PlaneSource* none = nullptr;
        return RunWithSource(none, gl, cfg);
    }
    catch (const std::exception& ex) {
        std::cerr << "[ERROR] " << ex.what() << "\n";
        return 2;
    }
}