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
static const int MAX_CHANNELS = 4;  // R, G, B, W
static const int NUM_LEVELS   = 7;

static const int LEVELS[NUM_LEVELS] = { 24, 32, 64, 96, 128, 192, 224 };
static const char CH_NAMES[MAX_CHANNELS] = { 'R', 'G', 'B', 'W' };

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
    std::vector<uint8_t> maps[MAX_CHANNELS][NUM_LEVELS]; // [0=R, 1=G, 2=B, 3=W][0..6], each size = rows * cols * 3
    int rows{ DEFAULT_ROWS };
    int cols{ DEFAULT_COLS };
};

// 光學獨立計算 W 白色補償圖:
// 參考 C# CDMC_Lib.cs ComputeCompLvW 與 GetCompGLWMinus 原理:
// 在線性亮度 (Luminance) 空間累加 R, G, B 三原色貢獻，再經由反 Gamma 轉回灰階 (四捨五入):
// L_d = (R_d / 255)^g + (G_d / 255)^g + (B_d / 255)^g
// W_d = round( 255 * (L_d)^(1/g) )，固定 gamma = 2.2
static void SynthesizeWhiteMaps(PanelMaps& pm) {
    const float gamma = 2.2f;
    const float invGamma = 1.0f / 2.2f;

    // 建立 256 個灰階的 Gamma 正向查找表
    float fwd[256];
    for (int i = 0; i < 256; ++i) {
        fwd[i] = std::pow(static_cast<float>(i) / 255.0f, gamma);
    }

    int npix = pm.rows * pm.cols;

    for (int lv = 0; lv < NUM_LEVELS; ++lv) {
        pm.maps[3][lv].resize(static_cast<size_t>(npix) * 3);
        uint8_t* outW = pm.maps[3][lv].data();
        const uint8_t* inR = pm.maps[0][lv].data();
        const uint8_t* inG = pm.maps[1][lv].data();
        const uint8_t* inB = pm.maps[2][lv].data();

        for (int p = 0; p < npix; ++p) {
            size_t o = static_cast<size_t>(p) * 3;
            // 24bpp BMP 順序為 [0]=B, [1]=G, [2]=R
            for (int c = 0; c < 3; ++c) {
                float lum = fwd[inR[o + c]] + fwd[inG[o + c]] + fwd[inB[o + c]];
                float val = 255.0f * std::pow(lum, invGamma);
                if (val <= 0.0f) {
                    outW[o + c] = 0;
                } else if (val >= 255.0f) {
                    outW[o + c] = 255;
                } else {
                    outW[o + c] = static_cast<uint8_t>(val + 0.5f); // 四捨五入
                }
            }
        }
    }
}

static bool ParseBin(const std::string& binPath, PanelMaps& pm, int rows = DEFAULT_ROWS, int cols = DEFAULT_COLS) {
    std::ifstream ifs(binPath, std::ios::binary);
    if (!ifs) {
        std::cerr << "[ERROR] Cannot open BIN file: " << binPath << "\n";
        return false;
    }

    ifs.seekg(0, std::ios::end);
    size_t fileSize = static_cast<size_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);

    int npix = rows * cols;
    size_t idxBytes = (static_cast<size_t>(npix) * INDEX_BITS + 7) / 8; // 1196580
    size_t ruleBytes = static_cast<size_t>(RULE_ROWS) * RULE_COLS;      // 344064
    size_t expectedSize = 3 * idxBytes + 3 * ruleBytes;                 // 4621932

    if (fileSize < expectedSize) {
        std::cerr << "[ERROR] File size (" << fileSize << " bytes) is smaller than required "
                  << expectedSize << " bytes: " << binPath << "\n";
        return false;
    }

    std::vector<uint8_t> data(expectedSize);
    if (!ifs.read(reinterpret_cast<char*>(data.data()), expectedSize)) {
        std::cerr << "[ERROR] Failed to read " << expectedSize << " bytes from " << binPath << "\n";
        return false;
    }

    bool is_all_ff = true;
    bool is_all_zero = true;
    for (size_t i = 0; i < expectedSize; ++i) {
        if (data[i] != 0xFF) is_all_ff = false;
        if (data[i] != 0x00) is_all_zero = false;
        if (!is_all_ff && !is_all_zero) break;
    }
    if (is_all_ff) {
        std::cerr << "[ERROR] Demura BIN data is all 0xFF (blank/corrupted): " << binPath << "\n";
        return false;
    }
    if (is_all_zero) {
        std::cerr << "[ERROR] Demura BIN data is all 0x00 (blank/corrupted): " << binPath << "\n";
        return false;
    }

    // Section 0: R_Index, Section 1: G_Index, Section 2: B_Index
    std::vector<uint16_t> indices[3];
    size_t off = 0;
    for (int s = 0; s < 3; ++s, off += idxBytes) {
        Unpack14(data.data() + off, npix, indices[s]);
    }

    // Section 3: R_Rule, Section 4: G_Rule, Section 5: B_Rule
    const uint8_t* rules[3];
    for (int s = 0; s < 3; ++s, off += ruleBytes) {
        rules[s] = data.data() + off;
    }

    pm.rows = rows;
    pm.cols = cols;

    // Allocate 28 maps (4 channels x 7 levels)
    for (int ch = 0; ch < MAX_CHANNELS; ++ch) {
        for (int lv = 0; lv < NUM_LEVELS; ++lv) {
            pm.maps[ch][lv].resize(static_cast<size_t>(npix) * 3);
        }
    }

    // Reconstruct RGB compensation maps
    // chIdx 0 ('R') uses s = 0 (indices[0], rules[0])
    // chIdx 1 ('G') uses s = 1 (indices[1], rules[1])
    // chIdx 2 ('B') uses s = 2 (indices[2], rules[2])
    for (int lv = 0; lv < NUM_LEVELS; ++lv) {
        for (int chIdx = 0; chIdx < 3; ++chIdx) {
            int s = chIdx;
            uint8_t* out = pm.maps[chIdx][lv].data();
            const uint16_t* idx = indices[s].data();
            const uint8_t* rule = rules[s];

            for (int p = 0; p < npix; ++p) {
                uint16_t clusterId = idx[p];
                if (clusterId >= RULE_ROWS) clusterId = RULE_ROWS - 1; // safety clamp
                const uint8_t* row = rule + static_cast<size_t>(clusterId) * RULE_COLS + lv * 3;
                // row[0]=R, row[1]=G, row[2]=B compensation value
                // In standard 24bpp BMP row: byte 0 is B, byte 1 is G, byte 2 is R
                out[p * 3 + 0] = row[2]; // B
                out[p * 3 + 1] = row[1]; // G
                out[p * 3 + 2] = row[0]; // R
            }
        }
    }

    // 光學獨立計算 W 白色補償圖 (預設固定生成)
    SynthesizeWhiteMaps(pm);

    return true;
}

