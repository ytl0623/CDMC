// # 一般版
// g++ -O3 -std=c++17 CDMC_Render.cpp -o cdmc_render

// # 多核加速版 (建議)
// g++ -O3 -std=c++17 -fopenmp CDMC_Render.cpp -o cdmc_render

// # MSVC
// cl /O2 /std:c++17 /openmp CDMC_Render.cpp

// ./cdmc_render ./ClusteringResult 1 1 20 32 64 96 128 192 224 ./c++

// =============================================================================
//  CDMC_Render.cpp
//  C++ port of Form1.CDMC_Click (CDMC 補償渲染)
//
//  輸入: 6 張 clustering CSV (R/G/B Index + R/G/B Rule)
//  輸出: 每個固定灰階 (20,32,64,96,128,192,224) 各 3 張 24bpp BMP (R/G/B 通道)
//
//  Build:
//    g++ -O3 -std=c++17 CDMC_Render.cpp -o cdmc_render
//    g++ -O3 -std=c++17 -fopenmp CDMC_Render.cpp -o cdmc_render   (可選, 加速)
//
//  Usage:
//    cdmc_render <baseName> <hSize> <vSize> <L1 L2 L3 L4 L5 L6 L7> <outFolder>
//
//    baseName 是 CSV 檔名共同前綴; 程式會找:
//      <baseName>_R_Index.csv  <baseName>_G_Index.csv  <baseName>_B_Index.csv
//      <baseName>_R_Rule.csv   <baseName>_G_Rule.csv   <baseName>_B_Rule.csv
//
//  Example:
//    cdmc_render ./ClusteringResult 1 1 20 32 64 96 128 192 224 ./out
// =============================================================================

#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <array>
#include <string>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

// =============================================================================
//  IntTable: 取代 C# 的 int[,]
// =============================================================================
struct IntTable {
    std::vector<std::vector<int>> data;
    int rows() const { return (int)data.size(); }
    int cols() const { return data.empty() ? 0 : (int)data[0].size(); }
    inline int at(int r, int c) const { return data[r][c]; }
};

// =============================================================================
//  LoadIntTableFromCsv: 對齊 Form1.LoadIntTableFromCsv
//   - 容忍 trailing comma / 空白行
//   - 各 row 寬度不同時補 0 到最大欄數
// =============================================================================
IntTable LoadIntTableFromCsv(const std::string& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) throw std::runtime_error("Cannot open CSV: " + path);

    // C# StreamWriter(path, false, Encoding.UTF8) 預設會寫入 UTF-8 BOM (EF BB BF),
    // 若沒吃掉, 第一個 token 會變成 "<BOM>17" 之類, std::stoi 會直接丟 invalid_argument.
    {
        char bom[3] = { 0, 0, 0 };
        ifs.read(bom, 3);
        const bool hasBom =
            (unsigned char)bom[0] == 0xEF &&
            (unsigned char)bom[1] == 0xBB &&
            (unsigned char)bom[2] == 0xBF;
        if (!hasBom) {
            ifs.clear();
            ifs.seekg(0, std::ios::beg);
        }
    }

    IntTable table;
    std::string line;
    size_t maxCols = 0;

    while (std::getline(ifs, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find_first_not_of(" \t") == std::string::npos) continue;

        std::vector<int> row;
        std::stringstream ss(line);
        std::string tok;
        while (std::getline(ss, tok, ','))
        {
            size_t s = tok.find_first_not_of(" \t");
            size_t e = tok.find_last_not_of(" \t");
            if (s == std::string::npos) continue;
            tok = tok.substr(s, e - s + 1);
            if (tok.empty()) continue;
            try {
                row.push_back(std::stoi(tok));
            } catch (...) {
                throw std::runtime_error("CSV parse error: '" + tok + "' in " + path);
            }
        }
        if (row.empty()) continue;

        if (row.size() > maxCols) maxCols = row.size();
        table.data.push_back(std::move(row));
    }

    if (table.data.empty()) throw std::runtime_error("Empty CSV: " + path);

    for (auto& r : table.data)
        if (r.size() < maxCols) r.resize(maxCols, 0);

    return table;
}

