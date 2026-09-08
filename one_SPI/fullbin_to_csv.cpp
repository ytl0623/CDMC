// fullbin_to_csv.cpp
// 從 FT4222 QSPI Flash 讀取 CDMC_Full_Bin_Format，或從現有 bin 檔解析，
// 輸出 6 張 CSV (R/G/B Index + R/G/B Rule)
//
// 適用平台: Linux x86_64 / aarch64 (Jetson Orin NX)
//          需 FT4222 / FTD2XX 共享函式庫
//
// 編譯:
//   g++ -std=c++17 -O2 fullbin_to_csv.cpp -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. -o fullbin_to_csv
//
// 使用:
//   讀 Flash 解析:    sudo ./fullbin_to_csv --flash [output_dir] [--full] [--save-bin <path>]
//   讀現有 bin 解析:  ./fullbin_to_csv <bin_path> [output_dir] [--full]
//   sudo ./fullbin_to_csv --flash --full CDMC
//   sudo ./fullbin_to_csv CDMC_Full_Bin_Format_0512.bin --full CDMC
//
//   --flash           從 FT4222 QSPI Flash 直接讀取 16MB 並解析
//   --save-bin <p>    讀 Flash 時，將原始 bin 也存一份到 p
//   --full            Rule 表輸出完整 16384 列 (預設 Trim)
//   [output_dir]      輸出 CSV 資料夾 (預設: bin 同層或目前目錄)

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

extern "C" {
#include "ftd2xx.h"
#include "libft4222.h"
}

namespace fs = std::filesystem;

// ===================== Full Bin 結構常數 =====================
static constexpr int  HeaderBlockBytes = 0x1000;
static constexpr int  Lut2CrcOffset    = 0x001000;
static constexpr int  Lut2DataOffset   = 0x001002;
static constexpr int  Lut1CrcOffset    = 0x100000;
static constexpr int  Lut1DataOffset   = 0x100002;

static constexpr int  RowsPerColor     = 16384;
static constexpr int  ColsPerColor     = 21;
static constexpr int  BytesPerColor    = RowsPerColor * ColsPerColor;
static constexpr int  Lut2TotalBytes   = BytesPerColor * 3;

static constexpr int  RegBaseOffset    = 0x006;

// ===================== Flash 讀取常數 =====================
#define CMD_QUAD_READ_6B  0x6B
#define FLASH_SIZE        0x1000000      // 16 MB
#define CHUNK_SIZE        32768          // 32 KB

// ===================== Helpers =====================

static uint32_t ReadUInt32BigEndian(const std::vector<uint8_t>& src, std::size_t off)
{
    return (static_cast<uint32_t>(src[off + 0]) << 24) |
           (static_cast<uint32_t>(src[off + 1]) << 16) |
           (static_cast<uint32_t>(src[off + 2]) <<  8) |
            static_cast<uint32_t>(src[off + 3]);
}

static int SizeCodeToValue(int code)
{
    switch (code) {
        case 0: return 1;
        case 1: return 2;
        case 2: return 4;
        default:
            std::cerr << "[ERROR] Unsupported size code: " << code << "\n";
            std::exit(10);
    }
}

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

static Table2D ParseColorBlock(const std::vector<uint8_t>& raw,
                               std::size_t baseOffset, int rows, int cols)
{
    Table2D t;
    t.Init(rows, cols);
    for (int r = 0; r < rows; ++r) {
        std::size_t rowBase = baseOffset + static_cast<std::size_t>(r) * cols;
        for (int c = 0; c < cols; ++c) {
            t.Set(r, c, static_cast<int>(raw[rowBase + c]));
        }
    }
    return t;
}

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