static bool SaveBMPs(const std::string& outDir, const PanelMaps& pm) {
    EnsureDir(outDir);
    for (int ch = 0; ch < MAX_CHANNELS; ++ch) {
        for (int lv = 0; lv < NUM_LEVELS; ++lv) {
            std::string filename = outDir + "/" + CH_NAMES[ch] + std::to_string(LEVELS[lv]) + ".bmp";
            if (!WriteBMP24(filename, pm.cols, pm.rows, pm.maps[ch][lv].data())) {
                std::cerr << "[ERROR] Failed to write BMP: " << filename << "\n";
                return false;
            }
        }
    }
    return true;
}

static bool StitchAndSave(const std::string& outDir, const PanelMaps& left, const PanelMaps& right) {
    EnsureDir(outDir);
    int outW = 1320, outH = 1036;
    std::vector<uint8_t> combined(static_cast<size_t>(outW) * outH * 3);

    for (int ch = 0; ch < MAX_CHANNELS; ++ch) {
        for (int lv = 0; lv < NUM_LEVELS; ++lv) {
            const uint8_t* srcL = left.maps[ch][lv].data();
            const uint8_t* srcR = right.maps[ch][lv].data();

            for (int y = 0; y < outH; ++y) {
                for (int x = 0; x < outW; ++x) {
                    size_t dstIdx = (static_cast<size_t>(y) * outW + x) * 3;
                    if (x < 660) {
                        // 上面面板: 順時針旋轉 90° (src_x = y, src_y = 659 - x)
                        // int sx = y;
                        // int sy = 659 - x;
                        int sx = 1035 - y;
                        int sy = x;
                        
                        size_t srcIdx = (static_cast<size_t>(sy) * left.cols + sx) * 3;
                        combined[dstIdx + 0] = srcL[srcIdx + 0];
                        combined[dstIdx + 1] = srcL[srcIdx + 1];
                        combined[dstIdx + 2] = srcL[srcIdx + 2];
                    } else {
                        // 下面面板: 順時針旋轉 270° (src_x = 1035 - y, src_y = x - 660)
                        // int c = x - 660;
                        // int sx = 1035 - y;
                        // int sy = c;


                        int c = x - 660;
                        int sx = y;
                        int sy = 659 - c;

                        size_t srcIdx = (static_cast<size_t>(sy) * right.cols + sx) * 3;
                        combined[dstIdx + 0] = srcR[srcIdx + 0];
                        combined[dstIdx + 1] = srcR[srcIdx + 1];
                        combined[dstIdx + 2] = srcR[srcIdx + 2];
                    }
                }
            }

            std::string filename = outDir + "/" + CH_NAMES[ch] + std::to_string(LEVELS[lv]) + ".bmp";

            if (!WriteBMP24(filename, outW, outH, combined.data())) {
                std::cerr << "[ERROR] Failed to write BMP: " << filename << "\n";
                return false;
            }
        }
    }
    return true;
}

int main(int argc, char* argv[]) {
    if (argc < 4) {
        std::cerr << "Usage:\n"
                  << "  " << argv[0] << " single <bin_path> <out_dir>\n"
                  << "  " << argv[0] << " dual <left_bin> <right_bin> <left_dir> <right_dir> <combined_dir>\n";
        return 1;
    }

    std::string mode = argv[1];

    if (mode == "single") {
        std::string binPath = argv[2];
        std::string outDir = argv[3];
        PanelMaps pm;
        if (!ParseBin(binPath, pm)) {
            std::cerr << "[ERROR] Failed to parse BIN: " << binPath << "\n";
            return 1;
        }
        if (!SaveBMPs(outDir, pm)) {
            return 1;
        }
        std::cout << "[OK] Generated 28 compensation BMPs (R, G, B, W) to " << outDir << "\n";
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
        if (!ParseBin(leftBin, leftMaps)) {
            std::cerr << "[ERROR] Failed to parse Left BIN: " << leftBin << "\n";
            return 1;
        }
        if (!ParseBin(rightBin, rightMaps)) {
            std::cerr << "[ERROR] Failed to parse Right BIN: " << rightBin << "\n";
            return 1;
        }

        if (!SaveBMPs(leftDir, leftMaps)) return 1;
        if (!SaveBMPs(rightDir, rightMaps)) return 1;
        if (!StitchAndSave(combinedDir, leftMaps, rightMaps)) return 1;
        std::cout << "[OK] 28 stitched 1320x1036 BMPs (R, G, B, W) saved to " << combinedDir << "\n";
    } else {
        std::cerr << "[ERROR] Unknown mode: " << mode << "\n";
        return 1;
    }
    return 0;
}