// =============================================================================
//  CDMC_RuleAt: col = lvIdx * 3 + outChannel
//   對齊 Form1.CDMC_RuleAt
//   outChannel: 0=R, 1=G, 2=B
// =============================================================================
inline float CDMC_RuleAt(const IntTable& ruleTable, int cluster, int lvIdx, int outChannel)
{
    const int rows = ruleTable.rows();
    const int cols = ruleTable.cols();
    if (cluster < 0 || cluster >= rows) return 0.0f;
    if (lvIdx < 0 || lvIdx >= 7) return 0.0f;
    const int col = lvIdx * 3 + outChannel;
    if (col < 0 || col >= cols) return 0.0f;
    return (float)ruleTable.at(cluster, col);
}

// =============================================================================
//  CDMC_RuleInterp10Seg: 10 段內插
//   Seg 1  : gray < 0      → 0 (不補償)
//   Seg 2  : 0 ~ L1        → 線性 (0 → r1)
//   Seg 3-8: L1 ~ L7       → 內部分段內插
//   Seg 9  : L7 ~ 255      → 用 (L6,L7) 斜率外推
//   Seg 10 : gray > 255    → 0 (不補償)
// =============================================================================
float CDMC_RuleInterp10Seg(const IntTable& ruleTable, int cluster, int gray,
                           const int* levels, int outChannel)
{
    const int n = 7;
    if (gray < 0)   return 0.0f;
    if (gray > 255) return 0.0f;

    // Seg 2: 0 ~ L1
    if (gray < levels[0]) {
        const float r1 = CDMC_RuleAt(ruleTable, cluster, 0, outChannel);
        return r1 * (float)gray / (float)levels[0];
    }

    // Seg 9: > L7
    if (gray > levels[n - 1]) {
        const float rN1 = CDMC_RuleAt(ruleTable, cluster, n - 2, outChannel);
        const float rN  = CDMC_RuleAt(ruleTable, cluster, n - 1, outChannel);
        const int span  = levels[n - 1] - levels[n - 2];
        const float slope = (span == 0) ? 0.0f : (rN - rN1) / (float)span;
        return rN + slope * (float)(gray - levels[n - 1]);
    }

    // Seg 3-8: 內部區段
    for (int i = 0; i < n - 1; i++) {
        if (gray >= levels[i] && gray <= levels[i + 1]) {
            const float vLo = CDMC_RuleAt(ruleTable, cluster, i,     outChannel);
            const float vHi = CDMC_RuleAt(ruleTable, cluster, i + 1, outChannel);
            const int span  = levels[i + 1] - levels[i];
            if (span == 0) return vLo;
            const float t   = (float)(gray - levels[i]) / (float)span;
            return vLo + (vHi - vLo) * t;
        }
    }
    return 0.0f;
}

// =============================================================================
//  ContribCache: 對齊 C# 裡的 float[,] cache (cluster × 3 channel)
// =============================================================================
struct ContribCache {
    std::vector<std::array<float, 3>> data; // [clusterId] = {r, g, b}
    int maxId = 0;
};

// =============================================================================
//  CDMC_BuildClusterContribCache:
//   只算 index table 中實際出現的 cluster id, 其餘留 0
// =============================================================================
ContribCache CDMC_BuildClusterContribCache(const IntTable& ruleTable,
                                           const IntTable& idxTable,
                                           int gray, const int* levels)
{
    int maxId = 0;
    const int rows = idxTable.rows();
    const int cols = idxTable.cols();

    for (int y = 0; y < rows; y++)
        for (int x = 0; x < cols; x++)
            if (idxTable.at(y, x) > maxId) maxId = idxTable.at(y, x);

    const int ruleRows = ruleTable.rows();
    if (maxId >= ruleRows) maxId = ruleRows - 1;

    ContribCache cache;
    cache.maxId = maxId;
    cache.data.assign(maxId + 1, { 0.0f, 0.0f, 0.0f });

    std::vector<uint8_t> used(maxId + 1, 0);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < cols; x++) {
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

// =============================================================================
//  Clamp8
// =============================================================================
inline int CDMC_Clamp8(int v)
{
    if (v < 0)   return 0;
    if (v > 255) return 255;
    return v;
}

// =============================================================================
//  BMP 24bpp writer (B,G,R 順序, 底部到頂部 row order)
//  輸入 buffer 為 top-down BGR
// =============================================================================
#pragma pack(push, 1)
struct BMPFileHeader {
    uint16_t bfType{ 0x4D42 };   // 'BM'
    uint32_t bfSize{ 0 };
    uint16_t bfReserved1{ 0 };
    uint16_t bfReserved2{ 0 };
    uint32_t bfOffBits{ 54 };
};
struct BMPInfoHeader {
    uint32_t biSize{ 40 };
    int32_t  biWidth{ 0 };
    int32_t  biHeight{ 0 };       // 正值 = bottom-up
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
                const std::vector<uint8_t>& pixelsTopDownBGR)
{
    const int rowSize = ((width * 3 + 3) / 4) * 4;
    const int padding = rowSize - width * 3;

    BMPFileHeader fh;
    BMPInfoHeader ih;
    ih.biWidth  = width;
    ih.biHeight = height;
    fh.bfSize   = 54 + (uint32_t)rowSize * (uint32_t)height;

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) throw std::runtime_error("Cannot write BMP: " + path);

    ofs.write((const char*)&fh, sizeof(fh));
    ofs.write((const char*)&ih, sizeof(ih));

    const uint8_t pad[3] = { 0, 0, 0 };
    // BMP 預設 bottom-up: 反向寫每一列
    for (int y = height - 1; y >= 0; y--) {
        ofs.write((const char*)&pixelsTopDownBGR[(size_t)y * width * 3], (std::streamsize)width * 3);
        if (padding) ofs.write((const char*)pad, padding);
    }
}

