//   bin_to_demura_bmp.cpp
// 
//   g++ -O3 -std=c++17 bin_to_demura_bmp.cpp -o bin_to_demura_bmp
//
//   ./bin_to_demura_bmp single <bin_path> <out_dir>
//   ./bin_to_demura_bmp dual <left_bin> <right_bin> <left_dir> <right_dir> <combined_dir>

#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p, 0777)
#endif

static const int DEFAULT_ROWS = 660;
static const int DEFAULT_COLS = 1036;
static const int INDEX_BITS   = 14;
static const int RULE_ROWS    = 16384;
static const int RULE_COLS    = 21; // 7 lv * 3 dst (R, G, B)

static const int LEVELS[7] = { 24, 32, 64, 96, 128, 192, 224 };
static const char CH_NAMES[4] = { 'B', 'G', 'R', 'W' };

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

static void EnsureDir(const std::string& path) {
    std::string current;
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (!current.empty()) MKDIR(current.c_str());
        }
        current += c;
    }
    if (!current.empty()) MKDIR(current.c_str());
}

static bool WriteBMP24(const std::string& path, int width, int height, const uint8_t* bgrTopDown) {
    int rowSize = ((width * 3 + 3) / 4) * 4;
    int padding = rowSize - width * 3;

    BMPFileHeader fh;
    BMPInfoHeader ih;
    ih.biWidth = width;
    ih.biHeight = height;
    ih.biSizeImage = static_cast<uint32_t>(rowSize) * height;
    fh.bfSize = 54 + ih.biSizeImage;

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;

    ofs.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    ofs.write(reinterpret_cast<const char*>(&ih), sizeof(ih));

    uint8_t pad[3] = { 0, 0, 0 };
    for (int y = height - 1; y >= 0; --y) {
        ofs.write(reinterpret_cast<const char*>(bgrTopDown + (size_t)y * width * 3), width * 3);
        if (padding > 0) ofs.write(reinterpret_cast<const char*>(pad), padding);
    }
    return true;
}

struct GammaLut {
    float fwd[8193];
    float invLut[4097];
    float g = 2.2f, inv = 1.0f / 2.2f;

    void Init() {
        for (int i = 0; i <= 8192; ++i)
            fwd[i] = std::pow((1024.0f * i / 8192.0f) / 255.0f, g);
        for (int i = 0; i <= 4096; ++i) {
            float t = (float)i / 4096.0f;
            invLut[i] = 255.0f * std::pow(64.0f * t * t, inv);
        }
    }

    inline float Fwd(float v) const {
        if (v <= 0.0f) return 0.0f;
        if (v >= 1024.0f) return std::pow(v / 255.0f, g);
        float x = v * (8192.0f / 1024.0f);
        int i = (int)x;
        return fwd[i] + (fwd[i + 1] - fwd[i]) * (x - i);
    }

    inline float Inv(float L) const {
        if (L <= 0.0f) return 0.0f;
        if (L >= 64.0f) return 255.0f * std::pow(L, inv);
        float x = std::sqrt(L / 64.0f) * 4096.0f;
        int i = (int)x;
        return invLut[i] + (invLut[i + 1] - invLut[i]) * (x - i);
    }

    inline uint8_t Add3(float a, float b, float c) const {
        float L = Fwd(a) + Fwd(b) + Fwd(c);
        float v = Inv(L);
        if (v <= 0.0f) return 0;
        if (v >= 255.0f) return 255;
        return (uint8_t)v;
    }
};

static inline void Unpack14(const uint8_t* raw, size_t count, std::vector<uint16_t>& out) {
    out.resize(count);
    size_t nBlocks = count / 4;
    for (size_t b = 0; b < nBlocks; ++b) {
        const uint8_t* p = raw + b * 7;
        uint32_t b0 = p[0], b1 = p[1], b2 = p[2], b3 = p[3], b4 = p[4], b5 = p[5], b6 = p[6];
        out[b * 4 + 0] = (uint16_t)((b0 << 6) | (b1 >> 2));
        out[b * 4 + 1] = (uint16_t)(((b1 & 0x03) << 12) | (b2 << 4) | (b3 >> 4));
        out[b * 4 + 2] = (uint16_t)(((b3 & 0x0F) << 10) | (b4 << 2) | (b5 >> 6));
        out[b * 4 + 3] = (uint16_t)(((b5 & 0x3F) << 8) | b6);
    }
}

