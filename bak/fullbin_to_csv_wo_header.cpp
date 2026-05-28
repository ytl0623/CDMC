// fullbin_to_csv_wo_header.cpp
// =============================================================================
// 解析 CDMC_Lib.RunClustering3 + MergeAllBinFiles 產生的 ClusteringResult_ALL.bin
// 輸出 6 張 CSV:
//   {base}_R_Index.csv, _G_Index.csv, _B_Index.csv  (14-bit values, rows x cols)
//   {base}_R_Rule.csv,  _G_Rule.csv,  _B_Rule.csv   (8-bit values, 16384 x 21)
//
// ※ Flash 讀取已改為 Standard Single SPI (對齊 SPI_read.c):
//     - 初始化 SPI_IO_SINGLE
//     - 讀取指令 0x03 (CMD_READ_DATA),不需 dummy byte
//     - 兩步驟: SingleWrite(CMD+ADDR, CS 保持 Low) → SingleRead(讀資料, 拉高 CS)
//
// BIN 結構 (對齊 C# SaveIntTableToBin14bit + SaveIntTableToBin8bit +
//           MergeAllBinFiles,順序為 R/G/B Index → R/G/B Rule):
//
//   ┌────────────────────────────────────────────────────────────────┐
//   │ offset 0:                                                      │
//   │   R_Index : 14-bit MSB-first 連續打包 (rows × cols 個值)       │
//   │            = ceil(rows × cols × 14 / 8) bytes                  │
//   │   G_Index : 同 R_Index                                         │
//   │   B_Index : 同 R_Index                                         │
//   │   R_Rule  : 16384 × 21 × 1 byte = 344064 bytes                 │
//   │   G_Rule  : 同 R_Rule                                          │
//   │   B_Rule  : 同 R_Rule                                          │
//   └────────────────────────────────────────────────────────────────┘
//
//   * 因為 BIN 本身沒有 header,Index 的 rows / cols 必須由外部傳入
//     (對應 C# 的 ResolutionWH[0] = rows, ResolutionWH[1] = cols,預設 360/1092)
//   * 14-bit 編碼: 每值對應 14 個 bit,MSB-first,行優先 (r=0 全部 cols → r=1 ...)
//     最後不滿一 byte 的 bit 用 0 補齊
//   * 8-bit 編碼: 每值 1 byte,行優先,值域 0~255
//   * Rule 表行數固定 padding 到 16384 (PadTableToFixedRows),所以末端可能整列為 0
//
// 編譯:
//   g++ -std=c++17 -O2 fullbin_to_csv_wo_header.cpp -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. -o fullbin_to_csv_wo_header
//   ※ 如不需 Flash 功能,可改為:
//      g++ -std=c++17 -O2 -DNO_FLASH fullbin_to_csv_wo_header.cpp -o fullbin_to_csv
//
// 使用:
//   讀檔解析:  ./fullbin_to_csv_wo_header test.bin ./CDMC
//                                [--rows 360] [--cols 1092] [--full] [--no-trim-index]
//   讀 Flash:  sudo ./fullbin_to_csv_wo_header --flash [output_dir]
//                                [--rows 360] [--cols 1092] [--flash-offset 0]
//                                [--full] [--save-bin <path>]
//
// 旗標說明:
//   --rows N            Index 行數 (預設 360)
//   --cols N            Index 欄數 (預設 1092)
//   --full              Rule CSV 輸出完整 16384 列 (預設只輸出非零有效列)
//   --no-trim-index     不修剪 Index CSV 尾端的全零列 (預設修剪)
//   --flash             從 FT4222 SPI Flash 讀取 (Standard Single SPI, CMD 0x03)
//   --flash-offset N    Flash 起始位址 (預設 0)
//   --save-bin <path>   讀 Flash 時順便 dump bin 到指定路徑
//   --dump-hex N        印出 BIN 前 N 個 bytes 的 hex (除錯用)
// =============================================================================

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <filesystem>

#ifndef NO_FLASH
extern "C" {
#include "ftd2xx.h"
#include "libft4222.h"
}
#endif