// =============================================================================
//  CDMC_RenderOneGraySplitted:
//   對單一灰階, 產生 3 張 BMP buffer (R / G / B 三個面板的補償結果)
//   每張 BMP 是 24bpp, 內容 = (rr, rg, rb) / (gr, gg, gb) / (br, bg, bb)
// =============================================================================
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
    const int idxRows = R_Index.rows();
    const int idxCols = R_Index.cols();
    const int width   = idxCols * hSize;
    const int height  = idxRows * vSize;

    outWidth  = width;
    outHeight = height;

    ContribCache rContrib = CDMC_BuildClusterContribCache(R_Rule, R_Index, grayLevel, levelArr);
    ContribCache gContrib = CDMC_BuildClusterContribCache(G_Rule, G_Index, grayLevel, levelArr);
    ContribCache bContrib = CDMC_BuildClusterContribCache(B_Rule, B_Index, grayLevel, levelArr);

    outR.assign((size_t)width * height * 3, 0);
    outG.assign((size_t)width * height * 3, 0);
    outB.assign((size_t)width * height * 3, 0);

    auto getContrib = [](const ContribCache& cache, int id, int ch) -> float {
        if (id < 0 || id > cache.maxId) return 0.0f;
        return cache.data[id][ch];
    };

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

            // R 面板 (rr, rg, rb)
            const uint8_t rrOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(rContrib, rC, 0)));
            const uint8_t rgOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(rContrib, rC, 1)));
            const uint8_t rbOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(rContrib, rC, 2)));

            // G 面板 (gr, gg, gb)
            const uint8_t grOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(gContrib, gC, 0)));
            const uint8_t ggOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(gContrib, gC, 1)));
            const uint8_t gbOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(gContrib, gC, 2)));

            // B 面板 (br, bg, bb)
            const uint8_t brOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(bContrib, bC, 0)));
            const uint8_t bgOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(bContrib, bC, 1)));
            const uint8_t bbOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(bContrib, bC, 2)));

            const int x0 = bx * hSize;
            const int x1 = std::min(x0 + hSize, width);

            for (int y = y0; y < y1; y++)
            {
                size_t rowBase = ((size_t)y * width + x0) * 3;
                for (int x = x0; x < x1; x++)
                {
                    // BMP 記憶體順序: B, G, R
                    outR[rowBase + 0] = rbOut; outR[rowBase + 1] = rgOut; outR[rowBase + 2] = rrOut;
                    outG[rowBase + 0] = gbOut; outG[rowBase + 1] = ggOut; outG[rowBase + 2] = grOut;
                    outB[rowBase + 0] = bbOut; outB[rowBase + 1] = bgOut; outB[rowBase + 2] = brOut;
                    rowBase += 3;
                }
            }
        }
    }
}