struct PanelMaps {
    std::vector<uint8_t> maps[4][7]; // [channel: B, G, R, W][level: 0..6], each size = 660 * 1036 * 3
};

static bool ParseBin(const std::string& binPath, PanelMaps& pm, const GammaLut& gl) {
    std::ifstream ifs(binPath, std::ios::binary);
    if (!ifs) return false;

    std::vector<uint8_t> data(4621932);
    if (!ifs.read(reinterpret_cast<char*>(data.data()), 4621932)) return false;

    int npix = DEFAULT_ROWS * DEFAULT_COLS;
    size_t idxBytes = (npix * INDEX_BITS + 7) / 8; // 1196580
    size_t ruleBytes = RULE_ROWS * RULE_COLS;       // 344064

    std::vector<uint16_t> indices[3];
    size_t off = 0;
    for (int s = 0; s < 3; ++s, off += idxBytes)
        Unpack14(data.data() + off, npix, indices[s]);

    const uint8_t* rules[3];
    for (int s = 0; s < 3; ++s, off += ruleBytes)
        rules[s] = data.data() + off;

    // Allocate 28 maps
    for (int ch = 0; ch < 4; ++ch)
        for (int lv = 0; lv < 7; ++lv)
            pm.maps[ch][lv].resize(npix * 3);

    int chSrcMap[3] = { 2, 1, 0 }; // B from src 2, G from src 1, R from src 0

    for (int lv = 0; lv < 7; ++lv) {
        // Single channels: B, G, R
        for (int chIdx = 0; chIdx < 3; ++chIdx) {
            int s = chSrcMap[chIdx];
            uint8_t* out = pm.maps[chIdx][lv].data();
            const uint16_t* idx = indices[s].data();
            const uint8_t* rule = rules[s];

            for (int p = 0; p < npix; ++p) {
                const uint8_t* row = rule + (size_t)idx[p] * RULE_COLS + lv * 3;
                out[p * 3 + 0] = row[2]; // B
                out[p * 3 + 1] = row[1]; // G
                out[p * 3 + 2] = row[0]; // R
            }
        }

        // White W (chIdx = 3)
        uint8_t* outW = pm.maps[3][lv].data();
        const uint16_t* idxR = indices[0].data();
        const uint16_t* idxG = indices[1].data();
        const uint16_t* idxB = indices[2].data();

        for (int p = 0; p < npix; ++p) {
            const uint8_t* rRow = rules[0] + (size_t)idxR[p] * RULE_COLS + lv * 3;
            const uint8_t* gRow = rules[1] + (size_t)idxG[p] * RULE_COLS + lv * 3;
            const uint8_t* bRow = rules[2] + (size_t)idxB[p] * RULE_COLS + lv * 3;

            outW[p * 3 + 0] = gl.Add3(rRow[2], gRow[2], bRow[2]); // B
            outW[p * 3 + 1] = gl.Add3(rRow[1], gRow[1], bRow[1]); // G
            outW[p * 3 + 2] = gl.Add3(rRow[0], gRow[0], bRow[0]); // R
        }
    }
    return true;
}

static void Save28BMPs(const std::string& outDir, const PanelMaps& pm) {
    EnsureDir(outDir);
    for (int ch = 0; ch < 4; ++ch) {
        for (int lv = 0; lv < 7; ++lv) {
            std::string filename = outDir + "/" + CH_NAMES[ch] + std::to_string(LEVELS[lv]) + ".bmp";
            WriteBMP24(filename, DEFAULT_COLS, DEFAULT_ROWS, pm.maps[ch][lv].data());
        }
    }
}