namespace fs = std::filesystem;

// ===================== 常數 =====================
static constexpr int  INDEX_BITS_PER_VALUE = 14;
static constexpr int  RULE_ROWS            = 16384;
static constexpr int  RULE_COLS            = 21;
static constexpr int  DEFAULT_INDEX_ROWS   = 360;     // = ResolutionWH[0]
static constexpr int  DEFAULT_INDEX_COLS   = 1092;    // = ResolutionWH[1]

// Flash (對齊 SPI_read.c)
#ifndef NO_FLASH
#define CMD_READ_DATA     0x03           // Standard SPI Read (不需 dummy byte)
#define FLASH_SIZE        0x800000       // 8 MB (= 8388608, 對齊實際 flash 容量 / SPI_read.c)
#define CHUNK_SIZE        32768          // 32 KB
#endif

// ===================== Table2D =====================
struct Table2D {
    int rows = 0;
    int cols = 0;
    std::vector<int> data;

    void Init(int r, int c) {
        rows = r; cols = c;
        data.assign(static_cast<std::size_t>(r) * c, 0);
    }
    int  Get(int r, int c) const { return data[static_cast<std::size_t>(r) * cols + c]; }
    void Set(int r, int c, int v) { data[static_cast<std::size_t>(r) * cols + c] = v; }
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
        return static_cast<std::size_t>(ruleRows) *
               static_cast<std::size_t>(ruleCols);
    }
    std::size_t TotalBytes() const {
        return 3 * IndexBytesPerColor() + 3 * RuleBytesPerColor();
    }
};

// ===================== Helpers =====================

// 對齊 C# LoadIntTableFromBin14bit: MSB-first bit reading
// 等同於 Convert.ToString(b, 2).PadLeft(8, '0') 串成 bit 字串再 Substring(bitPos, 14)
static int ReadBitsMsbFirst(const uint8_t* data,
                            std::size_t totalBits,
                            std::size_t bitOffset,
                            int width)
{
    int value = 0;
    for (int i = 0; i < width; ++i) {
        std::size_t pos = bitOffset + i;
        if (pos >= totalBits) {
            // 超出範圍視為 0 (C# 端在打包尾端用 '0' 補齊)
            value = (value << 1);
            continue;
        }
        std::size_t bytePos = pos >> 3;
        int bitInByte = 7 - static_cast<int>(pos & 0x07);
        int bit = (data[bytePos] >> bitInByte) & 0x01;
        value = (value << 1) | bit;
    }
    return value;
}

// 解 14-bit packed Index 表 (對齊 SaveIntTableToBin14bit)
static bool Unpack14bitTable(const uint8_t* data, std::size_t dataBytes,
                             int rows, int cols, Table2D& out)
{
    std::size_t totalBits  = static_cast<std::size_t>(rows) *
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
            out.Set(r, c, v);
            bitPos += INDEX_BITS_PER_VALUE;
        }
    }
    return true;
}

// 解 8-bit Rule 表 (對齊 SaveIntTableToBin8bit)
static bool Unpack8bitTable(const uint8_t* data, std::size_t dataBytes,
                            int rows, int cols, Table2D& out)
{
    std::size_t needed = static_cast<std::size_t>(rows) *
                         static_cast<std::size_t>(cols);
    if (dataBytes < needed) {
        std::cerr << "[ERROR] 8-bit unpack: have " << dataBytes
                  << " bytes, need " << needed << "\n";
        return false;
    }

    out.Init(rows, cols);
    std::size_t idx = 0;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            out.Set(r, c, static_cast<int>(data[idx++]));
        }
    }
    return true;
}

// 找最後一筆非零列 (用來修剪 Rule 表尾端 padding 零列)
static int CountNonZeroRows(const Table2D& t)
{
    int lastNonZero = -1;
    for (int r = 0; r < t.rows; ++r) {
        for (int c = 0; c < t.cols; ++c) {
            if (t.Get(r, c) != 0) { lastNonZero = r; break; }
        }
    }
    return lastNonZero + 1;
}