// ===================== LUT1 反向解碼 =====================
//
// 對齊 CDMC_Lib BuildPacketsFromMergedLines 的格式:
//   - 每一壓縮列 = packetNum 個 512-bit packet
//   - 每個 packet 內塞 floor(512 / dBits) 個 D-block,末端對齊 512-bit 補 0
//   - D-block 不跨 packet 邊界 (這是與原版最關鍵的差異)
//   - 每個 D-block = 12 個 token,每個 token = lutBits bits
//   - 12 個 token 為 (R,G,B) × 4 組,順序與 BuildMergedLine 相同
//
static void DecodeLut1ToIndexTables(
    const std::vector<uint8_t>& lut1Bytes,
    int lutBits, int blockWidth, int /*blockHeight*/,
    int vActive, int packetNum,
    Table2D& rIndex, Table2D& gIndex, Table2D& bIndex)
{
    constexpr int packetBits = 512;
    constexpr int valuesPerD = 12;
    const int     dBits      = valuesPerD * lutBits;   // 156 (13b) or 168 (14b)

    int rowCount = (vActive > 0) ? vActive : 1;
    if (packetNum <= 0) packetNum = 1;

    // ---- 關鍵修正: 每個 packet 各自塞 dCountPerPacket 個 D-block ----
    int dCountPerPacket      = packetBits / dBits;
    int dCountPerRow         = dCountPerPacket * packetNum;
    int tokensPerRow         = dCountPerRow * valuesPerD;
    int bitsPerCompressedRow = packetBits * packetNum;

    // BuildMergedLine: 主 sample 區 + (blockWidth > 1 時) 尾端 RGB 補一次
    int trailing     = (blockWidth > 1) ? 3 : 0;
    int mainTokenCnt = tokensPerRow - trailing;
    int mainSamples  = mainTokenCnt / 3;
    int colCount     = mainSamples * blockWidth;
    if (colCount <= 0) colCount = 1;

    rIndex.Init(rowCount, colCount);
    gIndex.Init(rowCount, colCount);
    bIndex.Init(rowCount, colCount);

    std::size_t totalBits = static_cast<std::size_t>(lut1Bytes.size()) * 8u;

    // MSB-first 取 width-bit (與 C# Convert.ToString(b,2).PadLeft(8,'0') 一致)
    auto readBits = [&](std::size_t bitOffset, int width) -> int {
        int value = 0;
        for (int i = 0; i < width; ++i) {
            std::size_t pos     = bitOffset + i;
            std::size_t bytePos = pos >> 3;
            int bitInByte       = 7 - static_cast<int>(pos & 0x07);
            int bit = (lut1Bytes[bytePos] >> bitInByte) & 0x01;
            value = (value << 1) | bit;
        }
        return value;
    };

    int totalRowsAvailable =
        static_cast<int>(totalBits / static_cast<std::size_t>(bitsPerCompressedRow));
    int useRows = std::min(rowCount, totalRowsAvailable);

    for (int row = 0; row < useRows; ++row) {
        std::size_t rowBitOffset = static_cast<std::size_t>(row) * bitsPerCompressedRow;

        // 逐 packet → 逐 D-block → 逐 token,每進新 packet 就跳到 512-bit 邊界
        for (int pkt = 0; pkt < packetNum; ++pkt) {
            std::size_t pktBitOffset =
                rowBitOffset + static_cast<std::size_t>(pkt) * packetBits;

            for (int d = 0; d < dCountPerPacket; ++d) {
                int tokenBaseInRow = (pkt * dCountPerPacket + d) * valuesPerD;
                if (tokenBaseInRow >= tokensPerRow) break;

                std::size_t dBitOffset =
                    pktBitOffset + static_cast<std::size_t>(d) * dBits;

                for (int v = 0; v < valuesPerD; ++v) {
                    int t = tokenBaseInRow + v;
                    if (t >= tokensPerRow) break;

                    std::size_t tokenBitOffset =
                        dBitOffset + static_cast<std::size_t>(v) * lutBits;
                    if (tokenBitOffset + lutBits > totalBits) break;

                    int value   = readBits(tokenBitOffset, lutBits);
                    int triple  = t / 3;
                    int channel = t % 3;

                    int targetCol = (triple < mainSamples)
                                    ? (triple * blockWidth)
                                    : (colCount - 1);
                    if (targetCol < 0 || targetCol >= colCount) continue;

                    switch (channel) {
                        case 0: rIndex.Set(row, targetCol, value); break;
                        case 1: gIndex.Set(row, targetCol, value); break;
                        case 2: bIndex.Set(row, targetCol, value); break;
                    }
                }
            }
        }
    }
}