// =============================================================================
//  main
// =============================================================================
int main(int argc, char** argv)
{
    try
    {
        if (argc < 12) {
            std::cerr <<
                "Usage:\n"
                "  " << (argc > 0 ? argv[0] : "cdmc_render") <<
                " <baseName> <hSize> <vSize>"
                " <L1> <L2> <L3> <L4> <L5> <L6> <L7>"
                " <outFolder>\n\n"
                "baseName: CSV 檔名共同前綴 (期待: <base>_R_Index.csv ... <base>_B_Rule.csv)\n"
                "Example:\n"
                "  cdmc_render ./ClusteringResult 1 1 20 32 64 96 128 192 224 ./out\n";
            return 1;
        }

        const std::string baseName  = argv[1];
        const int hSize             = std::stoi(argv[2]);
        const int vSize             = std::stoi(argv[3]);
        int levels[7];
        for (int i = 0; i < 7; i++) levels[i] = std::stoi(argv[4 + i]);
        const std::string outFolder = argv[11];

        if (hSize <= 0 || vSize <= 0)
            throw std::runtime_error("hSize / vSize must be > 0");

        for (int i = 1; i < 7; i++) {
            if (levels[i] <= levels[i - 1])
                throw std::runtime_error("Levels must be strictly increasing.");
        }

        fs::create_directories(outFolder);

        // --- 1. 載入 6 張 CSV ---
        std::cout << "[Load] base = " << baseName << "\n";
        IntTable R_Index = LoadIntTableFromCsv(baseName + "_R_Index.csv");
        IntTable G_Index = LoadIntTableFromCsv(baseName + "_G_Index.csv");
        IntTable B_Index = LoadIntTableFromCsv(baseName + "_B_Index.csv");
        IntTable R_Rule  = LoadIntTableFromCsv(baseName + "_R_Rule.csv");
        IntTable G_Rule  = LoadIntTableFromCsv(baseName + "_G_Rule.csv");
        IntTable B_Rule  = LoadIntTableFromCsv(baseName + "_B_Rule.csv");

        std::cout << "  R_Index: " << R_Index.rows() << " x " << R_Index.cols() << "\n";
        std::cout << "  R_Rule : " << R_Rule.rows()  << " x " << R_Rule.cols()  << "\n";

        // 一致性檢查 (對齊 Form1.TryLoadClusteringFromCsv)
        if (R_Index.rows() != G_Index.rows() || R_Index.cols() != G_Index.cols() ||
            R_Index.rows() != B_Index.rows() || R_Index.cols() != B_Index.cols())
            throw std::runtime_error("R/G/B Index 尺寸不一致");

        if (R_Rule.cols() != 21 || G_Rule.cols() != 21 || B_Rule.cols() != 21)
            throw std::runtime_error("Rule 欄數必須為 21");

        // --- 2. 固定灰階列表 (對齊 CDMC_FixedGrayLevels) ---
        const int grayLevels[] = { 20, 32, 64, 96, 128, 192, 224 };

        std::cout << "[Levels] ";
        for (int i = 0; i < 7; i++) std::cout << levels[i] << (i < 6 ? "," : "\n");
        std::cout << "[Block ] " << hSize << " x " << vSize << "\n";

        auto t0 = std::chrono::steady_clock::now();

        // --- 3. 逐個灰階渲染並輸出 ---
        for (int gl : grayLevels)
        {
            std::cout << "[Render] gray = " << gl << " ... " << std::flush;

            std::vector<uint8_t> bufR, bufG, bufB;
            int w = 0, h = 0;

            CDMC_RenderOneGraySplitted(
                gl, levels, hSize, vSize,
                R_Index, G_Index, B_Index,
                R_Rule,  G_Rule,  B_Rule,
                bufR, bufG, bufB, w, h);

            char name[64];

            std::snprintf(name, sizeof(name), "CDMC_render_R_g%03d.bmp", gl);
            WriteBMP24((fs::path(outFolder) / name).string(), w, h, bufR);

            std::snprintf(name, sizeof(name), "CDMC_render_G_g%03d.bmp", gl);
            WriteBMP24((fs::path(outFolder) / name).string(), w, h, bufG);

            std::snprintf(name, sizeof(name), "CDMC_render_B_g%03d.bmp", gl);
            WriteBMP24((fs::path(outFolder) / name).string(), w, h, bufB);

            std::cout << "done (" << w << " x " << h << ")\n";
        }

        auto t1 = std::chrono::steady_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

        std::cout << "\n[Done] " << ms << " ms\n";
        std::cout << "[Out ] " << outFolder << "\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "[ERROR] " << ex.what() << "\n";
        return 2;
    }
}