static bool SaveTableCsv(const Table2D& t, const fs::path& filePath, int rowLimit)
{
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
            ofs << t.Get(r, c);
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
                               uint32_t& outChecksum)
{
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

// ===================== 主解析流程 =====================
static int ParseAndExportCsv(const std::vector<uint8_t>& raw,
                             const fs::path& outDir,
                             const std::string& baseName,
                             const Layout& layout,
                             bool trimRule,
                             bool trimIndex,
                             int  dumpHexBytes)
{
    std::size_t expected = layout.TotalBytes();
    std::cout << "================ Layout ================\n"
              << "Index size : " << layout.indexRows << " x " << layout.indexCols
              << "  (14-bit packed, " << layout.IndexBytesPerColor()
              << " bytes per color)\n"
              << "Rule  size : " << layout.ruleRows  << " x " << layout.ruleCols
              << "  (8-bit, "    << layout.RuleBytesPerColor()
              << " bytes per color)\n"
              << "Expected   : " << expected << " bytes\n"
              << "Got        : " << raw.size() << " bytes\n";

    if (raw.size() < expected) {
        std::cerr << "[ERROR] Data too small. Got " << raw.size()
                  << ", need " << expected
                  << ". 請確認 --rows / --cols 是否正確。\n";
        return 4;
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

    // 按 MergeAllBinFiles 的順序逐段切出:
    //   R_Index → G_Index → B_Index → R_Rule → G_Rule → B_Rule
    std::size_t off = 0;
    const uint8_t* p = raw.data();
    std::size_t idxBytes  = layout.IndexBytesPerColor();
    std::size_t ruleBytes = layout.RuleBytesPerColor();

    Table2D R_Index, G_Index, B_Index;
    Table2D R_Rule,  G_Rule,  B_Rule;

    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, R_Index))
        return 20;
    off += idxBytes;

    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, G_Index))
        return 21;
    off += idxBytes;

    if (!Unpack14bitTable(p + off, idxBytes, layout.indexRows, layout.indexCols, B_Index))
        return 22;
    off += idxBytes;

    if (!Unpack8bitTable(p + off, ruleBytes, layout.ruleRows, layout.ruleCols, R_Rule))
        return 23;
    off += ruleBytes;

    if (!Unpack8bitTable(p + off, ruleBytes, layout.ruleRows, layout.ruleCols, G_Rule))
        return 24;
    off += ruleBytes;

    if (!Unpack8bitTable(p + off, ruleBytes, layout.ruleRows, layout.ruleCols, B_Rule))
        return 25;
    off += ruleBytes;

    // 修剪 Rule 表尾端 padding 零列 (PadTableToFixedRows 補到 16384)
    int rRuleValid = CountNonZeroRows(R_Rule);
    int gRuleValid = CountNonZeroRows(G_Rule);
    int bRuleValid = CountNonZeroRows(B_Rule);

    // Index 表理論上不會有 padding 零列 (因為原始 rows = indexRows),
    // 但若使用者指定的 rows 比實際大,末端也會是 0;此時若 trimIndex 為 true,
    // 用三個 channel 聯集修剪。
    int rIdxValid = R_Index.rows;
    int gIdxValid = G_Index.rows;
    int bIdxValid = B_Index.rows;
    if (trimIndex) {
        int nzR = CountNonZeroRows(R_Index);
        int nzG = CountNonZeroRows(G_Index);
        int nzB = CountNonZeroRows(B_Index);
        int nzMax = std::max({nzR, nzG, nzB});
        if (nzMax > 0 && nzMax < R_Index.rows) {
            rIdxValid = gIdxValid = bIdxValid = nzMax;
        }
    }

    std::cout << "----------------- Decoded -----------------\n"
              << "R_Index = " << R_Index.rows << " x " << R_Index.cols
              << "  (output rows: " << rIdxValid << ")\n"
              << "G_Index = " << G_Index.rows << " x " << G_Index.cols
              << "  (output rows: " << gIdxValid << ")\n"
              << "B_Index = " << B_Index.rows << " x " << B_Index.cols
              << "  (output rows: " << bIdxValid << ")\n"
              << "R_Rule  = " << R_Rule.rows  << " x " << R_Rule.cols
              << "  (valid: " << rRuleValid << ")\n"
              << "G_Rule  = " << G_Rule.rows  << " x " << G_Rule.cols
              << "  (valid: " << gRuleValid << ")\n"
              << "B_Rule  = " << B_Rule.rows  << " x " << B_Rule.cols
              << "  (valid: " << bRuleValid << ")\n";

    // 輸出 CSV
    std::error_code ec;
    fs::create_directories(outDir, ec);
    if (ec) {
        std::cerr << "[ERROR] Cannot create output dir: " << outDir.string()
                  << " (" << ec.message() << ")\n";
        return 11;
    }

    fs::path rIdxPath  = outDir / (baseName + "_R_Index.csv");
    fs::path gIdxPath  = outDir / (baseName + "_G_Index.csv");
    fs::path bIdxPath  = outDir / (baseName + "_B_Index.csv");
    fs::path rRulePath = outDir / (baseName + "_R_Rule.csv");
    fs::path gRulePath = outDir / (baseName + "_G_Rule.csv");
    fs::path bRulePath = outDir / (baseName + "_B_Rule.csv");

    bool ok = true;
    ok &= SaveTableCsv(R_Index, rIdxPath,  rIdxValid);
    ok &= SaveTableCsv(G_Index, gIdxPath,  gIdxValid);
    ok &= SaveTableCsv(B_Index, bIdxPath,  bIdxValid);
    ok &= SaveTableCsv(R_Rule,  rRulePath, trimRule ? rRuleValid : -1);
    ok &= SaveTableCsv(G_Rule,  gRulePath, trimRule ? gRuleValid : -1);
    ok &= SaveTableCsv(B_Rule,  bRulePath, trimRule ? bRuleValid : -1);

    if (!ok) {
        std::cerr << "[ERROR] One or more CSV writes failed.\n";
        return 12;
    }

    std::cout
        << "------------------ CSV Output ------------------\n"
        << "Mode    : Rule = "  << (trimRule  ? "Trim" : "Full")
        << ", Index = "         << (trimIndex ? "Trim" : "Full") << "\n"
        << "R_Index : " << rIdxPath.string()  << "\n"
        << "G_Index : " << gIdxPath.string()  << "\n"
        << "B_Index : " << bIdxPath.string()  << "\n"
        << "R_Rule  : " << rRulePath.string() << "\n"
        << "G_Rule  : " << gRulePath.string() << "\n"
        << "B_Rule  : " << bRulePath.string() << "\n"
        << "================================================\n"
        << "Done.\n";
    return 0;
}