// ===================== Flash 讀取 =====================

static bool ReadFlashViaFt4222(std::vector<uint8_t>& outBuf, uint32_t& outChecksum)
{
    FT_HANDLE ftHandle = nullptr;
    DWORD szTransferred = 0;
    FT4222_STATUS status;

    if (FT_Open(0, &ftHandle) != FT_OK) {
        std::cerr << "[ERROR] Cannot open FT4222 device.\n";
        return false;
    }

    status = FT4222_SPIMaster_Init(ftHandle, SPI_IO_QUAD, CLK_DIV_2,
                                   CLK_IDLE_LOW, CLK_LEADING, 0x01);
    if (status != FT4222_OK) {
        std::cerr << "[ERROR] SPI init failed, status=" << status << "\n";
        FT_Close(ftHandle);
        return false;
    }

    FT4222_SPIMaster_SetCS(ftHandle, CS_ACTIVE_LOW);
    std::cout << "--- Reading 128Mb Flash via QSPI (3-byte Addr) ---\n";
    std::cout << "Chunk Size : " << CHUNK_SIZE << " bytes\n";

    outBuf.resize(FLASH_SIZE);
    outChecksum = 0;

    auto t0 = std::chrono::steady_clock::now();
    bool ok = true;

    uint8_t writeBuf[5];

    for (uint32_t addr = 0; addr < FLASH_SIZE; addr += CHUNK_SIZE) {
        uint16 readLen = static_cast<uint16>(CHUNK_SIZE);
        if (addr + CHUNK_SIZE > FLASH_SIZE)
            readLen = static_cast<uint16>(FLASH_SIZE - addr);

        writeBuf[0] = CMD_QUAD_READ_6B;
        writeBuf[1] = static_cast<uint8_t>((addr >> 16) & 0xFF);
        writeBuf[2] = static_cast<uint8_t>((addr >> 8)  & 0xFF);
        writeBuf[3] = static_cast<uint8_t>( addr        & 0xFF);
        writeBuf[4] = 0x00;     // Dummy

        status = FT4222_SPIMaster_MultiReadWrite(
            ftHandle,
            outBuf.data() + addr,
            writeBuf,
            5, 0, readLen,
            &szTransferred);

        if (status != FT4222_OK) {
            std::cerr << "\n[ERROR] Read failed at 0x"
                      << std::hex << addr << std::dec
                      << ", code=" << status << "\n";
            ok = false;
            break;
        }

        for (uint32_t i = 0; i < szTransferred; ++i)
            outChecksum += outBuf[addr + i];

        if ((addr % 0x80000) == 0) {
            float progress = static_cast<float>(addr) / FLASH_SIZE * 100.0f;
            std::printf("\rReading: %.1f%% [Addr: 0x%06X]", progress, addr);
            std::fflush(stdout);
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    double sec = std::chrono::duration<double>(t1 - t0).count();

    std::cout << "\n\n--- Flash Read Result ---\n";
    if (ok) {
        std::cout << "Status     : 100.0% [Done]\n";
        std::cout << "File size  : " << FLASH_SIZE << " bytes\n";
        std::printf("Total time : %.3f sec\n", sec);
        std::printf("Avg speed  : %.2f KB/s\n", (FLASH_SIZE / 1024.0) / sec);
        std::printf("Checksum   : 0x%08X\n", outChecksum);
    }
    std::cout << "-------------------------\n";

    FT4222_UnInitialize(ftHandle);
    FT_Close(ftHandle);
    return ok;
}

// ===================== 解析共用流程 =====================

static int ParseAndExportCsv(const std::vector<uint8_t>& raw,
                             const fs::path& outDir,
                             const std::string& baseName,
                             bool trimRule)
{
    if (raw.size() < static_cast<std::size_t>(Lut1DataOffset + 1)) {
        std::cerr << "[ERROR] Data too small. Need at least "
                  << Lut1DataOffset << " bytes, got " << raw.size() << ".\n";
        return 4;
    }

    if (!(raw[0] == 0xAA && raw[1] == 0x55 && raw[2] == 0x5A && raw[3] == 0xA5)) {
        std::cerr << "[ERROR] Header magic mismatch. Expected AA 55 5A A5, got "
                  << std::hex
                  << static_cast<int>(raw[0]) << " "
                  << static_cast<int>(raw[1]) << " "
                  << static_cast<int>(raw[2]) << " "
                  << static_cast<int>(raw[3])
                  << std::dec << "\n";
        return 6;
    }

    int indexBitSel = (raw[RegBaseOffset + 0x00] >> 5) & 0x07;
    int hsizeCode   = (raw[RegBaseOffset + 0x00] >> 3) & 0x03;
    int vsizeCode   = (raw[RegBaseOffset + 0x00] >> 1) & 0x03;

    int lutBits     = indexBitSel + 8;
    int blockWidth  = SizeCodeToValue(hsizeCode);
    int blockHeight = SizeCodeToValue(vsizeCode);

    if (lutBits != 13 && lutBits != 14) {
        std::cerr << "[ERROR] Unsupported lutBits: " << lutBits << "\n";
        return 7;
    }

    int vActiveHi = (raw[RegBaseOffset + 0x9E] >> 3) & 0x0F;
    int vActiveLo =  raw[RegBaseOffset + 0x9F];
    int vActive   = (vActiveHi << 8) | vActiveLo;

    int pktHi     = (raw[RegBaseOffset + 0x9D] >> 7) & 0x01;
    int pktLo     =  raw[RegBaseOffset + 0xA0];
    int packetNum = (pktHi << 8) | pktLo;

    uint32_t lut1Length = ReadUInt32BigEndian(raw, 326);
    uint32_t lut2Length = ReadUInt32BigEndian(raw, 330);

    if (static_cast<int>(lut2Length) != Lut2TotalBytes) {
        std::cerr << "[ERROR] LUT2 length in header = " << lut2Length
                  << ", expected " << Lut2TotalBytes << "\n";
        return 8;
    }

    std::size_t requiredSize = static_cast<std::size_t>(Lut1DataOffset) + lut1Length;
    if (raw.size() < requiredSize) {
        std::cerr << "[ERROR] Data size " << raw.size()
                  << " smaller than required " << requiredSize << "\n";
        return 9;
    }

    std::cout
        << "================ Full Bin Parsed ================\n"
        << "Data size   : " << raw.size() << " bytes\n"
        << "-- Header --\n"
        << "lutBits     = " << lutBits << "\n"
        << "BlockSize   = " << blockWidth << " x " << blockHeight << "\n"
        << "v_active    = " << vActive << "\n"
        << "packet_num  = " << packetNum << "\n"
        << "LUT1 length = " << lut1Length << " bytes\n"
        << "LUT2 length = " << lut2Length << " bytes\n";

    // -------- Rule (LUT2) --------
    Table2D R_Rule = ParseColorBlock(raw, Lut2DataOffset + 0 * BytesPerColor, RowsPerColor, ColsPerColor);
    Table2D G_Rule = ParseColorBlock(raw, Lut2DataOffset + 1 * BytesPerColor, RowsPerColor, ColsPerColor);
    Table2D B_Rule = ParseColorBlock(raw, Lut2DataOffset + 2 * BytesPerColor, RowsPerColor, ColsPerColor);

    int rRuleValid = CountNonZeroRows(R_Rule);
    int gRuleValid = CountNonZeroRows(G_Rule);
    int bRuleValid = CountNonZeroRows(B_Rule);

    // -------- Index (LUT1) --------
    std::vector<uint8_t> lut1Bytes(lut1Length);
    std::memcpy(lut1Bytes.data(), raw.data() + Lut1DataOffset, lut1Length);

    Table2D R_Index, G_Index, B_Index;
    DecodeLut1ToIndexTables(lut1Bytes, lutBits, blockWidth, blockHeight,
                            vActive, packetNum,
                            R_Index, G_Index, B_Index);

    std::cout
        << "-- Index --\n"
        << "R_Index = " << R_Index.rows << " x " << R_Index.cols << "\n"
        << "G_Index = " << G_Index.rows << " x " << G_Index.cols << "\n"
        << "B_Index = " << B_Index.rows << " x " << B_Index.cols << "\n"
        << "-- Rule  --\n"
        << "R_Rule  = " << RowsPerColor << " x " << ColsPerColor
        << "  (valid: " << rRuleValid << ")\n"
        << "G_Rule  = " << RowsPerColor << " x " << ColsPerColor
        << "  (valid: " << gRuleValid << ")\n"
        << "B_Rule  = " << RowsPerColor << " x " << ColsPerColor
        << "  (valid: " << bRuleValid << ")\n";

    // -------- 輸出 CSV --------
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
    ok &= SaveTableCsv(R_Index, rIdxPath,  -1);
    ok &= SaveTableCsv(G_Index, gIdxPath,  -1);
    ok &= SaveTableCsv(B_Index, bIdxPath,  -1);
    ok &= SaveTableCsv(R_Rule,  rRulePath, trimRule ? rRuleValid : -1);
    ok &= SaveTableCsv(G_Rule,  gRulePath, trimRule ? gRuleValid : -1);
    ok &= SaveTableCsv(B_Rule,  bRulePath, trimRule ? bRuleValid : -1);

    if (!ok) {
        std::cerr << "[ERROR] One or more CSV writes failed.\n";
        return 12;
    }

    std::cout
        << "------------------- CSV Output ------------------\n"
        << "Mode    : Rule = " << (trimRule ? "Trim" : "Full") << "\n"
        << "R_Index : " << rIdxPath.string()  << "\n"
        << "G_Index : " << gIdxPath.string()  << "\n"
        << "B_Index : " << bIdxPath.string()  << "\n"
        << "R_Rule  : " << rRulePath.string() << "\n"
        << "G_Rule  : " << gRulePath.string() << "\n"
        << "B_Rule  : " << bRulePath.string() << "\n"
        << "=================================================\n"
        << "Done.\n";

    return 0;
}

// ===================== Main =====================

static void PrintUsage(const char* exe)
{
    std::cerr
        << "Usage:\n"
        << "  Read flash:  sudo " << exe
        << " --flash [output_dir] [--full] [--save-bin <path>]\n"
        << "  Read file :  "      << exe
        << " <bin_path> [output_dir] [--full]\n";
}

int main(int argc, char* argv[])
{
    if (argc < 2) { PrintUsage(argv[0]); return 1; }

    bool fromFlash   = false;
    bool trimRule    = true;
    fs::path binPath;
    fs::path outDir;
    fs::path saveBinPath;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--flash") {
            fromFlash = true;
        } else if (a == "--full") {
            trimRule = false;
        } else if (a == "--save-bin") {
            if (++i >= argc) {
                std::cerr << "[ERROR] --save-bin needs a path.\n"; return 1;
            }
            saveBinPath = argv[i];
        } else if (binPath.empty() && !fromFlash) {
            binPath = a;
        } else if (outDir.empty()) {
            outDir = a;
        } else {
            std::cerr << "[WARN] Ignored arg: " << a << "\n";
        }
    }

    std::vector<uint8_t> raw;
    std::string baseName;

    if (fromFlash) {
        // ---- Path A: 從 FT4222 Flash 直接讀 ----
        uint32_t checksum = 0;
        if (!ReadFlashViaFt4222(raw, checksum))
            return 20;

        // 可選: 同時 dump 一份 bin 到磁碟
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

    } else {
        // ---- Path B: 從現有 bin 檔讀 ----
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

    return ParseAndExportCsv(raw, outDir, baseName, trimRule);
}