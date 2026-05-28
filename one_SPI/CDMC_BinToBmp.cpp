// g++ -O3 -std=c++17 -fopenmp -DNO_FLASH CDMC_BinToBmp.cpp -o cdmc_bin_to_bmp
// g++ -O3 -std=c++17 -fopenmp CDMC_BinToBmp.cpp -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. -o cdmc_bin_to_bmp
// ./cdmc_bin_to_bmp test.bin 1 1 20 32 64 96 128 192 224 ./bmp
// sudo ./cdmc_bin_to_bmp --flash 1 1 20 32 64 96 128 192 224 ./bmp

// =============================================================================
//  CDMC_BinToBmp.cpp
//   合併版: bin → 解析 6 張表 → 直接渲染成 24bpp BMP
//
//   ※ Flash 讀取已改為 Standard Single SPI (對齊 fullbin_to_csv_wo_header.cpp /
//     SPI_read.c):
//       - 初始化 SPI_IO_SINGLE
//       - 讀取指令 0x03 (CMD_READ_DATA),不需 dummy byte
//       - 兩步驟: SingleWrite(CMD+ADDR, CS 保持 Low) → SingleRead(讀資料, 拉高 CS)
//       - FLASH_SIZE 改為 8 MB,--flash 預設讀滿整顆 (checksum 才會與 SPIread 一致)
//
//   流程:
//     1. 從 BIN 檔 (或 FT4222 SPI Flash) 讀取 ClusteringResult_ALL.bin
//        順序: R_Index → G_Index → B_Index → R_Rule → G_Rule → B_Rule
//          * Index 為 14-bit MSB-first packed (rows × cols)
//          * Rule  為 8-bit (16384 × 21,padding 過)
//     2. 依 CDMC 10 段內插規則,對 7 個固定灰階產生補償值
//          固定灰階: 20, 32, 64, 96, 128, 192, 224
//     3. 每個灰階輸出 3 張 24bpp BMP (R / G / B 三個面板)
//          檔名: CDMC_render_R_g020.bmp, CDMC_render_G_g020.bmp, ...
//
//   Build:
//     # 一般版
//     g++ -O3 -std=c++17 CDMC_BinToBmp.cpp -o cdmc_bin_to_bmp
//     # 多核加速 (建議)
//     g++ -O3 -std=c++17 -fopenmp CDMC_BinToBmp.cpp -o cdmc_bin_to_bmp
//     # 帶 Flash 功能
//     g++ -O3 -std=c++17 -fopenmp CDMC_BinToBmp.cpp \
//         -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. \
//         -o cdmc_bin_to_bmp
//     # 不要 Flash 功能
//     g++ -O3 -std=c++17 -DNO_FLASH CDMC_BinToBmp.cpp -o cdmc_bin_to_bmp
//
//   Usage:
//     讀檔:
//       ./cdmc_bin_to_bmp <bin_path> <hSize> <vSize>
//                         <L1> <L2> <L3> <L4> <L5> <L6> <L7> <outFolder>
//                         [--rows 360] [--cols 1092]
//                         [--save-csv] [--no-trim-index] [--dump-hex N]
//
//     讀 Flash (Standard Single SPI, CMD 0x03):
//       sudo ./cdmc_bin_to_bmp --flash <hSize> <vSize>
//                              <L1> <L2> <L3> <L4> <L5> <L6> <L7> <outFolder>
//                              [--rows 360] [--cols 1092]
//                              [--flash-offset 0] [--save-csv] [--save-bin path]
//
//   Example:
//     ./cdmc_bin_to_bmp test.bin 1 1 20 32 64 96 128 192 224 ./out
// =============================================================================

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NO_FLASH
extern "C" {
#include "ftd2xx.h"
#include "libft4222.h"
}
#endif

namespace fs = std::filesystem;

// ===================== 常數 =====================
static constexpr int INDEX_BITS_PER_VALUE = 14;
static constexpr int RULE_ROWS            = 16384;
static constexpr int RULE_COLS            = 21;
static constexpr int DEFAULT_INDEX_ROWS   = 360;   // = ResolutionWH[0]
static constexpr int DEFAULT_INDEX_COLS   = 1092;  // = ResolutionWH[1]