// ===================== Main =====================
static void PrintUsage(const char* exe)
{
    std::cerr
        << "Usage:\n"
        << "  Read file :  "      << exe
        << " <bin_path> [output_dir] [--rows R] [--cols C]\n"
        << "                       [--full] [--no-trim-index] [--dump-hex N]\n"
#ifndef NO_FLASH
        << "  Read flash:  sudo " << exe
        << " --flash [output_dir] [--rows R] [--cols C]\n"
        << "                       [--flash-offset OFF] [--full] [--no-trim-index]\n"
        << "                       [--dump-hex N] [--save-bin <path>]\n"
#endif
        << "\nOptions:\n"
        << "  --rows N          Index 行數 (預設 " << DEFAULT_INDEX_ROWS << ")\n"
        << "  --cols N          Index 欄數 (預設 " << DEFAULT_INDEX_COLS << ")\n"
        << "  --full            Rule CSV 輸出完整 " << RULE_ROWS << " 列 (預設只輸出有效列)\n"
        << "  --no-trim-index   不修剪 Index CSV 尾端的全零列 (預設修剪)\n"
        << "  --dump-hex N      印出 BIN 前 N bytes 的 hex (除錯用)\n"
#ifndef NO_FLASH
        << "  --flash           從 FT4222 SPI Flash 讀取整顆 8 MB (Standard Single SPI, CMD 0x03)\n"
        << "  --flash-offset O  Flash 起始位址 (預設 0)\n"
        << "  --save-bin <p>    讀 Flash 時順便 dump bin 到指定路徑\n"
#endif
        ;
}