static void StitchAndSave(const std::string& outDir, const PanelMaps& left, const PanelMaps& right) {
    EnsureDir(outDir);
    int outW = 1320, outH = 1036;
    std::vector<uint8_t> combined(outW * outH * 3);

    for (int ch = 0; ch < 4; ++ch) {
        for (int lv = 0; lv < 7; ++lv) {
            const uint8_t* srcL = left.maps[ch][lv].data();
            const uint8_t* srcR = right.maps[ch][lv].data();

            for (int y = 0; y < outH; ++y) {
                for (int x = 0; x < outW; ++x) {
                    size_t dstIdx = ((size_t)y * outW + x) * 3;
                    if (x < 660) {
                        // 上面面板: 順時針旋轉 90° (src_x = y, src_y = 659 - x)
                        int sx = y;
                        int sy = 659 - x;
                        size_t srcIdx = ((size_t)sy * DEFAULT_COLS + sx) * 3;
                        combined[dstIdx + 0] = srcL[srcIdx + 0];
                        combined[dstIdx + 1] = srcL[srcIdx + 1];
                        combined[dstIdx + 2] = srcL[srcIdx + 2];
                    } else {
                        // 下面面板: 順時針旋轉 270° (src_x = 1035 - y, src_y = x - 660)
                        int c = x - 660;
                        int sx = 1035 - y;
                        int sy = c;
                        size_t srcIdx = ((size_t)sy * DEFAULT_COLS + sx) * 3;
                        combined[dstIdx + 0] = srcR[srcIdx + 0];
                        combined[dstIdx + 1] = srcR[srcIdx + 1];
                        combined[dstIdx + 2] = srcR[srcIdx + 2];
                    }
                }
            }

            std::string filename = outDir + "/" + CH_NAMES[ch] + std::to_string(LEVELS[lv]) + ".bmp";
            WriteBMP24(filename, outW, outH, combined.data());
        }
    }
}

int main(int argc, char* argv[]) {
    if (argc < 4) {
        std::cerr << "Usage:\n"
                  << "  " << argv[0] << " single <bin_path> <out_dir>\n"
                  << "  " << argv[0] << " dual <left_bin> <right_bin> <left_dir> <right_dir> <combined_dir>\n";
        return 1;
    }

    std::string mode = argv[1];
    GammaLut gl;
    gl.Init();

    if (mode == "single") {
        std::string binPath = argv[2];
        std::string outDir = argv[3];
        PanelMaps pm;
        if (!ParseBin(binPath, pm, gl)) {
            std::cerr << "[ERROR] Failed to parse BIN: " << binPath << "\n";
            return 1;
        }
        Save28BMPs(outDir, pm);
        std::cout << "[OK] Generated 28 BMPs to " << outDir << "\n";
    } else if (mode == "dual") {
        if (argc < 7) {
            std::cerr << "[ERROR] Dual mode requires 5 path arguments.\n";
            return 1;
        }
        std::string leftBin = argv[2];
        std::string rightBin = argv[3];
        std::string leftDir = argv[4];
        std::string rightDir = argv[5];
        std::string combinedDir = argv[6];

        PanelMaps leftMaps, rightMaps;
        if (!ParseBin(leftBin, leftMaps, gl)) {
            std::cerr << "[ERROR] Failed to parse Left BIN: " << leftBin << "\n";
            return 1;
        }
        if (!ParseBin(rightBin, rightMaps, gl)) {
            std::cerr << "[ERROR] Failed to parse Right BIN: " << rightBin << "\n";
            return 1;
        }

        Save28BMPs(leftDir, leftMaps);
        Save28BMPs(rightDir, rightMaps);
        StitchAndSave(combinedDir, leftMaps, rightMaps);
        std::cout << "[OK] 28 stitched 1320x1036 BMPs saved to " << combinedDir << "\n";
    } else {
        std::cerr << "[ERROR] Unknown mode: " << mode << "\n";
        return 1;
    }
    return 0;
}