// Flash (對齊 fullbin_to_csv_wo_header.cpp / SPI_read.c)
#ifndef NO_FLASH
#define CMD_READ_DATA    0x03           // Standard SPI Read (不需 dummy byte)
#define FLASH_SIZE       0x800000       // 8 MB (= 8388608, 對齊實際 flash 容量 / SPI_read.c)
#define CHUNK_SIZE       32768          // 32 KB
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

// ===================== Flash 讀取 (Standard Single SPI, 對齊 SPI_read.c) =====================
#ifndef NO_FLASH
static bool ReadFlashViaFt4222(std::vector<uint8_t>& outBuf,
                               std::size_t readBytes,
                               uint32_t startAddr,
                               uint32_t& outChecksum) {
    FT_HANDLE ftHandle = nullptr;
    uint16 szTransferred = 0;     // 對齊 SPI_read.c 的型別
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

    // 初始化為 Single SPI 模式 (對齊 SPI_read.c)
    status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_SINGLE, CLK_DIV_2,
                                   CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        std::cerr << "[ERROR] SPI init failed, status=" << status << "\n";
        FT_Close(ftHandle);
        return false;
    }

    std::cout << "--- Reading Flash via Standard Single SPI (CMD 0x03, 3-byte Addr) ---\n";
    std::printf("Start addr : 0x%06X\n", startAddr);
    std::printf("Read bytes : %zu\n", readBytes);
    std::cout << "Chunk Size : " << CHUNK_SIZE << " bytes\n";

    outBuf.resize(readBytes);
    outChecksum = 0;

    auto t0 = std::chrono::steady_clock::now();
    bool ok = true;
    uint8_t addrBuf[4];

    for (std::size_t off = 0; off < readBytes; off += CHUNK_SIZE) {
        std::size_t chunk = std::min<std::size_t>(CHUNK_SIZE, readBytes - off);
        uint32_t addr = startAddr + static_cast<uint32_t>(off);

        // 準備指令 + 3-byte 地址
        addrBuf[0] = CMD_READ_DATA;
        addrBuf[1] = static_cast<uint8_t>((addr >> 16) & 0xFF);
        addrBuf[2] = static_cast<uint8_t>((addr >> 8)  & 0xFF);
        addrBuf[3] = static_cast<uint8_t>( addr        & 0xFF);

        // Standard SPI 讀取流程:
        //   Step 1: 寫入 4 bytes (CMD+ADDR),CS# 保持 Low (isEndTransaction = FALSE)
        status = FT4222_SPIMaster_SingleWrite(ftHandle, addrBuf, 4,
                                              &szTransferred, FALSE);
        if (status == FT4222_OK) {
            //   Step 2: 讀取資料,結束後拉高 CS# (isEndTransaction = TRUE)
            status = FT4222_SPIMaster_SingleRead(ftHandle,
                                                 outBuf.data() + off,
                                                 static_cast<uint16>(chunk),
                                                 &szTransferred, TRUE);
        }

        if (status != FT4222_OK) {
            std::cerr << "\n[ERROR] Read failed at 0x"
                      << std::hex << addr << std::dec
                      << ", code=" << status << "\n";
            ok = false; break;
        }

        for (uint16 i = 0; i < szTransferred; ++i)
            outChecksum += outBuf[off + i];

        if ((off & 0x7FFFF) == 0) {
            float progress = static_cast<float>(off) / readBytes * 100.0f;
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
    }
    std::cout << "-------------------------\n";

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return ok;
}
#endif // NO_FLASH

// ===================== CDMC 渲染 =====================

// 對齊 Form1.CDMC_RuleAt
inline float CDMC_RuleAt(const IntTable& ruleTable, int cluster, int lvIdx, int outChannel) {
    if (cluster < 0 || cluster >= ruleTable.rows) return 0.0f;
    if (lvIdx < 0 || lvIdx >= 7) return 0.0f;
    const int col = lvIdx * 3 + outChannel;
    if (col < 0 || col >= ruleTable.cols) return 0.0f;
    return static_cast<float>(ruleTable.at(cluster, col));
}

// 10 段內插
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
    std::vector<std::array<float, 3>> data;  // [clusterId] = {r, g, b}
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

// ===================== BMP 24bpp writer =====================
#pragma pack(push, 1)
struct BMPFileHeader {
    uint16_t bfType{ 0x4D42 };  // 'BM'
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

// ===================== 單灰階渲染 =====================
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