int main(int argc, char* argv[])
{
    if (argc < 2) { PrintUsage(argv[0]); return 1; }

    bool fromFlash    = false;
    bool trimRule     = true;
    bool trimIndex    = true;
    int  dumpHexBytes = 0;
    int  indexRows    = DEFAULT_INDEX_ROWS;
    int  indexCols    = DEFAULT_INDEX_COLS;
    uint32_t flashOffset = 0;
    fs::path binPath;
    fs::path outDir;
    fs::path saveBinPath;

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
        if      (a == "--flash")           { fromFlash = true; }
        else if (a == "--full")            { trimRule = false; }
        else if (a == "--no-trim-index")   { trimIndex = false; }
        else if (a == "--rows")            { if (!readIntArg(i, indexRows, "--rows")) return 1; }
        else if (a == "--cols")            { if (!readIntArg(i, indexCols, "--cols")) return 1; }
        else if (a == "--dump-hex")        { if (!readIntArg(i, dumpHexBytes, "--dump-hex")) return 1; }
        else if (a == "--flash-offset") {
            if (++i >= argc) { std::cerr << "[ERROR] --flash-offset needs a number.\n"; return 1; }
            flashOffset = static_cast<uint32_t>(std::strtoul(argv[i], nullptr, 0));
        }
        else if (a == "--save-bin") {
            if (++i >= argc) { std::cerr << "[ERROR] --save-bin needs a path.\n"; return 1; }
            saveBinPath = argv[i];
        }
        else if (binPath.empty() && !fromFlash) { binPath = a; }
        else if (outDir.empty())                { outDir = a; }
        else { std::cerr << "[WARN] Ignored arg: " << a << "\n"; }
    }

    Layout layout{ indexRows, indexCols, RULE_ROWS, RULE_COLS };

    std::vector<uint8_t> raw;
    std::string baseName;

    if (fromFlash) {
#ifdef NO_FLASH
        std::cerr << "[ERROR] Flash mode disabled at compile time (NO_FLASH).\n";
        return 30;
#else
        uint32_t checksum = 0;
        // 讀滿整顆 flash (8 MB),checksum 才會與 SPIread 一致
        if (!ReadFlashViaFt4222(raw, static_cast<std::size_t>(FLASH_SIZE) - flashOffset, flashOffset, checksum))
            return 31;

        if (!saveBinPath.empty()) {
            std::ofstream ofs(saveBinPath, std::ios::out | std::ios::binary | std::ios::trunc);
            if (!ofs) {
                std::cerr << "[WARN] Cannot save raw bin to "
                          << saveBinPath.string() << "\n";
            } else {
                ofs.write(reinterpret_cast<const char*>(raw.data()),
                          static_cast<std::streamsize>(raw.size()));
                std::cout << "Raw bin saved: " << saveBinPath.string() << "\n";
            }
        }

        if (outDir.empty()) outDir = fs::current_path();
        baseName = "flash_dump_Decoded";
#endif
    } else {
        if (binPath.empty()) { PrintUsage(argv[0]); return 1; }
        if (!fs::exists(binPath)) {
            std::cerr << "[ERROR] File not found: " << binPath.string() << "\n";
            return 2;
        }

        std::ifstream ifs(binPath, std::ios::in | std::ios::binary | std::ios::ate);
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

        if (outDir.empty()) {
            outDir = binPath.parent_path();
            if (outDir.empty()) outDir = fs::current_path();
        }
        baseName = binPath.stem().string() + "_Decoded";

        std::cout << "Reading from file: " << binPath.string()
                  << " (" << fileSize << " bytes)\n";
    }

    return ParseAndExportCsv(raw, outDir, baseName, layout,
                             trimRule, trimIndex, dumpHexBytes);
}