using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

namespace CDMC_Lib
{
    public class ClusteringResult
    {
        public int[,] R_Index { get; set; }
        public int[,] G_Index { get; set; }
        public int[,] B_Index { get; set; }

        public int[,] R_Rule { get; set; }
        public int[,] G_Rule { get; set; }
        public int[,] B_Rule { get; set; }
    }

    public class CdmcBinConfig
    {
        public int DmcEnable { get; set; } = 1;
        public int HSize { get; set; } = 1;
        public int VSize { get; set; } = 1;
        public int LutBits { get; set; } = 14;

        public int LevelB { get; set; }
        public int Level1 { get; set; } = 32;
        public int Level2 { get; set; } = 64;
        public int Level3 { get; set; } = 96;
        public int Level4 { get; set; } = 128;
        public int Level5 { get; set; } = 192;
        public int Level6 { get; set; } = 224;
        public int Level7 { get; set; } = 255;
        public int LevelW { get; set; } = 255;

        public int VActive { get; set; }
        public int PacketNum { get; set; }
        public int TransNum { get; set; }

        public int RegSectionBytes { get; set; } = 320;

        // 若未來需要對齊舊版 CSV 欄位順序，可再擴充使用
        public string RegOrderCsvPath { get; set; }
        public bool OutputSpiDataCutStyleRegBin { get; set; } = false;
    }

    public class PackageResult
    {
        public string OutputRoot { get; set; }

        public string BigTableCsvPath { get; set; }
        public string Lut1HexPath { get; set; }
        public string Lut1BinaryPath { get; set; }

        public string RRuleHexCsvPath { get; set; }
        public string GRuleHexCsvPath { get; set; }
        public string BRuleHexCsvPath { get; set; }

        public string RRuleHexTxtPath { get; set; }
        public string GRuleHexTxtPath { get; set; }
        public string BRuleHexTxtPath { get; set; }

        public string RegCsvPath { get; set; }
        public string RegBinaryPath { get; set; }
        public string Lut2BinaryPath { get; set; }
        public string CombinedBinPath { get; set; }

        public int PacketCount { get; set; }
        public int BigTableCompressedLineCount { get; set; }
        public int RRuleCount { get; set; }
        public int GRuleCount { get; set; }
        public int BRuleCount { get; set; }
        public int RegByteCount { get; set; }
        public int Lut2ByteCount { get; set; }
        public int CombinedBinByteCount { get; set; }
    }

    internal sealed class ChannelPackResult
    {
        public string ChannelKey { get; set; }
        public int[] Mag { get; set; }
        public int[] Offset { get; set; }
        public byte[,] Lut2Table { get; set; }
    }

    internal sealed class RegField
    {
        public string Name { get; set; }
        public int BitWidth { get; set; }
        public int Value { get; set; }
        public string Source { get; set; }
    }

    public class CDMC_Lib
    {
        private Bitmap[] bmpR = new Bitmap[7];
        private Bitmap[] bmpG = new Bitmap[7];
        private Bitmap[] bmpB = new Bitmap[7];

        public void SetImages(Bitmap[] r, Bitmap[] g, Bitmap[] b)
        {
            ValidateBitmapArray(r, "R");
            ValidateBitmapArray(g, "G");
            ValidateBitmapArray(b, "B");

            int width = r[0].Width;
            int height = r[0].Height;

            for (int i = 0; i < 7; i++)
            {
                if (r[i].Width != width || r[i].Height != height)
                    throw new ArgumentException($"R[{i}] size mismatch");

                if (g[i].Width != width || g[i].Height != height)
                    throw new ArgumentException($"G[{i}] size mismatch");

                if (b[i].Width != width || b[i].Height != height)
                    throw new ArgumentException($"B[{i}] size mismatch");
            }

            bmpR = r;
            bmpG = g;
            bmpB = b;
        }

        private void ValidateBitmapArray(Bitmap[] arr, string name)
        {
            if (arr == null)
                throw new ArgumentNullException($"{name} bitmap array is null.");

            if (arr.Length != 7)
                throw new ArgumentException($"{name} bitmap array length must be 7.");

            for (int i = 0; i < 7; i++)
            {
                if (arr[i] == null)
                    throw new ArgumentException($"{name}[{i}] is null.");
            }
        }

        private void CheckImagesReady()
        {
            ValidateBitmapArray(bmpR, "R");
            ValidateBitmapArray(bmpG, "G");
            ValidateBitmapArray(bmpB, "B");

            int w = bmpR[0].Width;
            int h = bmpR[0].Height;

            for (int i = 0; i < 7; i++)
            {
                if (bmpR[i].Width != w || bmpR[i].Height != h)
                    throw new Exception($"R image {i} size mismatch");

                if (bmpG[i].Width != w || bmpG[i].Height != h)
                    throw new Exception($"G image {i} size mismatch");

                if (bmpB[i].Width != w || bmpB[i].Height != h)
                    throw new Exception($"B image {i} size mismatch");
            }
        }

        private byte[] BitmapToBGR(Bitmap bmp)
        {
            Rectangle rect = new Rectangle(0, 0, bmp.Width, bmp.Height);

            Bitmap workBmp = bmp;
            bool needDispose = false;

            if (bmp.PixelFormat != PixelFormat.Format24bppRgb)
            {
                workBmp = new Bitmap(bmp.Width, bmp.Height, PixelFormat.Format24bppRgb);
                using (Graphics g = Graphics.FromImage(workBmp))
                {
                    g.DrawImage(bmp, 0, 0, bmp.Width, bmp.Height);
                }
                needDispose = true;
            }

            BitmapData bmpData = null;
            try
            {
                bmpData = workBmp.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format24bppRgb);

                int stride = bmpData.Stride;
                int w = workBmp.Width;
                int h = workBmp.Height;
                int rowBytes = w * 3;

                byte[] raw = new byte[stride * h];
                Marshal.Copy(bmpData.Scan0, raw, 0, raw.Length);

                byte[] packed = new byte[w * h * 3];

                for (int y = 0; y < h; y++)
                {
                    Buffer.BlockCopy(raw, y * stride, packed, y * rowBytes, rowBytes);
                }

                return packed;
            }
            finally
            {
                if (bmpData != null)
                    workBmp.UnlockBits(bmpData);

                if (needDispose)
                    workBmp.Dispose();
            }
        }