            const uint8_t rrOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(rContrib, rC, 0)));
            const uint8_t rgOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(rContrib, rC, 1)));
            const uint8_t rbOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(rContrib, rC, 2)));

            const uint8_t grOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(gContrib, gC, 0)));
            const uint8_t ggOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(gContrib, gC, 1)));
            const uint8_t gbOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(gContrib, gC, 2)));

            const uint8_t brOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(bContrib, bC, 0)));
            const uint8_t bgOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(bContrib, bC, 1)));
            const uint8_t bbOut = (uint8_t)CDMC_Clamp8((int)std::lround(getContrib(bContrib, bC, 2)));

            const int x0 = bx * hSize;
            const int x1 = std::min(x0 + hSize, width);

            for (int y = y0; y < y1; y++) {
                size_t rowBase = (static_cast<size_t>(y) * width + x0) * 3;
                for (int x = x0; x < x1; x++) {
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

// ===================== Main =====================
static void PrintUsage(const char* exe)
{
    std::cerr <<
        "Usage:\n"
        "  Read file :  " << exe <<
        " <bin_path> <hSize> <vSize>"
        " <L1> <L2> <L3> <L4> <L5> <L6> <L7> <outFolder>\n"
#ifndef NO_FLASH
        "  Read flash:  sudo " << exe <<
        " --flash <hSize> <vSize>"
        " <L1> <L2> <L3> <L4> <L5> <L6> <L7> <outFolder>\n"
#endif
        "\nOptions:\n"
        "  --rows N          Index 行數 (預設 " << DEFAULT_INDEX_ROWS << ")\n"
        "  --cols N          Index 欄數 (預設 " << DEFAULT_INDEX_COLS << ")\n"
        "  --save-csv        另外輸出 6 張中間 CSV (R/G/B Index + R/G/B Rule)\n"
        "  --full-csv        --save-csv 時 Rule 輸出完整 16384 列 (預設只輸出有效列)\n"
        "  --no-trim-index   --save-csv 時不修剪 Index CSV 尾端的全零列\n"
        "  --dump-hex N      印出 BIN 前 N bytes 的 hex (除錯用)\n"
#ifndef NO_FLASH
        "  --flash           從 FT4222 SPI Flash 讀取 (Standard Single SPI, CMD 0x03)\n"
        "  --flash-offset O  Flash 起始位址 (預設 0)\n"
        "  --save-bin <p>    讀 Flash 時順便 dump bin 到指定路徑\n"
#endif
        "\nExample:\n"
        "  " << exe << " test.bin 1 1 20 32 64 96 128 192 224 ./out\n"
        "  " << exe << " test.bin 1 1 20 32 64 96 128 192 224 ./out --save-csv\n"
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

        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if      (a == "--flash")          { fromFlash = true; }
            else if (a == "--save-csv")       { saveCsv   = true; }
            else if (a == "--full-csv")       { trimRule  = false; }
            else if (a == "--no-trim-index")  { trimIndex = false; }
            else if (a == "--rows")           { if (!readIntArg(i, indexRows, "--rows")) return 1; }
            else if (a == "--cols")           { if (!readIntArg(i, indexCols, "--cols")) return 1; }
            else if (a == "--dump-hex")       { if (!readIntArg(i, dumpHexBytes, "--dump-hex")) return 1; }
            else if (a == "--flash-offset") {
                if (++i >= argc) { std::cerr << "[ERROR] --flash-offset needs a number.\n"; return 1; }
                flashOffset = static_cast<uint32_t>(std::strtoul(argv[i], nullptr, 0));
            }
            else if (a == "--save-bin") {
                if (++i >= argc) { std::cerr << "[ERROR] --save-bin needs a path.\n"; return 1; }
                saveBinPath = argv[i];
            }
            else { positional.push_back(a); }
        }

        // --- 解析位置參數 ---
        // file 模式: <bin> <h> <v> <L1..L7> <out>            = 11 args
        // flash模式:        <h> <v> <L1..L7> <out>            = 10 args
        const size_t expectFile  = 11;
        const size_t expectFlash = 10;
        const size_t expected = fromFlash ? expectFlash : expectFile;
        if (positional.size() < expected) {
            std::cerr << "[ERROR] Need " << expected << " positional args, got "
                      << positional.size() << "\n\n";
            PrintUsage(argv[0]);
            return 1;
        }

        size_t pi = 0;
        fs::path binPath;
        if (!fromFlash) binPath = positional[pi++];

        int hSize = std::atoi(positional[pi++].c_str());
        int vSize = std::atoi(positional[pi++].c_str());
        int levels[7];
        for (int i = 0; i < 7; ++i)
            levels[i] = std::atoi(positional[pi++].c_str());
        fs::path outFolder = positional[pi++];

        if (hSize <= 0 || vSize <= 0)
            throw std::runtime_error("hSize / vSize must be > 0");
        for (int i = 1; i < 7; ++i)
            if (levels[i] <= levels[i - 1])
                throw std::runtime_error("Levels must be strictly increasing.");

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
            // 讀滿整顆 flash (8 MB - offset),checksum 才會與 SPIread 一致;
            // 渲染只會用到前段 layout.TotalBytes() 個 bytes。
            if (!ReadFlashViaFt4222(raw,
                                    static_cast<std::size_t>(FLASH_SIZE) - flashOffset,
                                    flashOffset, checksum))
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
            baseName = "flash_dump";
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

        // 一致性檢查 (Rule 欄數應為 21)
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

        // --- 3. (可選) 輸出 CSV ---
        std::error_code ec;
        fs::create_directories(outFolder, ec);
        if (ec) {
            std::cerr << "[ERROR] Cannot create output dir: " << outFolder.string()
                      << " (" << ec.message() << ")\n";
            return 11;
        }

        if (saveCsv) {
            int rRuleValid = CountNonZeroRows(R_Rule);
            int gRuleValid = CountNonZeroRows(G_Rule);
            int bRuleValid = CountNonZeroRows(B_Rule);

            int rIdxValid = R_Index.rows;
            int gIdxValid = G_Index.rows;
            int bIdxValid = B_Index.rows;
            if (trimIndex) {
                int nzR = CountNonZeroRows(R_Index);
                int nzG = CountNonZeroRows(G_Index);
                int nzB = CountNonZeroRows(B_Index);
                int nzMax = std::max({ nzR, nzG, nzB });
                if (nzMax > 0 && nzMax < R_Index.rows)
                    rIdxValid = gIdxValid = bIdxValid = nzMax;
            }

            std::string b = baseName + "_Decoded";
            fs::path rIdxPath  = outFolder / (b + "_R_Index.csv");
            fs::path gIdxPath  = outFolder / (b + "_G_Index.csv");
            fs::path bIdxPath  = outFolder / (b + "_B_Index.csv");
            fs::path rRulePath = outFolder / (b + "_R_Rule.csv");
            fs::path gRulePath = outFolder / (b + "_G_Rule.csv");
            fs::path bRulePath = outFolder / (b + "_B_Rule.csv");

            bool ok = true;
            ok &= SaveTableCsv(R_Index, rIdxPath,  rIdxValid);
            ok &= SaveTableCsv(G_Index, gIdxPath,  gIdxValid);
            ok &= SaveTableCsv(B_Index, bIdxPath,  bIdxValid);
            ok &= SaveTableCsv(R_Rule,  rRulePath, trimRule ? rRuleValid : -1);
            ok &= SaveTableCsv(G_Rule,  gRulePath, trimRule ? gRuleValid : -1);
            ok &= SaveTableCsv(B_Rule,  bRulePath, trimRule ? bRuleValid : -1);
            if (!ok) std::cerr << "[WARN] Some CSV writes failed.\n";
            else     std::cout << "------------------ CSV Output ------------------\n"
                               << "Saved 6 CSVs to: " << outFolder.string() << "\n";
        }

        // --- 4. 渲染 BMP ---
        // const int grayLevels[] = { 20, 32, 64, 96, 128, 192, 224 };
        const int grayLevels[] = { 10, 20, 30, 40, 50, 60, 70 };

        std::cout << "----------------- Render -----------------\n"
                  << "[Levels] ";
        for (int i = 0; i < 7; i++) std::cout << levels[i] << (i < 6 ? "," : "\n");
        std::cout << "[Block ] " << hSize << " x " << vSize << "\n";

        auto t0 = std::chrono::steady_clock::now();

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
            WriteBMP24((outFolder / name).string(), w, h, bufR);

            std::snprintf(name, sizeof(name), "CDMC_render_G_g%03d.bmp", gl);
            WriteBMP24((outFolder / name).string(), w, h, bufG);

            std::snprintf(name, sizeof(name), "CDMC_render_B_g%03d.bmp", gl);
            WriteBMP24((outFolder / name).string(), w, h, bufB);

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