        private int[,] ReadTable(BinaryReader br)
        {
            int h = br.ReadInt32();
            int w = br.ReadInt32();

            if (h <= 0 || w <= 0)
                throw new Exception($"Invalid table size: {h} x {w}");

            int[,] table = new int[h, w];

            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    table[y, x] = br.ReadInt32();
                }
            }

            return table;
        }

        public ClusteringResult RunClustering(int method, int k, string exePath)
        {
            CheckImagesReady();

            if (method < 0 || method > 2)
                throw new ArgumentException($"Invalid method={method}, must be 0/1/2");

            if (k <= 0)
                throw new ArgumentException($"Invalid k={k}");

            if (string.IsNullOrWhiteSpace(exePath))
                throw new ArgumentException("exePath is null or empty.");

            if (!File.Exists(exePath))
                throw new FileNotFoundException("clustering_bridge.exe not found.", exePath);

            int width = bmpR[0].Width;
            int height = bmpR[0].Height;
            int oneImageBytes = width * height * 3;
            int expectedPayloadBytes = oneImageBytes * 21;

            ProcessStartInfo psi = new ProcessStartInfo
            {
                FileName = exePath,
                WorkingDirectory = Path.GetDirectoryName(exePath),
                UseShellExecute = false,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };

            using (Process p = new Process())
            {
                p.StartInfo = psi;
                p.Start();

                int actualPayloadBytes = 0;

                using (BinaryWriter bw = new BinaryWriter(p.StandardInput.BaseStream))
                {
                    bw.Write(new byte[] { (byte)'C', (byte)'L', (byte)'S', (byte)'T' });
                    bw.Write(1);
                    bw.Write(method);
                    bw.Write(width);
                    bw.Write(height);
                    bw.Write(k);
                    bw.Write(21);
                    bw.Write(0);

                    WriteBitmapGroup(bw, bmpR, "R", oneImageBytes, ref actualPayloadBytes);
                    WriteBitmapGroup(bw, bmpG, "G", oneImageBytes, ref actualPayloadBytes);
                    WriteBitmapGroup(bw, bmpB, "B", oneImageBytes, ref actualPayloadBytes);

                    bw.Flush();
                    p.StandardInput.Close();

                    if (actualPayloadBytes != expectedPayloadBytes)
                    {
                        throw new Exception(
                            $"Payload bytes mismatch before EXE run. " +
                            $"expected={expectedPayloadBytes}, actual={actualPayloadBytes}, " +
                            $"width={width}, height={height}, oneImageBytes={oneImageBytes}");
                    }
                }

                ClusteringResult result = new ClusteringResult();

                using (BinaryReader br = new BinaryReader(p.StandardOutput.BaseStream))
                {
                    string magic = new string(br.ReadChars(4));
                    int version = br.ReadInt32();
                    int tableCount = br.ReadInt32();

                    if (magic != "RSLT")
                        throw new Exception($"Invalid output magic: {magic}");

                    if (version != 1)
                        throw new Exception($"Invalid output version: {version}");

                    if (tableCount != 6)
                        throw new Exception($"Invalid table count: {tableCount}");

                    result.R_Index = ReadTable(br);
                    result.G_Index = ReadTable(br);
                    result.B_Index = ReadTable(br);

                    result.R_Rule = ReadTable(br);
                    result.G_Rule = ReadTable(br);
                    result.B_Rule = ReadTable(br);
                }

                if (!p.WaitForExit(300000))
                {
                    try { p.Kill(); } catch { }
                    throw new Exception("clustering_bridge.exe timeout (>300 sec)");
                }

                string err = p.StandardError.ReadToEnd();

                if (p.ExitCode != 0)
                {
                    throw new Exception(
                        $"clustering_bridge.exe failed.\r\n" +
                        $"ExitCode={p.ExitCode}\r\n" +
                        $"Width={width}, Height={height}, K={k}, Method={method}\r\n" +
                        $"ExpectedPayload={expectedPayloadBytes}, ActualPayload={actualPayloadBytes}\r\n" +
                        $"stderr:\r\n{err}");
                }

                return result;
            }
        }

        private void WriteBitmapGroup(
            BinaryWriter bw,
            Bitmap[] group,
            string groupName,
            int expectedOneImageBytes,
            ref int totalBytes)
        {
            for (int i = 0; i < 7; i++)
            {
                if (group[i] == null)
                    throw new Exception($"{groupName}[{i}] is null before write.");

                byte[] data = BitmapToBGR(group[i]);

                if (data == null)
                    throw new Exception($"{groupName}[{i}] BitmapToBGR returned null.");

                if (data.Length != expectedOneImageBytes)
                {
                    throw new Exception(
                        $"{groupName}[{i}] byte size mismatch. " +
                        $"expected={expectedOneImageBytes}, actual={data.Length}, " +
                        $"width={group[i].Width}, height={group[i].Height}, pixelFormat={group[i].PixelFormat}");
                }

                bw.Write(data);
                totalBytes += data.Length;
            }
        }

        // ===================== Package / Compress =====================

        public PackageResult PackageClusteringTables(
            ClusteringResult result,
            int blockHeight,
            int blockWidth,
            int lutBits,
            int expectedHeight,
            string outputRoot)
        {
            CdmcBinConfig config = BuildDefaultConfig(blockHeight, blockWidth, lutBits);
            return PackageClusteringTables(result, blockHeight, blockWidth, lutBits, expectedHeight, outputRoot, config);
        }

        public PackageResult PackageClusteringTables(
            ClusteringResult result,
            int blockHeight,
            int blockWidth,
            int lutBits,
            int expectedHeight,
            string outputRoot,
            CdmcBinConfig config)
        {
            ValidateClusteringResult(result);

            if (blockHeight <= 0) throw new ArgumentException("blockHeight must be > 0");
            if (blockWidth <= 0) throw new ArgumentException("blockWidth must be > 0");
            if (lutBits != 13 && lutBits != 14)
                throw new ArgumentException("lutBits 目前僅支援 13 或 14，請對應原 Form2 的設定。");

            if (string.IsNullOrWhiteSpace(outputRoot))
                throw new ArgumentException("outputRoot is empty.");

            if (config == null)
                throw new ArgumentNullException(nameof(config));

            config.LutBits = lutBits;

            Directory.CreateDirectory(outputRoot);

            string bigOutDir = Path.Combine(outputRoot, "Output");
            string ruleOutDir = Path.Combine(outputRoot, "lut2_output");
            string regOutDir = Path.Combine(outputRoot, "reg_output");
            string newBinOutDir = Path.Combine(outputRoot, "bin_output");

            Directory.CreateDirectory(bigOutDir);
            Directory.CreateDirectory(ruleOutDir);
            Directory.CreateDirectory(regOutDir);
            Directory.CreateDirectory(newBinOutDir);

            List<string> mergedCsvLines = CompressRgbIndexTables(
                result.R_Index,
                result.G_Index,
                result.B_Index,
                blockHeight,
                blockWidth,
                expectedHeight);

            List<string> allPackets = BuildPacketsFromMergedLines(mergedCsvLines, lutBits);

            string bigCsvPath = Path.Combine(bigOutDir, "ALL_Bigtable.csv");
            string lut1HexPath = Path.Combine(bigOutDir, "LUT1.txt");
            string lut1BinPath = Path.Combine(bigOutDir, "packets_output_binary.bin");

            File.WriteAllLines(bigCsvPath, mergedCsvLines, Encoding.UTF8);
            File.WriteAllLines(lut1HexPath, allPackets, Encoding.UTF8);

            byte[] lut1Bytes = ConvertHexPacketsToBytes(allPackets);
            File.WriteAllBytes(lut1BinPath, lut1Bytes);

            string rRuleCsvPath = Path.Combine(ruleOutDir, "R_hex_output.csv");
            string gRuleCsvPath = Path.Combine(ruleOutDir, "G_hex_output.csv");
            string bRuleCsvPath = Path.Combine(ruleOutDir, "B_hex_output.csv");

            string rRuleTxtPath = Path.Combine(ruleOutDir, "R_hex_output.txt");
            string gRuleTxtPath = Path.Combine(ruleOutDir, "G_hex_output.txt");
            string bRuleTxtPath = Path.Combine(ruleOutDir, "B_hex_output.txt");

            WriteRuleHexFiles(result.R_Rule, rRuleCsvPath, rRuleTxtPath);
            WriteRuleHexFiles(result.G_Rule, gRuleCsvPath, gRuleTxtPath);
            WriteRuleHexFiles(result.B_Rule, bRuleCsvPath, bRuleTxtPath);

            PrepareRuntimeConfig(config, mergedCsvLines.Count, allPackets.Count);

            Dictionary<string, ChannelPackResult> channelData = BuildNineChannelPackResults(result, config);
            List<RegField> regFields = BuildRegFields(config, channelData);
            int regSectionBytes = config != null && config.RegSectionBytes > 0 ? config.RegSectionBytes : 320;
            if (regSectionBytes != 320)
                regSectionBytes = 320;

            byte[] regPayloadBytes = BuildRegPayloadSpiByteLayout(config, channelData, regSectionBytes);
            byte[] regHeaderBlock = BuildRegisterHeaderBlock(regPayloadBytes, lut1Bytes.Length, config.LutBits);
            byte[] lut2Bytes = BuildLut2Binary(result, config.LutBits);
            byte[] combinedBytes = BuildFullBin(regHeaderBlock, lut2Bytes, lut1Bytes);

            string regCsvPath = Path.Combine(regOutDir, "CDMC_Reg_Table.csv");
            string regByteCsvPath = Path.Combine(regOutDir, "CDMC_Reg_Byte_Map.csv");
            string regBinPath = Path.Combine(regOutDir, "CDMC_Reg.bin");
            string regHeaderBlockPath = Path.Combine(regOutDir, "CDMC_Reg_Header_Block.bin");
            string lut2BinPath = Path.Combine(newBinOutDir, "LUT2.bin");
            string combinedBinPath = Path.Combine(newBinOutDir, "CDMC_Full_Bin_Format.bin");

            WriteRegCsv(regFields, regCsvPath);
            WriteRegByteMapCsv(regPayloadBytes, regByteCsvPath);
            File.WriteAllBytes(regBinPath, regPayloadBytes);
            File.WriteAllBytes(regHeaderBlockPath, regHeaderBlock);
            File.WriteAllBytes(lut2BinPath, lut2Bytes);
            File.WriteAllBytes(combinedBinPath, combinedBytes);

            return new PackageResult
            {
                OutputRoot = outputRoot,
                BigTableCsvPath = bigCsvPath,
                Lut1HexPath = lut1HexPath,
                Lut1BinaryPath = lut1BinPath,

                RRuleHexCsvPath = rRuleCsvPath,
                GRuleHexCsvPath = gRuleCsvPath,
                BRuleHexCsvPath = bRuleCsvPath,

                RRuleHexTxtPath = rRuleTxtPath,
                GRuleHexTxtPath = gRuleTxtPath,
                BRuleHexTxtPath = bRuleTxtPath,

                RegCsvPath = regCsvPath,
                RegBinaryPath = regBinPath,
                Lut2BinaryPath = lut2BinPath,
                CombinedBinPath = combinedBinPath,

                PacketCount = allPackets.Count,
                BigTableCompressedLineCount = mergedCsvLines.Count,
                RRuleCount = result.R_Rule.GetLength(0),
                GRuleCount = result.G_Rule.GetLength(0),
                BRuleCount = result.B_Rule.GetLength(0),
                RegByteCount = regPayloadBytes.Length,
                Lut2ByteCount = lut2Bytes.Length,
                CombinedBinByteCount = combinedBytes.Length
            };
        }

        private CdmcBinConfig BuildDefaultConfig(int blockHeight, int blockWidth, int lutBits)
        {
            return new CdmcBinConfig
            {
                DmcEnable = 1,
                HSize = blockWidth,
                VSize = blockHeight,
                LutBits = lutBits,
                LevelB = 0,
                Level1 = 32,
                Level2 = 64,
                Level3 = 96,
                Level4 = 128,
                Level5 = 192,
                Level6 = 224,
                Level7 = 255,
                LevelW = 255
            };
        }

        private void PrepareRuntimeConfig(CdmcBinConfig config, int compressedHeight, int totalPacketCount)
        {
            if (config.VActive <= 0)
                config.VActive = compressedHeight;

            if (config.PacketNum <= 0)
            {
                config.PacketNum = compressedHeight > 0
                    ? (int)Math.Ceiling((double)totalPacketCount / compressedHeight)
                    : totalPacketCount;
            }

            if (config.TransNum <= 0)
                config.TransNum = config.PacketNum;
        }

        private void ValidateClusteringResult(ClusteringResult result)
        {
            if (result == null)
                throw new ArgumentNullException(nameof(result));

            if (result.R_Index == null || result.G_Index == null || result.B_Index == null)
                throw new Exception("Index table is null.");

            if (result.R_Rule == null || result.G_Rule == null || result.B_Rule == null)
                throw new Exception("Rule table is null.");

            int h = result.R_Index.GetLength(0);
            int w = result.R_Index.GetLength(1);

            if (result.G_Index.GetLength(0) != h || result.G_Index.GetLength(1) != w ||
                result.B_Index.GetLength(0) != h || result.B_Index.GetLength(1) != w)
            {
                throw new Exception("R/G/B Index 尺寸不一致。");
            }

            if (result.R_Rule.GetLength(1) != 21 ||
                result.G_Rule.GetLength(1) != 21 ||
                result.B_Rule.GetLength(1) != 21)
            {
                throw new Exception("R/G/B Rule Table 欄數必須為 21。");
            }
        }

        private List<string> CompressRgbIndexTables(
            int[,] rIndex,
            int[,] gIndex,
            int[,] bIndex,
            int blockHeight,
            int blockWidth,
            int expectedHeight)
        {
            int rowCount = rIndex.GetLength(0);
            int colCount = rIndex.GetLength(1);

            if (gIndex.GetLength(0) != rowCount || gIndex.GetLength(1) != colCount ||
                bIndex.GetLength(0) != rowCount || bIndex.GetLength(1) != colCount)
            {
                throw new Exception("R/G/B Index table size mismatch.");
            }

            var mergedCsvLines = new List<string>();

            for (int i = 0; i < rowCount; i += blockHeight)
            {
                var merged = new List<string>();

                for (int j = 0; j < colCount; j++)
                {
                    if (j % blockWidth == 0)
                    {
                        merged.Add(rIndex[i, j].ToString());
                        merged.Add(gIndex[i, j].ToString());
                        merged.Add(bIndex[i, j].ToString());
                    }
                }

                if (blockWidth > 1 && colCount > 0)
                {
                    merged.Add(rIndex[i, colCount - 1].ToString());
                    merged.Add(gIndex[i, colCount - 1].ToString());
                    merged.Add(bIndex[i, colCount - 1].ToString());
                }

                mergedCsvLines.Add(string.Join(",", merged));
            }

            if (blockHeight > 1 && expectedHeight > 0 && mergedCsvLines.Count > 0)
            {
                int remainder = rowCount % blockHeight;

                if (remainder == 0 && rowCount > 0)
                {
                    var merged = new List<string>();
                    int lastRow = rowCount - 1;

                    for (int j = 0; j < colCount; j++)
                    {
                        if (j % blockWidth == 0)
                        {
                            merged.Add(rIndex[lastRow, j].ToString());
                            merged.Add(gIndex[lastRow, j].ToString());
                            merged.Add(bIndex[lastRow, j].ToString());
                        }
                    }

                    if (blockWidth > 1 && colCount > 0)
                    {
                        merged.Add(rIndex[lastRow, colCount - 1].ToString());
                        merged.Add(gIndex[lastRow, colCount - 1].ToString());
                        merged.Add(bIndex[lastRow, colCount - 1].ToString());
                    }

                    mergedCsvLines.Add(string.Join(",", merged));
                }

                int tokenCount = mergedCsvLines[0].Split(',').Length;
                string zeroLine = string.Join(",", Enumerable.Repeat("0", tokenCount));

                while (mergedCsvLines.Count < expectedHeight)
                {
                    mergedCsvLines.Add(zeroLine);
                }
            }

            return mergedCsvLines;
        }

        private List<string> BuildPacketsFromMergedLines(List<string> mergedCsvLines, int lutBits)
        {
            var allPackets = new List<string>();

            foreach (string line in mergedCsvLines)
            {
                string[] tokens = line.Split(',');
                ProcessLine(tokens, allPackets, lutBits);
            }

            return allPackets;
        }

        private void ProcessLine(string[] tokensRaw, ICollection<string> allPackets, int lutBits)
        {
            var tokens = tokensRaw.Select(int.Parse).ToList();

            int valuesPerD = 12;
            int dBits = valuesPerD * lutBits;
            int dCount = tokens.Count / valuesPerD;

            if (dCount <= 0)
                return;

            var dList = new List<string>(dCount);

            for (int idx = 0; idx < dCount * valuesPerD; idx += valuesPerD)
            {
                var chunkBits = tokens.Skip(idx).Take(valuesPerD)
                    .Select(v => Convert.ToString(v, 2).PadLeft(lutBits, '0'));
                dList.Add(string.Concat(chunkBits));
            }

            if (lutBits == 13)
            {
                int cycleNum = 512 * 4 / dBits;
                int fullCycle = dCount / cycleNum;
                int remain = dCount - cycleNum * fullCycle;

                for (int grp = 0; grp < fullCycle; grp++)
                {
                    string bitstream = string.Concat(dList.Skip(grp * cycleNum).Take(cycleNum)).PadRight(2048, '0');
                    AppendHexPackets(bitstream, allPackets);
                }

                if (remain > 0)
                {
                    string restBits = string.Concat(dList.Skip(fullCycle * cycleNum));
                    int needPkt = (int)Math.Ceiling(restBits.Length / 512.0);
                    restBits = restBits.PadRight(needPkt * 512, '0');
                    AppendHexPackets(restBits, allPackets);
                }
            }
            else if (lutBits == 14)
            {
                int perPkt = 3;
                int fullPkt = dCount / perPkt;

                int i = 0;
                for (; i < fullPkt * perPkt; i += perPkt)
                {
                    string pkt512 = string.Concat(dList.Skip(i).Take(perPkt)).PadRight(512, '0');
                    AppendHexPackets(pkt512, allPackets);
                }

                int remain = dCount - i;
                if (remain > 0)
                {
                    string pkt512 = string.Concat(dList.Skip(i).Take(remain)).PadRight(512, '0');
                    AppendHexPackets(pkt512, allPackets);
                }
            }
            else
            {
                throw new NotSupportedException($"Unsupported LUT bits: {lutBits}");
            }
        }

        private static void AppendHexPackets(string bits, ICollection<string> outList)
        {
            int bl = bits.Length;
            for (int offset = 0; offset < bl; offset += 512)
            {
                string slice = bits.Substring(offset, 512);
                var sb = new StringBuilder();

                for (int b = 0; b < 512; b += 4)
                {
                    sb.AppendFormat("{0:X1}", Convert.ToByte(slice.Substring(b, 4), 2));
                    if ((b + 4) % 8 == 0 && b < 512 - 4) sb.Append('\t');
                }

                outList.Add(sb.ToString());
            }
        }

        private static byte[] ConvertHexPacketsToBytes(IEnumerable<string> hexPackets)
        {
            if (hexPackets == null)
                throw new ArgumentNullException(nameof(hexPackets));

            List<byte> bytes = new List<byte>();

            foreach (string packet in hexPackets)
            {
                if (string.IsNullOrWhiteSpace(packet))
                    continue;

                string hex = packet
                    .Replace("\t", "")
                    .Replace(" ", "")
                    .Replace("\r", "")
                    .Replace("\n", "")
                    .Trim();

                if (hex.Length == 0)
                    continue;

                if (hex.Length % 2 != 0)
                    throw new Exception($"HEX 長度不是偶數，無法轉 byte。Length={hex.Length}");

                for (int i = 0; i < hex.Length; i += 2)
                {
                    string byteHex = hex.Substring(i, 2);
                    byte value = Convert.ToByte(byteHex, 16);
                    bytes.Add(value);
                }
            }

            return bytes.ToArray();
        }

        private void WriteRuleHexFiles(int[,] ruleTable, string csvPath, string txtPath)
        {
            var lines = ConvertRuleTableToHexLines(ruleTable);
            File.WriteAllLines(csvPath, lines, Encoding.UTF8);
            File.WriteAllLines(txtPath, lines, Encoding.UTF8);
        }

        private List<string> ConvertRuleTableToHexLines(int[,] table)
        {
            int rows = table.GetLength(0);
            int cols = table.GetLength(1);

            var lines = new List<string>(rows);

            for (int r = 0; r < rows; r++)
            {
                var hex = new string[cols];
                for (int c = 0; c < cols; c++)
                {
                    int v = table[r, c];
                    hex[c] = v.ToString("X2");
                }
                lines.Add(string.Join("\t", hex));
            }

            return lines;
        }

        // ===================== New Bin / Reg =====================

        private Dictionary<string, ChannelPackResult> BuildNineChannelPackResults(ClusteringResult result, CdmcBinConfig config)
        {
            int[] levels = GetSevenLevels(config);

            return new Dictionary<string, ChannelPackResult>(StringComparer.OrdinalIgnoreCase)
            {
                { "rr", ComputeChannelPackResult(result.R_Rule, 0,  levels, "rr") },
                { "rg", ComputeChannelPackResult(result.R_Rule, 7,  levels, "rg") },
                { "rb", ComputeChannelPackResult(result.R_Rule, 14, levels, "rb") },

                { "gr", ComputeChannelPackResult(result.G_Rule, 0,  levels, "gr") },
                { "gg", ComputeChannelPackResult(result.G_Rule, 7,  levels, "gg") },
                { "gb", ComputeChannelPackResult(result.G_Rule, 14, levels, "gb") },

                { "br", ComputeChannelPackResult(result.B_Rule, 0,  levels, "br") },
                { "bg", ComputeChannelPackResult(result.B_Rule, 7,  levels, "bg") },
                { "bb", ComputeChannelPackResult(result.B_Rule, 14, levels, "bb") }
            };
        }

        private int[] GetSevenLevels(CdmcBinConfig config)
        {
            return new[]
            {
                config.Level1, config.Level2, config.Level3,
                config.Level4, config.Level5, config.Level6, config.Level7
            };
        }

        private ChannelPackResult ComputeChannelPackResult(int[,] sourceTable, int startCol, int[] levels, string key)
        {
            int rows = sourceTable.GetLength(0);
            int cols = 7;

            int[] mag = new int[cols];
            int[] offset = new int[cols];
            byte[,] outTable = new byte[rows, cols];

            for (int c = 0; c < cols; c++)
            {
                double[] working = new double[rows];
                double offsetTemp = double.MaxValue;

                for (int r = 0; r < rows; r++)
                {
                    double v = (sourceTable[r, startCol + c] - levels[c]) * 4.0;
                    working[r] = v;
                    if (v < offsetTemp)
                        offsetTemp = v;
                }

                if (offsetTemp > 511) offsetTemp = 511;
                if (offsetTemp < -511) offsetTemp = -511;

                double tableMax = double.MinValue;
                for (int r = 0; r < rows; r++)
                {
                    working[r] = working[r] - offsetTemp;
                    if (working[r] < 0)
                        working[r] = 0;
                    if (working[r] > tableMax)
                        tableMax = working[r];
                }

                int offsetEncoded = (int)Math.Round(offsetTemp * 4.0, MidpointRounding.AwayFromZero);
                if (offsetEncoded < 0)
                    offsetEncoded += 4096;

                if (offsetEncoded < 0) offsetEncoded = 0;
                if (offsetEncoded > 4095) offsetEncoded = 4095;

                int magBits = tableMax <= 0
                    ? 0
                    : (int)Math.Ceiling(Math.Log(tableMax + 1.0, 2.0));

                double magScale = Math.Pow(2.0, 8 - magBits);

                for (int r = 0; r < rows; r++)
                {
                    int q = (int)Math.Ceiling(magScale * working[r]);
                    if (q < 0) q = 0;
                    if (q > 255) q = 255;
                    outTable[r, c] = (byte)q;
                }

                int magEncoded = 10 - magBits;
                if (magEncoded < 0) magEncoded = 0;
                if (magEncoded > 7) magEncoded = 7;

                offset[c] = offsetEncoded;
                mag[c] = magEncoded;
            }

            return new ChannelPackResult
            {
                ChannelKey = key,
                Mag = mag,
                Offset = offset,
                Lut2Table = outTable
            };
        }

        private List<RegField> BuildRegFields(CdmcBinConfig config, Dictionary<string, ChannelPackResult> channelData)
        {
            List<RegField> fields = new List<RegField>();

            fields.Add(AddField("CDMC_en", 1, config.DmcEnable, "config"));
            fields.Add(AddField("CDMC_hsize", 2, SsizeConvert(config.HSize), "config"));
            fields.Add(AddField("CDMC_vsize", 2, SsizeConvert(config.VSize), "config"));
            fields.Add(AddField("CDMC_index_bit_sel", 3, config.LutBits - 8, "config"));

            fields.Add(AddField("CDMC_level_b", 12, ScaleLevel(config.LevelB), "config"));
            fields.Add(AddField("CDMC_level_1", 12, ScaleLevel(config.Level1), "config"));
            fields.Add(AddField("CDMC_level_2", 12, ScaleLevel(config.Level2), "config"));
            fields.Add(AddField("CDMC_level_3", 12, ScaleLevel(config.Level3), "config"));
            fields.Add(AddField("CDMC_level_4", 12, ScaleLevel(config.Level4), "config"));
            fields.Add(AddField("CDMC_level_5", 12, ScaleLevel(config.Level5), "config"));
            fields.Add(AddField("CDMC_level_6", 12, ScaleLevel(config.Level6), "config"));
            fields.Add(AddField("CDMC_level_7", 12, ScaleLevel(config.Level7), "config"));
            fields.Add(AddField("CDMC_level_w", 12, ScaleLevel(config.LevelW), "config"));

            int[] coef = BuildCoef(config);
            fields.Add(AddField("CDMC_coef_b1", 18, coef[0], "config"));
            fields.Add(AddField("CDMC_coef_12", 18, coef[1], "config"));
            fields.Add(AddField("CDMC_coef_23", 18, coef[2], "config"));
            fields.Add(AddField("CDMC_coef_34", 18, coef[3], "config"));
            fields.Add(AddField("CDMC_coef_45", 18, coef[4], "config"));
            fields.Add(AddField("CDMC_coef_56", 18, coef[5], "config"));
            fields.Add(AddField("CDMC_coef_67", 18, coef[6], "config"));
            fields.Add(AddField("CDMC_coef_7w", 18, coef[7], "config"));

            AppendOffsetFields(fields, "rr", channelData["rr"]);
            AppendOffsetFields(fields, "rg", channelData["rg"]);
            AppendOffsetFields(fields, "rb", channelData["rb"]);
            AppendOffsetFields(fields, "gr", channelData["gr"]);
            AppendOffsetFields(fields, "gg", channelData["gg"]);
            AppendOffsetFields(fields, "gb", channelData["gb"]);
            AppendOffsetFields(fields, "br", channelData["br"]);
            AppendOffsetFields(fields, "bg", channelData["bg"]);
            AppendOffsetFields(fields, "bb", channelData["bb"]);

            AppendMagFields(fields, "rr", channelData["rr"]);
            AppendMagFields(fields, "rg", channelData["rg"]);
            AppendMagFields(fields, "rb", channelData["rb"]);
            AppendMagFields(fields, "gr", channelData["gr"]);
            AppendMagFields(fields, "gg", channelData["gg"]);
            AppendMagFields(fields, "gb", channelData["gb"]);
            AppendMagFields(fields, "br", channelData["br"]);
            AppendMagFields(fields, "bg", channelData["bg"]);
            AppendMagFields(fields, "bb", channelData["bb"]);

            fields.Add(AddField("v_active", 12, config.VActive, "runtime"));
            fields.Add(AddField("top_CDMC_packet_num", 9, config.PacketNum, "runtime"));
            fields.Add(AddField("top_trans_num", 9, config.TransNum, "runtime"));

            return fields;
        }

        private RegField AddField(string name, int bitWidth, int value, string source)
        {
            int maxValue = bitWidth >= 31 ? int.MaxValue : ((1 << bitWidth) - 1);
            if (value < 0 || value > maxValue)
                throw new Exception($"Reg {name} value out of range. width={bitWidth}, value={value}");

            return new RegField
            {
                Name = name,
                BitWidth = bitWidth,
                Value = value,
                Source = source
            };
        }

        private void AppendOffsetFields(List<RegField> fields, string prefix, ChannelPackResult pack)
        {
            for (int i = 0; i < 7; i++)
            {
                fields.Add(AddField($"CDMC_{prefix}_offset_{i + 1}", 12, pack.Offset[i], $"rule:{prefix}"));
            }
        }

        private void AppendMagFields(List<RegField> fields, string prefix, ChannelPackResult pack)
        {
            for (int i = 0; i < 7; i++)
            {
                fields.Add(AddField($"CDMC_{prefix}_mag_{i + 1}", 3, pack.Mag[i], $"rule:{prefix}"));
            }
        }

        private int[] BuildCoef(CdmcBinConfig config)
        {
            int[] levels = new[]
            {
                config.LevelB, config.Level1, config.Level2, config.Level3,
                config.Level4, config.Level5, config.Level6, config.Level7, config.LevelW
            };

            int[] coef = new int[8];
            for (int i = 0; i < 8; i++)
            {
                int delta = levels[i + 1] - levels[i];
                coef[i] = delta == 0
                    ? 0
                    : (int)Math.Round(262144.0 / (delta * 4.0), MidpointRounding.AwayFromZero);
            }
            return coef;
        }

        private int ScaleLevel(int level8Bit)
        {
            int v = level8Bit << 4;
            if (v < 0) v = 0;
            if (v > 4095) v = 4095;
            return v;
        }

        private int SsizeConvert(int size)
        {
            switch (size)
            {
                case 1: return 0;
                case 2: return 1;
                case 4: return 2;
                default:
                    throw new Exception($"Unsupported size code: {size}. Only 1/2/4 are supported.");
            }
        }

        private byte[] BuildRegPayloadSpiByteLayout(
            CdmcBinConfig config,
            Dictionary<string, ChannelPackResult> channelData,
            int fixedByteCount)
        {
            if (fixedByteCount <= 0)
                fixedByteCount = 320;

            byte[] p = new byte[fixedByteCount];
            Dictionary<string, int> valueMap = BuildRegValueMap(config, channelData);

            SetMappedBits(p, 0x00, 7, "CDMC_index_bit_sel", 2, 0, valueMap);
            SetMappedBits(p, 0x00, 4, "CDMC_hsize", 1, 0, valueMap);
            SetMappedBits(p, 0x00, 2, "CDMC_vsize", 1, 0, valueMap);
            SetMappedBits(p, 0x00, 0, "CDMC_en", 0, 0, valueMap);
            SetMappedBits(p, 0x01, 7, "CDMC_level_1", 11, 8, valueMap);
            SetMappedBits(p, 0x01, 3, "CDMC_level_b", 11, 8, valueMap);
            SetMappedBits(p, 0x02, 7, "CDMC_level_b", 7, 0, valueMap);
            SetMappedBits(p, 0x03, 7, "CDMC_level_1", 7, 0, valueMap);
            SetMappedBits(p, 0x04, 7, "CDMC_level_3", 11, 8, valueMap);
            SetMappedBits(p, 0x04, 3, "CDMC_level_2", 11, 8, valueMap);
            SetMappedBits(p, 0x05, 7, "CDMC_level_2", 7, 0, valueMap);
            SetMappedBits(p, 0x06, 7, "CDMC_level_3", 7, 0, valueMap);
            SetMappedBits(p, 0x07, 7, "CDMC_level_5", 11, 8, valueMap);
            SetMappedBits(p, 0x07, 3, "CDMC_level_4", 11, 8, valueMap);
            SetMappedBits(p, 0x08, 7, "CDMC_level_4", 7, 0, valueMap);
            SetMappedBits(p, 0x09, 7, "CDMC_level_5", 7, 0, valueMap);
            SetMappedBits(p, 0x0A, 7, "CDMC_level_7", 11, 8, valueMap);
            SetMappedBits(p, 0x0A, 3, "CDMC_level_6", 11, 8, valueMap);
            SetMappedBits(p, 0x0B, 7, "CDMC_level_6", 7, 0, valueMap);
            SetMappedBits(p, 0x0C, 7, "CDMC_level_7", 7, 0, valueMap);
            SetMappedBits(p, 0x0D, 7, "CDMC_coef_12", 17, 16, valueMap);
            SetMappedBits(p, 0x0D, 5, "CDMC_coef_b1", 17, 16, valueMap);
            SetMappedBits(p, 0x0D, 3, "CDMC_level_w", 11, 8, valueMap);
            SetMappedBits(p, 0x0E, 7, "CDMC_level_w", 7, 0, valueMap);
            SetMappedBits(p, 0x0F, 7, "CDMC_coef_b1", 15, 8, valueMap);
            SetMappedBits(p, 0x10, 7, "CDMC_coef_b1", 7, 0, valueMap);
            SetMappedBits(p, 0x11, 7, "CDMC_coef_12", 15, 8, valueMap);
            SetMappedBits(p, 0x12, 7, "CDMC_coef_12", 7, 0, valueMap);
            SetMappedBits(p, 0x13, 7, "CDMC_coef_56", 17, 16, valueMap);
            SetMappedBits(p, 0x13, 5, "CDMC_coef_45", 17, 16, valueMap);
            SetMappedBits(p, 0x13, 3, "CDMC_coef_34", 17, 16, valueMap);
            SetMappedBits(p, 0x13, 1, "CDMC_coef_23", 17, 16, valueMap);
            SetMappedBits(p, 0x14, 7, "CDMC_coef_23", 15, 8, valueMap);
            SetMappedBits(p, 0x15, 7, "CDMC_coef_23", 7, 0, valueMap);
            SetMappedBits(p, 0x16, 7, "CDMC_coef_34", 15, 8, valueMap);
            SetMappedBits(p, 0x17, 7, "CDMC_coef_34", 7, 0, valueMap);
            SetMappedBits(p, 0x18, 7, "CDMC_coef_45", 15, 8, valueMap);
            SetMappedBits(p, 0x19, 7, "CDMC_coef_45", 7, 0, valueMap);
            SetMappedBits(p, 0x1A, 7, "CDMC_coef_56", 15, 8, valueMap);
            SetMappedBits(p, 0x1B, 7, "CDMC_coef_56", 7, 0, valueMap);
            SetMappedBits(p, 0x1C, 7, "CDMC_rr_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x1C, 3, "CDMC_coef_7w", 17, 16, valueMap);
            SetMappedBits(p, 0x1C, 1, "CDMC_coef_67", 17, 16, valueMap);
            SetMappedBits(p, 0x1D, 7, "CDMC_coef_67", 15, 8, valueMap);
            SetMappedBits(p, 0x1E, 7, "CDMC_coef_67", 7, 0, valueMap);
            SetMappedBits(p, 0x1F, 7, "CDMC_coef_7w", 15, 8, valueMap);
            SetMappedBits(p, 0x20, 7, "CDMC_coef_7w", 7, 0, valueMap);
            SetMappedBits(p, 0x21, 7, "CDMC_rr_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x22, 7, "CDMC_rr_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x22, 3, "CDMC_rr_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x23, 7, "CDMC_rr_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x24, 7, "CDMC_rr_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x25, 7, "CDMC_rr_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x25, 3, "CDMC_rr_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x26, 7, "CDMC_rr_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x27, 7, "CDMC_rr_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x28, 7, "CDMC_rr_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x28, 3, "CDMC_rr_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x29, 7, "CDMC_rr_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x2A, 7, "CDMC_rr_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x2B, 7, "CDMC_rg_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x2B, 3, "CDMC_rg_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x2C, 7, "CDMC_rg_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x2D, 7, "CDMC_rg_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x2E, 7, "CDMC_rg_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x2E, 3, "CDMC_rg_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x2F, 7, "CDMC_rg_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x30, 7, "CDMC_rg_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x31, 7, "CDMC_rg_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x31, 3, "CDMC_rg_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x32, 7, "CDMC_rg_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x33, 7, "CDMC_rg_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x34, 7, "CDMC_rb_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x34, 3, "CDMC_rg_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x35, 7, "CDMC_rg_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x36, 7, "CDMC_rb_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x37, 7, "CDMC_rb_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x37, 3, "CDMC_rb_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x38, 7, "CDMC_rb_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x39, 7, "CDMC_rb_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x3A, 7, "CDMC_rb_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x3A, 3, "CDMC_rb_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x3B, 7, "CDMC_rb_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x3C, 7, "CDMC_rb_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x3D, 7, "CDMC_rb_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x3D, 3, "CDMC_rb_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x3E, 7, "CDMC_rb_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x3F, 7, "CDMC_rb_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x40, 7, "CDMC_gr_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x40, 3, "CDMC_rr_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x41, 7, "CDMC_rr_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x42, 7, "CDMC_gr_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x43, 7, "CDMC_gr_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x43, 3, "CDMC_gr_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x44, 7, "CDMC_gr_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x45, 7, "CDMC_gr_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x46, 7, "CDMC_gr_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x46, 3, "CDMC_gr_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x47, 7, "CDMC_gr_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x48, 7, "CDMC_gr_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x49, 7, "CDMC_gg_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x49, 3, "CDMC_gr_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x4A, 7, "CDMC_gr_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x4B, 7, "CDMC_gg_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x4C, 7, "CDMC_gg_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x4C, 3, "CDMC_gg_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x4D, 7, "CDMC_gg_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x4E, 7, "CDMC_gg_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x4F, 7, "CDMC_gg_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x4F, 3, "CDMC_gg_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x50, 7, "CDMC_gg_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x51, 7, "CDMC_gg_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x52, 7, "CDMC_gg_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x52, 3, "CDMC_gg_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x53, 7, "CDMC_gg_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x54, 7, "CDMC_gg_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x55, 7, "CDMC_gb_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x55, 3, "CDMC_gb_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x56, 7, "CDMC_gb_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x57, 7, "CDMC_gb_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x58, 7, "CDMC_gb_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x58, 3, "CDMC_gb_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x59, 7, "CDMC_gb_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x5A, 7, "CDMC_gb_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x5B, 7, "CDMC_gb_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x5B, 3, "CDMC_gb_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x5C, 7, "CDMC_gb_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x5D, 7, "CDMC_gb_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x5E, 7, "CDMC_br_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x5E, 3, "CDMC_gb_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x5F, 7, "CDMC_gb_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x60, 7, "CDMC_br_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x61, 7, "CDMC_br_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x61, 3, "CDMC_br_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x62, 7, "CDMC_br_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x63, 7, "CDMC_br_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x64, 7, "CDMC_br_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x64, 3, "CDMC_br_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x65, 7, "CDMC_br_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x66, 7, "CDMC_br_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x67, 7, "CDMC_br_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x67, 3, "CDMC_br_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x68, 7, "CDMC_br_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x69, 7, "CDMC_br_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x6A, 7, "CDMC_bg_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x6A, 3, "CDMC_bg_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x6B, 7, "CDMC_bg_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x6C, 7, "CDMC_bg_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x6D, 7, "CDMC_bg_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x6D, 3, "CDMC_bg_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x6E, 7, "CDMC_bg_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x6F, 7, "CDMC_bg_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x70, 7, "CDMC_bg_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x70, 3, "CDMC_bg_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x71, 7, "CDMC_bg_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x72, 7, "CDMC_bg_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x73, 7, "CDMC_bb_offset_1", 11, 8, valueMap);
            SetMappedBits(p, 0x73, 3, "CDMC_bg_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x74, 7, "CDMC_bb_offset_1", 7, 0, valueMap);
            SetMappedBits(p, 0x75, 7, "CDMC_bb_offset_2", 7, 0, valueMap);
            SetMappedBits(p, 0x76, 7, "CDMC_bb_offset_3", 11, 8, valueMap);
            SetMappedBits(p, 0x76, 3, "CDMC_bb_offset_2", 11, 8, valueMap);
            SetMappedBits(p, 0x77, 7, "CDMC_bb_offset_3", 7, 0, valueMap);
            SetMappedBits(p, 0x78, 7, "CDMC_bb_offset_4", 7, 0, valueMap);
            SetMappedBits(p, 0x79, 7, "CDMC_bb_offset_5", 11, 8, valueMap);
            SetMappedBits(p, 0x79, 3, "CDMC_bb_offset_4", 11, 8, valueMap);
            SetMappedBits(p, 0x7A, 7, "CDMC_bb_offset_5", 7, 0, valueMap);
            SetMappedBits(p, 0x7B, 7, "CDMC_bb_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x7C, 7, "CDMC_bb_offset_7", 11, 8, valueMap);
            SetMappedBits(p, 0x7C, 3, "CDMC_bb_offset_6", 11, 8, valueMap);
            SetMappedBits(p, 0x7D, 7, "CDMC_bb_offset_6", 7, 0, valueMap);
            SetMappedBits(p, 0x7E, 7, "CDMC_rr_offset_7", 7, 0, valueMap);
            SetMappedBits(p, 0x7F, 5, "CDMC_rr_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x7F, 2, "CDMC_rr_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x80, 5, "CDMC_rr_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x80, 2, "CDMC_rr_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x81, 5, "CDMC_rr_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x81, 2, "CDMC_rr_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x82, 5, "CDMC_rr_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x82, 2, "CDMC_rg_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x83, 5, "CDMC_rg_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x83, 2, "CDMC_rg_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x84, 5, "CDMC_rg_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x84, 2, "CDMC_rg_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x85, 5, "CDMC_rg_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x85, 2, "CDMC_rg_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x86, 5, "CDMC_rb_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x86, 2, "CDMC_rb_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x87, 5, "CDMC_rb_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x87, 2, "CDMC_rb_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x88, 5, "CDMC_rb_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x88, 2, "CDMC_rb_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x89, 5, "CDMC_gr_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x89, 2, "CDMC_rb_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x8A, 5, "CDMC_gr_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x8A, 2, "CDMC_gr_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x8B, 5, "CDMC_gr_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x8B, 2, "CDMC_gr_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x8C, 5, "CDMC_gr_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x8C, 2, "CDMC_gr_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x8D, 5, "CDMC_gg_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x8D, 2, "CDMC_gg_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x8E, 5, "CDMC_gg_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x8E, 2, "CDMC_gg_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x8F, 5, "CDMC_gg_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x8F, 2, "CDMC_gg_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x90, 5, "CDMC_gb_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x90, 2, "CDMC_gg_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x91, 7, "dp_setup_frm_cap", 3, 2, valueMap);
            SetMappedBits(p, 0x91, 5, "CDMC_gb_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x91, 2, "CDMC_gb_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x92, 7, "dp_setup_frm_cap", 1, 0, valueMap);
            SetMappedBits(p, 0x92, 5, "CDMC_gb_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x92, 2, "CDMC_gb_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x93, 7, "dp_rept_frm_num", 3, 2, valueMap);
            SetMappedBits(p, 0x93, 5, "CDMC_gb_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x93, 2, "CDMC_gb_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x94, 7, "dp_rept_frm_num", 1, 0, valueMap);
            SetMappedBits(p, 0x94, 5, "CDMC_br_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x94, 2, "CDMC_br_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x95, 7, "ddr_ptr_toggle", 0, 0, valueMap);
            SetMappedBits(p, 0x95, 6, "ddr_debug_en", 0, 0, valueMap);
            SetMappedBits(p, 0x95, 5, "CDMC_br_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x95, 2, "CDMC_br_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x96, 7, "ddr_ptr_rwseq_ctrl", 0, 0, valueMap);
            SetMappedBits(p, 0x96, 6, "ddr_ptr_en", 0, 0, valueMap);
            SetMappedBits(p, 0x96, 5, "CDMC_br_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x96, 2, "CDMC_br_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x97, 7, "dp_par_load", 0, 0, valueMap);
            SetMappedBits(p, 0x97, 6, "dp_en", 0, 0, valueMap);
            SetMappedBits(p, 0x97, 5, "CDMC_br_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x97, 2, "CDMC_bg_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x98, 7, "ddr_ptr_rw_sel", 1, 0, valueMap);
            SetMappedBits(p, 0x98, 5, "CDMC_bg_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x98, 2, "CDMC_bg_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x99, 7, "dp_cursor_color", 1, 0, valueMap);
            SetMappedBits(p, 0x99, 5, "CDMC_bg_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x99, 2, "CDMC_bg_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x9A, 7, "ptr_out_sel", 1, 0, valueMap);
            SetMappedBits(p, 0x9A, 5, "CDMC_bg_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x9A, 2, "CDMC_bg_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x9B, 7, "debug_sel", 3, 2, valueMap);
            SetMappedBits(p, 0x9B, 5, "CDMC_bb_mag_1", 2, 0, valueMap);
            SetMappedBits(p, 0x9B, 2, "CDMC_bb_mag_2", 2, 0, valueMap);
            SetMappedBits(p, 0x9C, 7, "debug_sel", 1, 0, valueMap);
            SetMappedBits(p, 0x9C, 5, "CDMC_bb_mag_3", 2, 0, valueMap);
            SetMappedBits(p, 0x9C, 2, "CDMC_bb_mag_4", 2, 0, valueMap);
            SetMappedBits(p, 0x9D, 7, "CDMC_packet_num", 8, 8, valueMap);
            SetMappedBits(p, 0x9D, 6, "CDMC_trans_num", 8, 8, valueMap);
            SetMappedBits(p, 0x9D, 5, "CDMC_bb_mag_5", 2, 0, valueMap);
            SetMappedBits(p, 0x9D, 2, "CDMC_bb_mag_6", 2, 0, valueMap);
            SetMappedBits(p, 0x9E, 6, "v_active", 11, 8, valueMap);
            SetMappedBits(p, 0x9E, 2, "CDMC_bb_mag_7", 2, 0, valueMap);
            SetMappedBits(p, 0x9F, 7, "v_active", 7, 0, valueMap);
            SetMappedBits(p, 0xA0, 7, "CDMC_packet_num", 7, 0, valueMap);
            SetMappedBits(p, 0xA1, 7, "CDMC_trans_num", 7, 0, valueMap);
            SetMappedBits(p, 0xA2, 4, "dp_coor_x", 12, 8, valueMap);
            SetMappedBits(p, 0xA3, 7, "dp_coor_x", 7, 0, valueMap);
            SetMappedBits(p, 0xA4, 4, "dp_coor_y", 12, 8, valueMap);
            SetMappedBits(p, 0xA5, 7, "dp_coor_y", 7, 0, valueMap);
            SetMappedBits(p, 0xA6, 7, "ddr_ptr_rd_pos", 23, 16, valueMap);
            SetMappedBits(p, 0xA7, 7, "ddr_ptr_rd_pos", 15, 8, valueMap);
            SetMappedBits(p, 0xA8, 7, "ddr_ptr_rd_pos", 7, 0, valueMap);
            SetMappedBits(p, 0xA9, 7, "ddr_ptr_wr_pos", 23, 16, valueMap);
            SetMappedBits(p, 0xAA, 7, "ddr_ptr_wr_pos", 15, 8, valueMap);
            SetMappedBits(p, 0xAB, 7, "ddr_ptr_wr_pos", 7, 0, valueMap);
            SetMappedBits(p, 0xAC, 7, "dbg_pat_key", 15, 8, valueMap);
            SetMappedBits(p, 0xAD, 7, "dbg_pat_key", 7, 0, valueMap);

            return p;
        }

        private Dictionary<string, int> BuildRegValueMap(
            CdmcBinConfig config,
            Dictionary<string, ChannelPackResult> channelData)
        {
            Dictionary<string, int> map = BuildRegFields(config, channelData)
                .GroupBy(f => f.Name, StringComparer.OrdinalIgnoreCase)
                .ToDictionary(g => g.Key, g => g.First().Value, StringComparer.OrdinalIgnoreCase);

            map["CDMC_packet_num"] = config.PacketNum & 0x1FF;
            map["CDMC_trans_num"] = config.TransNum & 0x1FF;
            map["top_CDMC_packet_num"] = config.PacketNum & 0x1FF;
            map["top_trans_num"] = config.TransNum & 0x1FF;
            map["v_active"] = config.VActive & 0x0FFF;

            return map;
        }

        private void SetMappedBits(
            byte[] dst,
            int byteIndex,
            int destMsb,
            string fieldName,
            int srcMsb,
            int srcLsb,
            Dictionary<string, int> valueMap)
        {
            if (byteIndex < 0 || byteIndex >= dst.Length)
                throw new Exception($"CDMC IP Setting map byte index out of range. byteIndex={byteIndex}, payloadBytes={dst.Length}");

            if (destMsb < 0 || destMsb > 7)
                throw new Exception($"CDMC IP Setting map dest bit out of range. byteIndex={byteIndex}, destMsb={destMsb}");

            int width = Math.Abs(srcMsb - srcLsb) + 1;
            if (destMsb - width + 1 < 0)
                throw new Exception($"CDMC IP Setting map bit range overflow. byteIndex={byteIndex}, destMsb={destMsb}, field={fieldName}[{srcMsb}:{srcLsb}]");

            int value = 0;
            if (valueMap != null && !string.IsNullOrWhiteSpace(fieldName))
                valueMap.TryGetValue(fieldName, out value);

            for (int i = 0; i < width; i++)
            {
                int srcBit = srcMsb >= srcLsb ? srcMsb - i : srcMsb + i;
                int destBit = destMsb - i;
                int bit = (value >> srcBit) & 0x01;

                if (bit != 0)
                    dst[byteIndex] = (byte)(dst[byteIndex] | (1 << destBit));
                else
                    dst[byteIndex] = (byte)(dst[byteIndex] & ~(1 << destBit));
            }
        }

        private void Write12b(byte[] dst, int index, int value)
        {
            value &= 0x0FFF;
            dst[index + 0] = (byte)((value >> 8) & 0x0F);
            dst[index + 1] = (byte)(value & 0xFF);
        }

        private void Write18b_3bytes(byte[] dst, int index, int value)
        {
            value &= 0x3FFFF;
            dst[index + 0] = (byte)((value >> 16) & 0x03);
            dst[index + 1] = (byte)((value >> 8) & 0xFF);
            dst[index + 2] = (byte)(value & 0xFF);
        }

        private byte[] PackRegFieldsToBytes(List<RegField> fields, int fixedByteCount)
        {
            StringBuilder bitstream = new StringBuilder();
            foreach (RegField field in fields)
            {
                bitstream.Append(Convert.ToString(field.Value, 2).PadLeft(field.BitWidth, '0'));
            }

            while ((bitstream.Length % 8) != 0)
                bitstream.Append('0');

            int byteCount = bitstream.Length / 8;
            if (fixedByteCount > 0 && byteCount > fixedByteCount)
            {
                throw new Exception($"Packed reg bytes overflow. need={byteCount}, limit={fixedByteCount}");
            }

            int outBytes = fixedByteCount > 0 ? fixedByteCount : byteCount;
            byte[] bytes = new byte[outBytes];

            for (int i = 0; i < byteCount; i++)
            {
                bytes[i] = Convert.ToByte(bitstream.ToString(i * 8, 8), 2);
            }

            return bytes;
        }

        private void WriteRegCsv(List<RegField> fields, string csvPath)
        {
            List<string> lines = new List<string>();
            lines.Add("Order,Name,BitWidth,Value_Dec,Value_Hex,Value_Bin,Source");

            for (int i = 0; i < fields.Count; i++)
            {
                RegField f = fields[i];
                int hexDigits = (int)Math.Ceiling(f.BitWidth / 4.0);
                string hex = f.Value.ToString("X").PadLeft(hexDigits, '0');
                string bin = Convert.ToString(f.Value, 2).PadLeft(f.BitWidth, '0');
                lines.Add($"{i + 1},{f.Name},{f.BitWidth},{f.Value},0x{hex},{bin},{f.Source}");
            }

            File.WriteAllLines(csvPath, lines, Encoding.UTF8);
        }

        private void WriteRegByteMapCsv(byte[] bytes, string csvPath)
        {
            List<string> lines = new List<string>();
            lines.Add("Addr_Hex,Addr_Dec,Value_Hex,Value_Bin");

            for (int i = 0; i < bytes.Length; i++)
            {
                lines.Add($"0x{i:X2},{i},0x{bytes[i]:X2},{Convert.ToString(bytes[i], 2).PadLeft(8, '0')}");
            }

            File.WriteAllLines(csvPath, lines, Encoding.UTF8);
        }

        private const int FullBinHeaderBlockBytes = 0x1000;
        private const int FullBinLut2CrcOffset = 0x1000;
        private const int FullBinLut2DataOffset = 0x1002;
        private const int FullBinLut1CrcOffset = 0x100000;
        private const int FullBinLut1DataOffset = 0x100002;
        private const int FullBinPerColorLut2Rows = 16384;
        private const int FullBinPerColorLut2Cols = 21;
        private const int FullBinPerColorLut2Bytes = FullBinPerColorLut2Rows * FullBinPerColorLut2Cols;

        private byte[] BuildRegisterHeaderBlock(byte[] regPayloadBytes, int lut1LengthBytes, int lutBits)
        {
            if (regPayloadBytes == null)
                throw new ArgumentNullException(nameof(regPayloadBytes));

            if (regPayloadBytes.Length != 320)
                throw new Exception($"Reg payload size must be 320 bytes for this bin format. actual={regPayloadBytes.Length}");

            byte[] block = new byte[FullBinHeaderBlockBytes];

            block[0] = 0xAA;
            block[1] = 0x55;
            block[2] = 0x5A;
            block[3] = 0xA5;

            Buffer.BlockCopy(regPayloadBytes, 0, block, 6, regPayloadBytes.Length);

            byte[] regCrc = Cks32(block, 6, regPayloadBytes.Length);
            block[4] = regCrc[0];
            block[5] = regCrc[1];

            WriteUInt32BigEndian(block, 326, (uint)lut1LengthBytes);
            WriteUInt32BigEndian(block, 330, (uint)(FullBinPerColorLut2Bytes * 3));

            return block;
        }

        private byte[] BuildLut2Binary(ClusteringResult result, int lutBits)
        {
            int supportedMaxRows = 1 << lutBits;
            if (supportedMaxRows > FullBinPerColorLut2Rows)
                throw new Exception($"lutBits={lutBits} exceeds fixed bin LUT2 capacity.");

            byte[] bytes = new byte[FullBinPerColorLut2Bytes * 3];
            AppendFixedTableBytes(bytes, 0 * FullBinPerColorLut2Bytes, result.R_Rule);
            AppendFixedTableBytes(bytes, 1 * FullBinPerColorLut2Bytes, result.G_Rule);
            AppendFixedTableBytes(bytes, 2 * FullBinPerColorLut2Bytes, result.B_Rule);
            return bytes;
        }

        private void AppendFixedTableBytes(byte[] dst, int baseOffset, int[,] table)
        {
            int rows = table.GetLength(0);
            int cols = table.GetLength(1);

            if (cols != FullBinPerColorLut2Cols)
                throw new Exception($"LUT2 table column count must be {FullBinPerColorLut2Cols}. actual={cols}");

            if (rows > FullBinPerColorLut2Rows)
                throw new Exception($"LUT2 table row count exceeds fixed capacity {FullBinPerColorLut2Rows}. actual={rows}");

            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    int v = table[r, c];
                    if (v < 0 || v > 255)
                        throw new Exception($"LUT2 value out of byte range at [{r},{c}] = {v}");
                    dst[baseOffset + r * cols + c] = (byte)v;
                }
            }
        }

        private byte[] BuildFullBin(byte[] regHeaderBlock, byte[] lut2Bytes, byte[] lut1Bytes)
        {
            if (regHeaderBlock == null || regHeaderBlock.Length != FullBinHeaderBlockBytes)
                throw new Exception($"Header block size must be {FullBinHeaderBlockBytes} bytes.");

            if (lut2Bytes == null || lut2Bytes.Length != FullBinPerColorLut2Bytes * 3)
                throw new Exception($"LUT2 size must be {FullBinPerColorLut2Bytes * 3} bytes.");

            if (lut1Bytes == null)
                throw new ArgumentNullException(nameof(lut1Bytes));

            int finalSize = FullBinLut1DataOffset + lut1Bytes.Length;
            byte[] bin = Enumerable.Repeat((byte)0x00, finalSize).ToArray();

            Buffer.BlockCopy(regHeaderBlock, 0, bin, 0, regHeaderBlock.Length);

            byte[] lut2Crc = Cks32(lut2Bytes, 0, lut2Bytes.Length);
            bin[FullBinLut2CrcOffset + 0] = lut2Crc[0];
            bin[FullBinLut2CrcOffset + 1] = lut2Crc[1];
            Buffer.BlockCopy(lut2Bytes, 0, bin, FullBinLut2DataOffset, lut2Bytes.Length);

            byte[] lut1Crc = Cks32(lut1Bytes, 0, lut1Bytes.Length);
            bin[FullBinLut1CrcOffset + 0] = lut1Crc[0];
            bin[FullBinLut1CrcOffset + 1] = lut1Crc[1];
            Buffer.BlockCopy(lut1Bytes, 0, bin, FullBinLut1DataOffset, lut1Bytes.Length);

            return bin;
        }

        private byte[] Cks32(byte[] data, int startIndex, int length)
        {
            UInt32 sum = 0;
            int endIndex = Math.Min(data.Length, startIndex + length);

            for (int i = startIndex; i < endIndex; i++)
                sum += data[i];

            UInt16 checksum = (UInt16)(sum & 0xFFFF);
            return new[]
            {
                (byte)((checksum >> 8) & 0xFF),
                (byte)(checksum & 0xFF)
            };
        }

        private void WriteUInt32BigEndian(byte[] dst, int offset, uint value)
        {
            dst[offset + 0] = (byte)((value >> 24) & 0xFF);
            dst[offset + 1] = (byte)((value >> 16) & 0xFF);
            dst[offset + 2] = (byte)((value >> 8) & 0xFF);
            dst[offset + 3] = (byte)(value & 0xFF);
        }
    }
}
