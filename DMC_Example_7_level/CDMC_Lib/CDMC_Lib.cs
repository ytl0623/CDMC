using System;
using System.Collections.Generic;
using System.Data;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
//using System.Windows.Forms;
using MathNet.Numerics.Interpolation;
using MathNet.Numerics.LinearAlgebra.Double;
using MathNet.Numerics.LinearAlgebra;
using System.IO.Ports;
using System.Threading;

using System.Globalization;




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


    public static class GlobalVariables
    {     
        public static int demura = 0;
         
    }


    public class CDMC_Lib
    {
      

        static int baudRate_3M = 3000000;
        static int baudRate = 3000000;  //baudRate = 57600;
        //static int baudRate = 9600;

        static bool UseFT = false;   // true = LIC 模式, false = RVS 模式//////////////////////



        static int[] ResolutionWH = { 660, 1034 };  //RVS /////////////////////////////////////

        //static int[] ResolutionWH = { 1036, 660 };  //LIC ///////////////////////////////////////


        // 灰階設定（7個灰階字串）
       
        //static string[] GL_set = {    "024"       , "032", "064", "096", "128", "192", "224" };


        static string[] GL_set = { "24", "32", "64", "96", "128", "192", "224" };

        static string[] colorCode = { "R", "G", "B" };
        static string[] colorFeature = { "X", "Y", "Z" };
        // 是否使用 LIC（ft 模式）
        static bool UseRExpanded = false;
        // Local pixel 倍率與偏移
        static int[] LocalWH = { 1, 1 };
        static int[] LocalAddr = { 0, 0 };


        static bool UseLinear = false; // 是否使用 Linear 內插（否則用 Gamma curve）

        static bool OutputGLcsv_enabled = false; // 是否輸出 GL CSV

        static bool OutputSTD_enabled = true; // 是否輸出 Std CSV


        // 色彩校正選項
        static bool UseRGB_Correction = false;

        static bool UseW_Correction = true;

        static bool UseLUM_Correction = false;





        // 白點目標 (x, y)
        static float Tar_Wx = 0.3127f;

        static float Tar_Wy = 0.329f;


        // RGB 目標色度座標
        static float[,] Tar_RGB = {
            { 0.640f, 0.330f },   // R{ 0.684f, 0.315f },                { 0.692f, 0.307f }, 
            { 0.300f, 0.600f },   // G{ 0.256f, 0.711f },                { 0.158f, 0.749f }, 
            { 0.150f, 0.060f }    // B{ 0.138f, 0.047f }                 { 0.142f, 0.041f } 
        };


        // 最大亮度（LUM 模式用）
        static double Max_LUM = 500.0; //static double Max_LUM = 2000.0;







        static int method = 1; //Kmeans(效果好執行時間最久) = 0 ; Mini_Radio = 1; Mini_MES_Radio = 2
        static int k = 16384; //[14bit]

        //public SerialPort mySerialPort = new SerialPort;

        private static Dictionary<string, SerialPort> _ports = new Dictionary<string, SerialPort>();
        private static readonly object _dictLock = new object();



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
            //Debug.WriteLine($"[rr] offsetTemp = {offsetTemp}");
            //Console.WriteLine($"========== ComputeChannelPackResult: key={key}, startCol={startCol}, rows={rows} ==========");
            Debug.WriteLine($"========== ComputeChannelPackResult: key={key}, startCol={startCol}, rows={rows} ==========");
            for (int c = 0; c < cols; c++)
            {
                Console.WriteLine($"\n----- Column c={c}, Level[{c}]={levels[c]} -----");

                double[] working = new double[rows];
                double offsetTemp = double.MaxValue;

                // ===== 處理前：顯示原始 sourceTable 值 =====
                Console.WriteLine($"  [處理前] 原始 sourceTable 欄 {startCol + c} 的值：");
                for (int r = 0; r < rows; r++)
                {
                    Console.Write($"    r={r}: sourceTable[{r},{startCol + c}]={sourceTable[r, startCol + c]}");
                    double v = (sourceTable[r, startCol + c] - levels[c]) * 4.0;
                    working[r] = v;
                    if (v < offsetTemp)
                        offsetTemp = v;
                    Console.WriteLine($"  → v=(({sourceTable[r, startCol + c]})-({levels[c]}))*4 = {v}");
                }
                Console.WriteLine($"  offsetTemp(未限制) = {offsetTemp}");

                if (offsetTemp > 511) offsetTemp = 511;
                if (offsetTemp < -511) offsetTemp = -511;
                Console.WriteLine($"  offsetTemp(限制後 ±511) = {offsetTemp}");

                // ===== 正規化：減去 offsetTemp =====
                double tableMax = double.MinValue;
                Console.WriteLine($"  [正規化] working[r] - offsetTemp：");
                for (int r = 0; r < rows; r++)
                {
                    double before = working[r];
                    working[r] = working[r] - offsetTemp;
                    if (working[r] < 0)
                        working[r] = 0;
                    if (working[r] > tableMax)
                        tableMax = working[r];
                    Console.WriteLine($"    r={r}: {before} - {offsetTemp} = {working[r]}");
                }
                Console.WriteLine($"  tableMax = {tableMax}");

                // ===== Offset 編碼 =====
                int offsetEncoded = (int)Math.Round(offsetTemp * 4.0, MidpointRounding.AwayFromZero);
                Console.WriteLine($"  offsetEncoded(Round前) = offsetTemp*4 = {offsetTemp * 4.0}");
                Console.WriteLine($"  offsetEncoded(Round後) = {offsetEncoded}");
                if (offsetEncoded < 0)
                {
                    Console.WriteLine($"  offsetEncoded 為負數，+4096 補數：{offsetEncoded} → {offsetEncoded + 4096}");
                    offsetEncoded += 4096;
                }
                if (offsetEncoded < 0) offsetEncoded = 0;
                if (offsetEncoded > 4095) offsetEncoded = 4095;
                Console.WriteLine($"  offsetEncoded(最終 0~4095) = {offsetEncoded}");

                // ===== Mag 計算 =====
                int magBits = tableMax <= 0
                    ? 0
                    : (int)Math.Ceiling(Math.Log(tableMax + 1.0, 2.0));
                double magScale = Math.Pow(2.0, 8 - magBits);
                Console.WriteLine($"  magBits = ceil(log2({tableMax}+1)) = {magBits}");
                Console.WriteLine($"  magScale = 2^(8-{magBits}) = {magScale}");

                // ===== 量化成 byte =====
                Console.WriteLine($"  [處理後] 量化結果 outTable[r, {c}]：");
                for (int r = 0; r < rows; r++)
                {
                    double beforeQ = magScale * working[r];
                    int q = (int)Math.Ceiling(beforeQ);
                    if (q < 0) q = 0;
                    if (q > 255) q = 255;
                    outTable[r, c] = (byte)q;
                    Console.WriteLine($"    r={r}: Ceiling({magScale}*{working[r]}) = Ceiling({beforeQ}) = {q}  → outTable[{r},{c}]={outTable[r, c]}");
                }

                // ===== Mag 編碼 =====
                int magEncoded = 10 - magBits;
                if (magEncoded < 0) magEncoded = 0;
                if (magEncoded > 7) magEncoded = 7;
                Console.WriteLine($"  magEncoded = 10 - {magBits} = {magEncoded}  (限制 0~7)");

                offset[c] = offsetEncoded;
                mag[c] = magEncoded;

                Console.WriteLine($"  ★ 最終: offset[{c}]={offsetEncoded}, mag[{c}]={magEncoded}");
            }

            // ===== 最終彙總 =====
            Console.WriteLine($"\n========== [{key}] 結果彙總 ==========");
            Console.Write("  Offset: ");
            for (int c = 0; c < cols; c++) Console.Write($"[{c}]={offset[c]}  ");
            Console.WriteLine();
            Console.Write("  Mag:    ");
            for (int c = 0; c < cols; c++) Console.Write($"[{c}]={mag[c]}  ");
            Console.WriteLine();
            Console.WriteLine("  outTable (r=cluster, c=灰階區段):");
            Console.Write("       ");
            for (int c = 0; c < cols; c++) Console.Write($"  c{c}  ");
            Console.WriteLine();
            for (int r = 0; r < rows; r++)
            {
                Console.Write($"  r={r:D3}: ");
                for (int c = 0; c < cols; c++) Console.Write($"  {outTable[r, c]:D3}");
                Console.WriteLine();
            }
            Console.WriteLine($"==========================================\n");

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


        ////////////////////////////////////////////////////////////////////////////////////
        ////////////////////////////////////////////////////////////////////////////////////
        ////////////////////////////////////////////////////////////////////////////////////

        private void SaveIntTableToCsv2(string filePath, int[,] table)
        {
            int rows = table.GetLength(0);
            int cols = table.GetLength(1);

            using (StreamWriter sw = new StreamWriter(filePath, false, Encoding.UTF8))
            {
                for (int r = 0; r < rows; r++)
                {
                    StringBuilder sb = new StringBuilder();

                    for (int c = 0; c < cols; c++)
                    {
                        if (c > 0) sb.Append(",");
                        sb.Append(table[r, c]);
                    }
                    sw.WriteLine(sb.ToString());
                }
            }
        }

        static void ProcessBmp(string path)
        {
            Bitmap result;

            using (Bitmap src = new Bitmap(path))
            {
                PixelFormat fmt = src.PixelFormat;
                int bitsPerPixel = Image.GetPixelFormatSize(fmt);

                if (bitsPerPixel % 8 != 0)
                    throw new NotSupportedException("不支援 1bpp/4bpp 這類格式: " + fmt);

                int bytesPerPixel = bitsPerPixel / 8;
                int w = src.Width;
                int h = src.Height;
                int newW = w + 2; // 左右各加 1 欄

                result = new Bitmap(newW, h, fmt);

                // 索引色格式 (例如 8bpp 灰階) 要把調色盤原封不動複製過去
                if ((fmt & PixelFormat.Indexed) != 0)
                {
                    result.Palette = src.Palette;
                }

                BitmapData srcData = src.LockBits(
                    new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, fmt);
                BitmapData dstData = result.LockBits(
                    new Rectangle(0, 0, newW, h), ImageLockMode.WriteOnly, fmt);

                byte[] srcRowBuf = new byte[srcData.Stride];
                byte[] dstRowBuf = new byte[dstData.Stride];
                int copyBytes = w * bytesPerPixel;

                for (int y = 0; y < h; y++)
                {
                    IntPtr srcRowPtr = IntPtr.Add(srcData.Scan0, y * srcData.Stride);
                    IntPtr dstRowPtr = IntPtr.Add(dstData.Scan0, y * dstData.Stride);

                    Marshal.Copy(srcRowPtr, srcRowBuf, 0, srcData.Stride);

                    // 整列先歸零 (0 = 黑色，若是索引色格式，前提是 palette[0] 是黑)
                    Array.Clear(dstRowBuf, 0, dstRowBuf.Length);

                    // 原始像素整段複製，數值完全不變，貼在 x=1 的位置
                    Array.Copy(srcRowBuf, 0, dstRowBuf, bytesPerPixel, copyBytes);

                    Marshal.Copy(dstRowBuf, 0, dstRowPtr, dstData.Stride);
                }

                src.UnlockBits(srcData);
                result.UnlockBits(dstData);
            }
            // src 用完釋放後，才能覆蓋同一路徑的檔案

            using (result)
            {
                result.Save(path, ImageFormat.Bmp);
            }
        }

        public int Step2_RunClustering(string FolderPath, string portName)   // public ClusteringResult step1_CDMC(string FolderPath, string portName)
        {
            var swTotal = Stopwatch.StartNew();

            string baseDir = FolderPath + "\\";   // 定義三組路徑        路徑後面+"\"
            //CDMC_Main(FolderPath, portName);  // ← 新增第一行  //////////////////////////////////////////////////////// 



            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

            // 取得當前 DLL 所在目錄
            string dllPath = Assembly.GetExecutingAssembly().Location;
            string dllDir = Path.GetDirectoryName(dllPath);
            string exePath = Path.Combine(dllDir, "clustering_bridge.exe");
            if (!File.Exists(exePath)) throw new Exception("找不到 clustering_bridge.exe，請確認 EXE 資料夾。");










            /*
            int text_row;
            int text_col;

            if (UseFT)
            {
                text_row = ResolutionWH[1];
                text_col = ResolutionWH[0];
            }
            else 
            {
                text_row = ResolutionWH[0];
                text_col = ResolutionWH[1];
            }
            */

            //string text_LevelB = "0";
            string text_Level1 = GL_set[0];
            string text_Level2 = GL_set[1];
            string text_Level3 = GL_set[2];
            string text_Level4 = GL_set[3];
            string text_Level5 = GL_set[4];
            string text_Level6 = GL_set[5];
            string text_Level7 = GL_set[6];
            //string text_LevelW = "255";






            if (true) { 
            ProcessBmp(baseDir + "R" + text_Level1 + ".bmp");
            ProcessBmp(baseDir + "R" + text_Level2 + ".bmp");
            ProcessBmp(baseDir + "R" + text_Level3 + ".bmp");
            ProcessBmp(baseDir + "R" + text_Level4 + ".bmp");
            ProcessBmp(baseDir + "R" + text_Level5 + ".bmp");
            ProcessBmp(baseDir + "R" + text_Level6 + ".bmp");
            ProcessBmp(baseDir + "R" + text_Level7 + ".bmp");

            ProcessBmp(baseDir + "G" + text_Level1 + ".bmp");
            ProcessBmp(baseDir + "G" + text_Level2 + ".bmp");
            ProcessBmp(baseDir + "G" + text_Level3 + ".bmp");
            ProcessBmp(baseDir + "G" + text_Level4 + ".bmp");
            ProcessBmp(baseDir + "G" + text_Level5 + ".bmp");
            ProcessBmp(baseDir + "G" + text_Level6 + ".bmp");
            ProcessBmp(baseDir + "G" + text_Level7 + ".bmp");

            ProcessBmp(baseDir + "B" + text_Level1 + ".bmp");
            ProcessBmp(baseDir + "B" + text_Level2 + ".bmp");
            ProcessBmp(baseDir + "B" + text_Level3 + ".bmp");
            ProcessBmp(baseDir + "B" + text_Level4 + ".bmp");
            ProcessBmp(baseDir + "B" + text_Level5 + ".bmp");
            ProcessBmp(baseDir + "B" + text_Level6 + ".bmp");
            ProcessBmp(baseDir + "B" + text_Level7 + ".bmp");
            }



            string[] rPaths = { baseDir + "R" + text_Level1 + ".bmp", baseDir + "R" + text_Level2 + ".bmp", baseDir + "R" + text_Level3 + ".bmp", baseDir + "R" + text_Level4 + ".bmp", baseDir + "R" + text_Level5 + ".bmp", baseDir + "R" + text_Level6 + ".bmp", baseDir + "R" + text_Level7 + ".bmp" };
            string[] gPaths = { baseDir + "G" + text_Level1 + ".bmp", baseDir + "G" + text_Level2 + ".bmp", baseDir + "G" + text_Level3 + ".bmp", baseDir + "G" + text_Level4 + ".bmp", baseDir + "G" + text_Level5 + ".bmp", baseDir + "G" + text_Level6 + ".bmp", baseDir + "G" + text_Level7 + ".bmp" };
            string[] bPaths = { baseDir + "B" + text_Level1 + ".bmp", baseDir + "B" + text_Level2 + ".bmp", baseDir + "B" + text_Level3 + ".bmp", baseDir + "B" + text_Level4 + ".bmp", baseDir + "B" + text_Level5 + ".bmp", baseDir + "B" + text_Level6 + ".bmp", baseDir + "B" + text_Level7 + ".bmp" };

            for (int i = 0; i < 7; i++)
            {
                ////////////////////////////////////////////////////////////////////////////////////////////////////////
                ////////////////////////////////////////////////////////////////////////////////////////////////////////
                if (UseFT)
                {
                    bmpR[i] = (Bitmap)Image.FromFile(rPaths[i]);
                    bmpG[i] = (Bitmap)Image.FromFile(gPaths[i]);
                    bmpB[i] = (Bitmap)Image.FromFile(bPaths[i]);
                   
                    bmpR[i].RotateFlip(RotateFlipType.Rotate90FlipNone);   // 1. 將 bmpR[i] 長寬對調 (旋轉 90 度)
                    bmpG[i].RotateFlip(RotateFlipType.Rotate90FlipNone);
                    bmpB[i].RotateFlip(RotateFlipType.Rotate90FlipNone);
                    
                    string savePath = rPaths[i].Replace(".bmp", "_LIC.bmp");  // 2. 存檔 (你可以根據需求修改路徑與格式)
                    bmpR[i].Save(savePath, System.Drawing.Imaging.ImageFormat.Bmp);
                    string savePath2 = gPaths[i].Replace(".bmp", "_LIC.bmp");
                    bmpG[i].Save(savePath2, System.Drawing.Imaging.ImageFormat.Bmp);
                    string savePath3 = bPaths[i].Replace(".bmp", "_LIC.bmp");
                    bmpB[i].Save(savePath3, System.Drawing.Imaging.ImageFormat.Bmp);
                    //File.Delete(rPaths[i]);  //File.Delete(gPaths[i]);  //File.Delete(bPaths[i]);
                }
                else {
                    bmpR[i] = (Bitmap)Image.FromFile(rPaths[i]);
                    bmpG[i] = (Bitmap)Image.FromFile(gPaths[i]);
                    bmpB[i] = (Bitmap)Image.FromFile(bPaths[i]);
                }
                ////////////////////////////////////////////////////////////////////////////////////////////////////////                    
                if (i == 6) {
                    Console.Write($"   === {portName} ===");
                    Console.WriteLine($"[{i}] R={rPaths[i].Split('\\').Last()} " + $"G={gPaths[i].Split('\\').Last()} " + $"B={bPaths[i].Split('\\').Last()} " + $"尺寸={bmpR[i].Width}x{bmpR[i].Height}");
                }
            }


            //Console.WriteLine($"   ===1111===");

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

            ClusteringResult result = new ClusteringResult();  //////////////////////////////拉到外部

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
                            $"Payload bytes mismatch before EXE run. " + $"expected={expectedPayloadBytes}, actual={actualPayloadBytes}, " + $"width={width}, height={height}, oneImageBytes={oneImageBytes}");
                    }
                }

                 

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
                //Console.WriteLine($"   === 2222 ===");
                if (!p.WaitForExit(300000))
                {
                    try { p.Kill(); } catch { }
                    throw new Exception("clustering_bridge.exe timeout (>300 sec)");
                }

                string err = p.StandardError.ReadToEnd();

                if (p.ExitCode != 0)
                {
                    throw new Exception(
                        $"clustering_bridge.exe failed.\r\n" + $"ExitCode={p.ExitCode}\r\n" + $"Width={width}, Height={height}, K={k}, Method={method}\r\n" +
                        $"ExpectedPayload={expectedPayloadBytes}, ActualPayload={actualPayloadBytes}\r\n" + $"stderr:\r\n{err}");
                }
                /*
                result.R_Index[0,0] = 0;
                result.R_Index[0, 1] = 16383;
                */


                SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_R_Index.csv"), result.R_Index);
                SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_G_Index.csv"), result.G_Index);
                SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_B_Index.csv"), result.B_Index);
             
                int[,] R_Rule_padded = PadTableToFixedRows(result.R_Rule, 16384);
                int[,] G_Rule_padded = PadTableToFixedRows(result.G_Rule, 16384);
                int[,] B_Rule_padded = PadTableToFixedRows(result.B_Rule, 16384);

                SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_R_Rule.csv"), R_Rule_padded);
                SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_G_Rule.csv"), G_Rule_padded);
                SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_B_Rule.csv"), B_Rule_padded);


                SaveIntTableToBin14bit(Path.Combine(baseDir, "ClusteringResult_R_Index.bin"), result.R_Index);
                //int[,] TEMP_Index = LoadIntTableFromBin14bit(Path.Combine(baseDir, "ClusteringResult_R_Index.bin"), text_row, text_col);
                //SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_R_Index[DEBUG].csv"), TEMP_Index);

                SaveIntTableToBin14bit(Path.Combine(baseDir, "ClusteringResult_G_Index.bin"), result.G_Index);
                //int[,] TEMP_Index2 = LoadIntTableFromBin14bit(Path.Combine(baseDir, "ClusteringResult_G_Index.bin"), text_row, text_col);
                //SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_G_Index[DEBUG].csv"), TEMP_Index2);

                SaveIntTableToBin14bit(Path.Combine(baseDir, "ClusteringResult_B_Index.bin"), result.B_Index);
                //int[,] TEMP_Index3 = LoadIntTableFromBin14bit(Path.Combine(baseDir, "ClusteringResult_B_Index.bin"), text_row, text_col);
                //SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_B_Index[DEBUG].csv"), TEMP_Index3);

                // 儲存（Rule 表值域 0~255，適合用 8 bit）                  
                SaveIntTableToBin8bit(Path.Combine(baseDir, "ClusteringResult_R_Rule.bin"), R_Rule_padded);
                //int[,] R_Rule_loaded = LoadIntTableFromBin8bit(Path.Combine(baseDir, "ClusteringResult_R_Rule.bin"), 16384, 21);
                //SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_R_Rule[DEBUG].csv"), R_Rule_loaded);

                SaveIntTableToBin8bit(Path.Combine(baseDir, "ClusteringResult_G_Rule.bin"), G_Rule_padded);
                //int[,] G_Rule_loaded = LoadIntTableFromBin8bit(Path.Combine(baseDir, "ClusteringResult_G_Rule.bin"), 16384, 21);
                //SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_G_Rule[DEBUG].csv"), G_Rule_loaded);

                SaveIntTableToBin8bit(Path.Combine(baseDir, "ClusteringResult_B_Rule.bin"), B_Rule_padded);
                //int[,] B_Rule_loaded = LoadIntTableFromBin8bit(Path.Combine(baseDir, "ClusteringResult_B_Rule.bin"), 16384, 21);
                //SaveIntTableToCsv2(Path.Combine(baseDir, "ClusteringResult_B_Rule[DEBUG].csv"), B_Rule_loaded);


                string mergedBinPath = Path.Combine(baseDir, "test.bin");   ///////////////////////////////////////////////////// ClusteringResult_ALL.bin
                MergeAllBinFiles(mergedBinPath,
                Path.Combine(baseDir, "ClusteringResult_R_Index.bin"),
                Path.Combine(baseDir, "ClusteringResult_G_Index.bin"),
                Path.Combine(baseDir, "ClusteringResult_B_Index.bin"),
                Path.Combine(baseDir, "ClusteringResult_R_Rule.bin"),
                Path.Combine(baseDir, "ClusteringResult_G_Rule.bin"),
                Path.Combine(baseDir, "ClusteringResult_B_Rule.bin"));
                //Console.Write($"   === {portName} ===");
                //Console.WriteLine($"[SaveAndMergeBinFiles] 全部完成，合併檔案: {mergedBinPath}");


                /*
                // 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案
                string filePath = Path.Combine(baseDir, "ClusteringResult_R_Index.bin");
                string filePath2 = Path.Combine(baseDir, "ClusteringResult_G_Index.bin");
                string filePath3 = Path.Combine(baseDir, "ClusteringResult_B_Index.bin");
                string filePath4 = Path.Combine(baseDir, "ClusteringResult_R_Rule.bin");
                string filePath5 = Path.Combine(baseDir, "ClusteringResult_G_Rule.bin");
                string filePath6 = Path.Combine(baseDir, "ClusteringResult_B_Rule.bin");            
                if (File.Exists(filePath)) { File.SetAttributes(filePath, FileAttributes.Normal); File.Delete(filePath); }    // 1. 刪除檔案前先檢查是否存在      // 若檔案被設為唯讀，需要先解除屬性才能刪除
                if (File.Exists(filePath2)) { File.SetAttributes(filePath2, FileAttributes.Normal); File.Delete(filePath2); }
                if (File.Exists(filePath3)) { File.SetAttributes(filePath3, FileAttributes.Normal); File.Delete(filePath3); }
                if (File.Exists(filePath4)) { File.SetAttributes(filePath4, FileAttributes.Normal); File.Delete(filePath4); }
                if (File.Exists(filePath5)) { File.SetAttributes(filePath5, FileAttributes.Normal); File.Delete(filePath5); }
                if (File.Exists(filePath6)) { File.SetAttributes(filePath6, FileAttributes.Normal); File.Delete(filePath6); }
                // 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案 刪除檔案
                */
                swTotal.Stop();
                Console.Write($"   === {portName} ===");
                Console.WriteLine($"合併檔案: {mergedBinPath}   ALL總耗時：{swTotal.Elapsed:hh\\:mm\\:ss\\.fff}");


                return 0;
            }
            ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
            ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

        }

        public int Step1_CDMC(string FolderPath, string portName)   // a12633
        {
            CDMC_Main(FolderPath, portName);  // ← 新增第一行
            return 0;
        }





        public int Step3_uartFLASH(string FolderPath, string portName)     // a12633
        {
            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

            //txBytes[0] = 0x00; txBytes[1] = 0x01;  // reset       addr:value
            //rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
            //if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) {       } else { Console.Write($"   === {portName} ===");  Console.WriteLine($"0001[結果] RX != TX"); return 1; }
         
            txBytes[0] = 0x01; txBytes[1] = 0x01;  // ready send bin    addr:value
            UART_cmd_TX(portName, txBytes[0], txBytes[1]);
            //////////////////////////////////////////////////////////////
            UART_Close(portName);
            rxBytes = Uart_bin_Main(FolderPath, portName);  ////////////Uart_bin_Main Uart_bin_Main Uart_bin_Main Uart_bin_Main//////////////////////////////////////////////
            UART_Open(portName);
            //////////////////////////////////////////////////////////////
            if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) {       } else { Console.Write($"   === {portName} ===");  Console.WriteLine($"0101[結果] RX != TX"); return 1; }



            txBytes[0] = 0x02; txBytes[1] = 0x01;  // write FLASH       addr:value
            rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
            if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) {       } else { Console.Write($"   === {portName} ===");  Console.WriteLine($"0201[結果] RX != TX"); return 1; }
            ///////////////////////////////////  沒用的 沒用的 沒用的 沒用的 /////////////////////////////////////////////////////////////////////////
            //txBytes[0] = 0x03; txBytes[1] = 0x01;  // CDMC BMP          addr:value
            //rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
            //if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { Console.WriteLine("[結果] RX == TX"); } else { Console.WriteLine($"0301[結果] RX != TX"); }

            return 0;
        }


        public int TEST_DG(string FolderPath, string portName)     // a12633
        {
            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

            //////////////////////////////////////////////////////////////
            UART_Close(portName);
            rxBytes = Uart_bin_Main_DG(FolderPath, portName);  ////////////Uart_bin_Main Uart_bin_Main Uart_bin_Main Uart_bin_Main//////////////////////////////////////////////
            UART_Open(portName);
            //////////////////////////////////////////////////////////////      
            return 0;
        }

        public int Demura_init(string portName)     // a12633
        {
            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

            txBytes[0] = 0x00; txBytes[1] = 0x01;  // reset       addr:value
            rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
            if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"0001[結果] RX != TX"); return 1; }

            return 0;
        }


        public void Demura_off(string portName)   
        {
            //GlobalVariables.demura = 0;
            //Console.WriteLine($"   === {portName} === CDMC OFF");

            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

            txBytes[0] = 0x04; txBytes[1] = 0x00;  // RRR          addr:value
            rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
            if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { Console.WriteLine($"   === {portName} === CDMC OFF"); }
            else { Console.Write($"   === {portName} ==="); Console.WriteLine($"Demura_off[結果] RX != TX"); }

        }

        public void Demura_on(string portName)   
        {
            //GlobalVariables.demura = 1;
            //Console.WriteLine($"   === {portName} === CDMC ON");

            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

            txBytes[0] = 0x04; txBytes[1] = 0x01;  // RRR          addr:value
            rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
            if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { Console.WriteLine($"   === {portName} === CDMC ON");   } 
            else { Console.Write($"   === {portName} ==="); Console.WriteLine($"Demura_on[結果] RX != TX");  }
        }


        public int RGB_test(string portName, byte R, byte G , byte B)   
        {
            byte[] txBytes = new byte[4];                byte[] rxBytes = new byte[4];

            /*
            if (GlobalVariables.demura == 1)
            {
                txBytes[0] = 0x04; txBytes[1] = R;  // RRR          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"04RR[結果] RX != TX"); return 1; }

                txBytes[0] = 0x05; txBytes[1] = G;  // GGG          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"05GG[結果] RX != TX"); return 1; }

                txBytes[0] = 0x06; txBytes[1] = B;  // BBB          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"06BB[結果] RX != TX"); return 1; }
            }
            else if (GlobalVariables.demura == 0)
            {
                txBytes[0] = 0x07; txBytes[1] = R;  // RRR          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"07RR[結果] RX != TX"); return 1; }

                txBytes[0] = 0x08; txBytes[1] = G;  // GGG          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"08GG[結果] RX != TX"); return 1; }

                txBytes[0] = 0x09; txBytes[1] = B;  // BBB          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"09BB[結果] RX != TX"); return 1; }
            }
            else
            { }
            */

            txBytes[0] = 0x46;      txBytes[1] = R;     txBytes[2] = G;     txBytes[3] = B;
            rxBytes = UART_cmdTXRX_4B(portName, txBytes[0], txBytes[1], txBytes[2], txBytes[3]);
            if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1] && rxBytes[2] == txBytes[2] && rxBytes[3] == txBytes[3]) { } 
            else { Console.Write($"   === {portName} ==="); Console.WriteLine($"RGB_test_0x46[結果] RX != TX"); return 1; }


            return 0;

        }




        public int PG_test(string portName, byte PG)
        {
            byte[] txBytes = new byte[2]; byte[] rxBytes = new byte[2];

                txBytes[0] = 0x0A; txBytes[1] = PG;  // PG          addr:value
                rxBytes = UART_cmdTXRX(portName, txBytes[0], txBytes[1]);
                if (rxBytes[0] == txBytes[0] && rxBytes[1] == txBytes[1]) { } else { Console.Write($"   === {portName} ==="); Console.WriteLine($"0APG[結果] RX != TX"); return 1; }

            return 0;

        }





        private void SaveIntTableToBin14bit(string filePath, int[,] table)
        {
            const int BITS_PER_VALUE = 14;
            const int MAX_VAL = (1 << BITS_PER_VALUE) - 1; // 16383

            int rows = table.GetLength(0);
            int cols = table.GetLength(1);

            // 驗證資料範圍
            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    int v = table[r, c];
                    if (v < 0 || v > MAX_VAL)
                        throw new Exception(
                            $"table[{r},{c}]={v} 超出 14 bit 範圍 (0~{MAX_VAL})");
                }
            }

            // 將所有值串成一條 bit 字串
            StringBuilder bitStream = new StringBuilder();
            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    string bits = Convert.ToString(table[r, c], 2).PadLeft(BITS_PER_VALUE, '0');
                    bitStream.Append(bits);
                }
            }

            // 補齊到 8 的倍數
            while (bitStream.Length % 8 != 0)
                bitStream.Append('0');

            // 將 bit 字串轉成 byte 陣列
            int totalBytes = bitStream.Length / 8;
            byte[] data = new byte[totalBytes];
            for (int i = 0; i < totalBytes; i++)
            {
                data[i] = Convert.ToByte(bitStream.ToString(i * 8, 8), 2);
            }

            // 只寫入資料區，不寫 Header
            using (BinaryWriter bw = new BinaryWriter(File.Open(filePath, FileMode.Create)))
            {
                bw.Write(data);
            }
            /*
            System.Diagnostics.Debug.WriteLine(
                $"[SaveIntTableToBin14bit] 儲存完成: {filePath}\n" +
                $"  rows={rows}, cols={cols}\n" +
                $"  總 bit 數={rows * cols * BITS_PER_VALUE}, 補齊後={bitStream.Length}\n" +
                $"  總大小={totalBytes} bytes");
            */
        }


        private int[,] LoadIntTableFromBin14bit(string filePath, int rows, int cols)
        {
            const int BITS_PER_VALUE = 14;

            // 計算預期的 byte 數
            int totalBits = rows * cols * BITS_PER_VALUE;
            int totalBytes = (totalBits + 7) / 8; // 無條件進位

            // 讀取資料區
            byte[] data = File.ReadAllBytes(filePath);

            if (data.Length != totalBytes)
                throw new Exception(
                    $"檔案大小不符。\n" +
                    $"  預期={totalBytes} bytes (rows={rows}, cols={cols}, bits={BITS_PER_VALUE})\n" +
                    $"  實際={data.Length} bytes");

            // byte 陣列還原成 bit 字串
            StringBuilder bitStream = new StringBuilder();
            foreach (byte b in data)
            {
                bitStream.Append(Convert.ToString(b, 2).PadLeft(8, '0'));
            }

            // 從 bit 字串逐一取出 14 bit 還原數值
            int[,] table = new int[rows, cols];
            int bitPos = 0;

            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    string bits = bitStream.ToString(bitPos, BITS_PER_VALUE);
                    table[r, c] = Convert.ToInt32(bits, 2);
                    bitPos += BITS_PER_VALUE;
                }
            }

            System.Diagnostics.Debug.WriteLine(
                $"[LoadIntTableFromBin14bit] 讀取完成: {filePath}\n" +
                $"  rows={rows}, cols={cols}, bitsPerValue={BITS_PER_VALUE}\n" +
                $"  檔案大小={data.Length} bytes");

            return table;
        }


        private void SaveIntTableToBin8bit(string filePath, int[,] table)
        {
            const int BITS_PER_VALUE = 8;
            const int MAX_VAL = (1 << BITS_PER_VALUE) - 1; // 255

            int rows = table.GetLength(0);
            int cols = table.GetLength(1);

            // 驗證資料範圍
            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    int v = table[r, c];
                    if (v < 0 || v > MAX_VAL)
                        throw new Exception(
                            $"table[{r},{c}]={v} 超出 8 bit 範圍 (0~{MAX_VAL})");
                }
            }

            // 直接寫入，每個值剛好是 1 byte，不需要 bit 封包
            using (BinaryWriter bw = new BinaryWriter(File.Open(filePath, FileMode.Create)))
            {
                for (int r = 0; r < rows; r++)
                {
                    for (int c = 0; c < cols; c++)
                    {
                        bw.Write((byte)table[r, c]);
                    }
                }
            }
            /*
            System.Diagnostics.Debug.WriteLine(
                $"[SaveIntTableToBin8bit] 儲存完成: {filePath}\n" +
                $"  rows={rows}, cols={cols}\n" +
                $"  總大小={rows * cols} bytes");
            */
        }

        private int[,] LoadIntTableFromBin8bit(string filePath, int rows, int cols)
        {
            const int BITS_PER_VALUE = 8;

            int totalBytes = rows * cols;

            byte[] data = File.ReadAllBytes(filePath);

            if (data.Length != totalBytes)
                throw new Exception(
                    $"檔案大小不符。\n" +
                    $"  預期={totalBytes} bytes (rows={rows}, cols={cols}, bits={BITS_PER_VALUE})\n" +
                    $"  實際={data.Length} bytes");

            int[,] table = new int[rows, cols];
            int idx = 0;

            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    table[r, c] = data[idx++];
                }
            }

            System.Diagnostics.Debug.WriteLine(
                $"[LoadIntTableFromBin8bit] 讀取完成: {filePath}\n" +
                $"  rows={rows}, cols={cols}, bitsPerValue={BITS_PER_VALUE}\n" +
                $"  檔案大小={data.Length} bytes");

            return table;
        }

        private int[,] PadTableToFixedRows(int[,] table, int fixedRows)
        {
            int srcRows = table.GetLength(0);
            int cols = table.GetLength(1);

            if (srcRows > fixedRows)
                throw new Exception(
                    $"原始 table 行數={srcRows} 超過目標行數={fixedRows}，無法補齊。");

            if (srcRows == fixedRows)
            {
                //Debug.WriteLine($"[PadTableToFixedRows] 行數已等於 {fixedRows}，不需補齊。");
                return table;
            }

            // 建立新的固定大小陣列（預設值為 0）
            int[,] padded = new int[fixedRows, cols];

            // 複製原始資料到新陣列
            for (int r = 0; r < srcRows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    padded[r, c] = table[r, c];
                }
            }

            // 剩下的 row 保持 0（C# 陣列預設值即為 0，不需額外處理）

            Debug.WriteLine(
                $"[PadTableToFixedRows] 補齊完成\n" +
                $"  原始: {srcRows} x {cols}\n" +
                $"  補齊後: {fixedRows} x {cols}\n" +
                $"  補了 {fixedRows - srcRows} 行 0");

            return padded;
        }

        private void MergeAllBinFiles(string outputPath, params string[] inputPaths)
        {
            using (BinaryWriter bw = new BinaryWriter(File.Open(outputPath, FileMode.Create)))
            {
                foreach (string inputPath in inputPaths)
                {
                    byte[] data = File.ReadAllBytes(inputPath);
                    bw.Write(data);

                    //Debug.WriteLine($"[MergeAllBinFiles] 合併: {Path.GetFileName(inputPath)}, " + $"大小={data.Length} bytes");

                }
            }

            long totalSize = new FileInfo(outputPath).Length;
           // Debug.WriteLine($"[MergeAllBinFiles] 合併完成: {outputPath}, 總大小={totalSize} bytes");
        }



        // =========================================================================// a12633
        //  CDMC_SIM_Headless  ── 從 program.cs 整合進來
        //  所有參數請在下方「預設參數區」直接修改。
        // =========================================================================


        // =====================================================================
        //  執行入口
        // =====================================================================
        public void CDMC_Main(string FolderPath, string portName)   // a12633
        {

            //Console.WriteLine("=== CDMC_SIM Headless ===");

            var swTotal = Stopwatch.StartNew();

            try
            {
                // 掃描檔案
                string[] fileList = SearchFiles(0, FolderPath, UseRExpanded, UseFT);
                string[] fileListSTD = SearchFiles(1, FolderPath, UseRExpanded, UseFT);

                // 建立輸出目錄
                string CSV_FolderPath = "", Std_FolderPath = "";
                string BMP_FolderPath = FolderPath;
                //string BMP_FolderPath = Path.Combine(FolderPath, "BMPout");
                //Directory.CreateDirectory(BMP_FolderPath);

                if (OutputGLcsv_enabled)
                {
                    CSV_FolderPath = Path.Combine(FolderPath, "GLcsv");
                    Directory.CreateDirectory(CSV_FolderPath);
                }
                if (OutputSTD_enabled)
                {
                    Std_FolderPath = Path.Combine(FolderPath, "Std");
                    Directory.CreateDirectory(Std_FolderPath);
                    OutputStd_format(Std_FolderPath);
                }

                int ROW = ResolutionWH[0], COL = ResolutionWH[1];
                bool LvLow = false;

                for (int GL = 0; GL < GL_set.Length; GL++)
                {
                    var swGL = Stopwatch.StartNew();
                    Console.Write($"   === {portName} ===");
                    Console.WriteLine($"[GL {GL}/{GL_set.Length - 1}]  GL值={GL_set[GL]}  開始...");

                    float[,,,] LvMatrix = GetLvProcess(fileList, GL, UseFT);
                    float[,,,] CM = new float[ROW, COL, 3, 6];
                    float[,] CMstd = new float[3, 6];

                    GetCMProcess(fileList, fileListSTD, GL, ref CM, ref CMstd, ref LvLow, UseFT,
                                 CSV_FolderPath, Std_FolderPath);

                    float[,,,] TM = ComputeT(CM, CMstd, ROW, COL);
                    float[,,,] CompLv = ComputeCompLv(GL, LvMatrix, TM);
                    float[,,] CompLvW = ComputeCompLvW(GL, LvMatrix, TM);
                    float[,,,] CompGL = GetCompGLMinus(LvMatrix, CompLv, LvLow, GL);
                    float[,,] CompGLW = GetCompGLWMinus(LvMatrix, CompLvW, LvLow, GL);

                    if (OutputGLcsv_enabled)
                    {
                        OutputGLcsv(GL, CompGL, CSV_FolderPath);
                        OutputGLWcsv(GL, CompGLW, CSV_FolderPath);
                    }
                    if (OutputSTD_enabled)
                        OutputStd(GL, CMstd, Std_FolderPath);

                    BmpOutProcess(GL, CompGL, CompGLW, BMP_FolderPath);

                    swGL.Stop();
                    //Console.Write($"   === {portName} ===");
                    //Console.WriteLine($"[GL {GL}/{GL_set.Length - 1}]  GL值={GL_set[GL]}  完成  耗時：{swGL.Elapsed:hh\\:mm\\:ss\\.fff}");
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine($"\n[ERROR] {ex.Message}");
                Console.WriteLine(ex.StackTrace);
            }
            finally
            {
                swTotal.Stop();
                Console.Write($"   === {portName} ===");
                Console.WriteLine($"CDMC總耗時：{swTotal.Elapsed:hh\\:mm\\:ss\\.fff}");
                //Console.WriteLine("\n按任意鍵結束...");
                //Console.ReadKey();
            }



        }

        // =====================================================================
        //  以下所有 function 內部邏輯與原版完全相同，僅將 UI 相關改成 Console / 參數
        // =====================================================================
        // =====================================================================

        private static string FindCsvByCondition(string folder, string color, string gl, string ft, bool useRExpanded, bool useFT)
        {
            foreach (var f in Directory.EnumerateFiles(folder, "*.csv", SearchOption.TopDirectoryOnly))
            {
                var name = Path.GetFileNameWithoutExtension(f);

                if (!Regex.IsMatch(name, $@"^(?i:{Regex.Escape(color)})(?i:{Regex.Escape(gl)})(?!\d)"))
                    continue;

                if (useFT)
                {
                    if (!Regex.IsMatch(name, $@"(?:^|[^A-Za-z0-9]){Regex.Escape(ft)}(?:$|[^A-Za-z0-9])",
                                       RegexOptions.IgnoreCase))
                        continue;
                }

                if (useRExpanded && color.Equals("R", StringComparison.OrdinalIgnoreCase))
                {
                    if (name.IndexOf("expand", StringComparison.OrdinalIgnoreCase) < 0)
                        continue;
                }

                return f;
            }

            return null;
        }

        private static bool IsRglExpandExact(string fileName)
        {
            if (fileName == null) return false;
            if (!fileName.EndsWith("_expand.csv", StringComparison.OrdinalIgnoreCase)) return false;
            if (!fileName.StartsWith("R", StringComparison.OrdinalIgnoreCase)) return false;
            var middle = fileName.Substring(1, fileName.Length - "_expand.csv".Length - 1);
            return middle.All(char.IsDigit);
        }

        // 回傳 string[]，錯誤時丟例外（原版用 MessageBox，這裡改 throw）
        private static string[] SearchFiles(int path, string folder, bool useRExpanded, bool useFT)
        {
            if (!Directory.Exists(folder))
                throw new DirectoryNotFoundException($"找不到資料夾：{folder}");

            if (path == 0)
            {
                var results = new List<string>();

                foreach (var color in colorCode)
                {
                    foreach (var gl in GL_set)
                    {
                        if (useFT)
                        {
                            foreach (var ft in colorFeature)
                            {
                                var hit = FindCsvByCondition(folder, color, gl, ft, useRExpanded, useFT);
                                if (hit != null)
                                    results.Add(hit);
                                else
                                    throw new FileNotFoundException($"缺少檔案：{color}{gl}_{ft}\n資料夾：{folder}");
                            }
                        }
                        else
                        {
                            var hit = FindCsvByCondition(folder, color, gl, "X", useRExpanded, useFT: false);
                            if (hit != null)
                                results.Add(hit);
                            else
                                throw new FileNotFoundException($"缺少檔案：{color}{gl}\n資料夾：{folder}");
                        }
                    }
                }

                if (results.Count == 0)
                    throw new FileNotFoundException("未找到任何符合條件的 CSV 檔案（path == 0）。");

                return results.ToArray();
            }
            else if (path == 1)
            {
                var picks = new List<string>();

                foreach (var color in colorCode)
                {
                    string picked = null;

                    if (color.Equals("R", StringComparison.OrdinalIgnoreCase) && useRExpanded)
                    {
                        picked = Directory.EnumerateFiles(folder, "R*_expand.csv", SearchOption.TopDirectoryOnly)
                                          .FirstOrDefault(f => IsRglExpandExact(Path.GetFileName(f)));
                    }
                    else
                    {
                        picked = Directory.EnumerateFiles(folder, "*.csv", SearchOption.TopDirectoryOnly)
                                          .FirstOrDefault(f =>
                                              Path.GetFileName(f)
                                                  .IndexOf(color, StringComparison.OrdinalIgnoreCase) >= 0);
                    }

                    if (picked != null)
                        picks.Add(picked);
                    else
                        throw new FileNotFoundException($"未找到代表檔（color={color}）\n資料夾：{folder}");
                }

                return picks.ToArray();
            }
            else
            {
                throw new ArgumentOutOfRangeException(nameof(path), "path 只能是 0 或 1");
            }
        }

        public static void Get_csv_data(string csv_data_path, ref string[,] Data)
        {
            try
            {
                string[] ReadLine_Array;
                using (StreamReader SR = new StreamReader(csv_data_path))
                {
                    string Line;
                    int num = 0;
                    int i = 0;
                    while ((Line = SR.ReadLine()) != null && num < Data.GetLength(0))
                    {
                        ReadLine_Array = Line.Split(',');
                        for (i = 0; i < ReadLine_Array.Length; i++)
                            Data[num, i] = ReadLine_Array[i];
                        num++;
                    }
                }
            }
            catch (FormatException e) { throw new Exception("Csv data was wrong.\n" + e.Message); }
            catch (FileNotFoundException e) { throw new Exception("The file was not found.\n" + e.Message); }
            catch (DirectoryNotFoundException e) { throw new Exception("The directory was not found.\n" + e.Message); }
            catch (IOException e) { throw new Exception("The file could not be opened.\n" + e.Message); }
        }

        public static float[,,,] GetLvProcess(string[] FileList, int GL, bool Useft)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] LvMatrix = new float[ROW, COL, 3, 3];

            if (Useft)
            {
                string[,] csvdata = new string[ROW, COL];

                int indexStr = 0;
                if (GL == 0) indexStr = 0;
                else if (GL == 6) indexStr = 4;
                else indexStr = GL - 1;

                for (int index = 0; index < 3; index++)
                {
                    for (int color = 0; color < colorCode.Length; color++)
                    {
                        var colorSet = color * GL_set.Length * 3;
                        var glSet = (indexStr + index) * 3;
                        Get_csv_data(FileList[colorSet + glSet + 1], ref csvdata);
                        GetLvMatrix(csvdata, color, index, LvMatrix, Useft);
                    }
                }
            }
            else
            {
                string[,] csvdata = new string[ROW * 3 + 4, COL];

                int indexStr = 0;
                if (GL == 0) indexStr = 0;
                else if (GL == 6) indexStr = 4;
                else indexStr = GL - 1;

                for (int index = 0; index < 3; index++)
                {
                    for (int color = 0; color < colorCode.Length; color++)
                    {
                        Get_csv_data(FileList[GL_set.Length * color + indexStr + index], ref csvdata);
                        GetLvMatrix(csvdata, color, index, LvMatrix, false);
                    }
                }
            }

            return LvMatrix;
        }

        public static void GetLvMatrix(string[,] csvdata, int index, int GL, float[,,,] LvMatrix, bool Useft)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            int total = ROW * COL;
            //Console.WriteLine($"GetLvMatrix - ROW: {ROW}, COL: {COL}");
            if (Useft)
            {
                Parallel.For(0, total, idx =>
                {
                    int row = idx / COL;
                    int col = idx % COL;
                    LvMatrix[row, col, index, GL] = float.Parse(csvdata[row, col]);
                });
            }
            else
            {
                Parallel.For(0, total, idx =>
                {
                    int row = idx / COL;
                    int col = idx % COL;
                    LvMatrix[row, col, index, GL] = float.Parse(csvdata[2 + row, col]);
                });
            }
        }

        public static void GetCMProcess(string[] FileList, string[] FileListSTD, int GL,
                                        ref float[,,,] ColorMatrix, ref float[,] stdMatrix,
                                        ref bool LvLow, bool Useft,
                                        string CSV_FolderPath, string Std_FolderPath)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];

            for (int color = 0; color < colorCode.Length; color++)
            {
                if (Useft)
                {
                    string[,] csvdata = new string[ROW, COL];
                    string[,] tmpColorMatrix = new string[ROW * 3 + 4, COL];
                    for (int ft = 0; ft < colorFeature.Length; ft++)
                    {
                        var colorSet = color * GL_set.Length * 3;
                        var glSet = GL * 3;
                        Get_csv_data(FileList[colorSet + glSet + ft], ref csvdata);
                        RemapLICdata(csvdata, ref tmpColorMatrix, ft);
                    }
                    GetColorMatrix(tmpColorMatrix, color, GL, ColorMatrix);
                    Get_stdDev_ZScore(color, tmpColorMatrix, stdMatrix, kNeg: 3f, kPos: 7f);
                }
                else
                {
                    string[,] csvdata = new string[ROW * 3 + 4, COL];
                    Get_csv_data(FileList[GL_set.Length * color + GL], ref csvdata);
                    GetColorMatrix(csvdata, color, GL, ColorMatrix);
                    Get_stdDev_ZScore(color, csvdata, stdMatrix, kNeg: 3f, kPos: 7f);
                }
            }

            LvLow = false;
            if (UseRGB_Correction) TransColorCoordinationRGB(ref stdMatrix);
            if (UseW_Correction) LvLow = TransColorCoordination_ForceW(ref stdMatrix, GL);
        }

        public static void GetColorMatrix(string[,] csvdata, int index, int GL, float[,,,] ColorMatrix)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            int total = ROW * COL;

            Parallel.For(0, total, idx =>
            {
                int row = idx / COL;
                int col = idx % COL;

                /*
                if (UseFT)
                {
                    ColorMatrix[row, col, index, 1] = float.Parse(csvdata[row + 2, col]);
                    ColorMatrix[row, col, index, 0] = float.Parse(csvdata[row + ROW + 3, col]);
                }
                else {
                    ColorMatrix[row, col, index, 0] = float.Parse(csvdata[row + 2, col]);
                    ColorMatrix[row, col, index, 1] = float.Parse(csvdata[row + ROW + 3, col]);
                }
                */


                ColorMatrix[row, col, index, 1] = float.Parse(csvdata[row + 2, col]);
                ColorMatrix[row, col, index, 0] = float.Parse(csvdata[row + ROW + 3, col]);



                ColorMatrix[row, col, index, 2] = float.Parse(csvdata[row + (2 * ROW) + 4, col]);
                ColorMatrix[row, col, index, 3] = ColorMatrix[row, col, index, 0] / (ColorMatrix[row, col, index, 0] + ColorMatrix[row, col, index, 1] + ColorMatrix[row, col, index, 2]);
                ColorMatrix[row, col, index, 4] = ColorMatrix[row, col, index, 1] / (ColorMatrix[row, col, index, 0] + ColorMatrix[row, col, index, 1] + ColorMatrix[row, col, index, 2]);
                ColorMatrix[row, col, index, 5] = 1 - ColorMatrix[row, col, index, 3] - ColorMatrix[row, col, index, 4];
            });
        }

        public static void RemapLICdata(string[,] LICdata, ref string[,] RVSdata, int ft)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];

            var index = 0;
            if (ft == 0) index = 1;
            else if (ft == 1) index = 0;
            else index = 2;

            var str = index * (ROW + 1) + 1;

            for (int row = 0; row < ROW; row++)
                for (int col = 0; col < COL; col++)
                    RVSdata[row + str + 1, col] = LICdata[row, col];
        }

        public static void Get_stdDev_ZScore(int index, string[,] csvdata, float[,] stdMatrix, float kNeg = 3f, float kPos = 7f)
        {
            int ROW = ResolutionWH[0];
            int COL = ResolutionWH[1];

            int X_addr = ROW + 3;
            int Y_addr = 2;
            int Z_addr = (2 * ROW) + 4;

            const int regionWidth = 100;
            const int regionHeight = 100;

            int regionXoffset = 0;
            int regionYoffset = 0;

            int regionStartX = (COL / 2) - (regionWidth / 2) + regionXoffset;
            int regionStartY = (ROW / 2) - (regionHeight / 2) + regionYoffset;
            int regionPixelCount = regionWidth * regionHeight;

            double sumX = 0.0, sumY = 0.0, sumZ = 0.0;

            for (int i = 0; i < regionHeight; i++)
            {
                int rowX = regionStartY + X_addr + i;
                int rowY = regionStartY + Y_addr + i;
                int rowZ = regionStartY + Z_addr + i;

                for (int j = 0; j < regionWidth; j++)
                {
                    int col = regionStartX + j;
                    sumX += float.Parse(csvdata[rowX, col]);
                    sumY += float.Parse(csvdata[rowY, col]);
                    sumZ += float.Parse(csvdata[rowZ, col]);
                }
            }

            float X_mean = (float)(sumX / regionPixelCount);
            float Y_mean = (float)(sumY / regionPixelCount);
            float Z_mean = (float)(sumZ / regionPixelCount);

            double varX = 0.0, varY = 0.0, varZ = 0.0;

            for (int i = 0; i < regionHeight; i++)
            {
                int rowX = regionStartY + X_addr + i;
                int rowY = regionStartY + Y_addr + i;
                int rowZ = regionStartY + Z_addr + i;

                for (int j = 0; j < regionWidth; j++)
                {
                    int col = regionStartX + j;
                    varX += Math.Pow(float.Parse(csvdata[rowX, col]) - X_mean, 2);
                    varY += Math.Pow(float.Parse(csvdata[rowY, col]) - Y_mean, 2);
                    varZ += Math.Pow(float.Parse(csvdata[rowZ, col]) - Z_mean, 2);
                }
            }

            float X_stdDev = (float)Math.Sqrt(varX / regionPixelCount);
            float Y_stdDev = (float)Math.Sqrt(varY / regionPixelCount);
            float Z_stdDev = (float)Math.Sqrt(varZ / regionPixelCount);

            double accX = 0.0, accY = 0.0, accZ = 0.0;
            int n = 0;

            for (int row = 0; row < ROW; row++)
            {
                int rowX = row + X_addr;
                int rowY = row + Y_addr;
                int rowZ = row + Z_addr;

                for (int col = 0; col < COL; col++)
                {
                    float X_val = float.Parse(csvdata[rowX, col]);
                    float Y_val = float.Parse(csvdata[rowY, col]);
                    float Z_val = float.Parse(csvdata[rowZ, col]);

                    float zX = (X_stdDev > 0f) ? (X_val - X_mean) / X_stdDev : 0f;
                    float zY = (Y_stdDev > 0f) ? (Y_val - Y_mean) / Y_stdDev : 0f;
                    float zZ = (Z_stdDev > 0f) ? (Z_val - Z_mean) / Z_stdDev : 0f;

                    bool isXValid = (zX >= -kNeg) && (zX <= kPos);
                    bool isYValid = (zY >= -kNeg) && (zY <= kPos);
                    bool isZValid = (zZ >= -kNeg) && (zZ <= kPos);

                    if (isXValid && isYValid && isZValid && Y_val > 0.05f)
                    {
                        accX += X_val;
                        accY += Y_val;
                        accZ += Z_val;
                        n++;
                    }
                }
            }

            if (n == 0)
            {
                for (int i = 0; i < 6; i++) stdMatrix[index, i] = 0;
                return;
            }

            float X_std = (float)(accX / n);
            float Y_std = (float)(accY / n);
            float Z_std = (float)(accZ / n);
            float XYZ_sum = X_std + Y_std + Z_std;

            stdMatrix[index, 0] = X_std;
            stdMatrix[index, 1] = Y_std;
            stdMatrix[index, 2] = Z_std;
            stdMatrix[index, 3] = X_std / XYZ_sum;
            stdMatrix[index, 4] = Y_std / XYZ_sum;
            stdMatrix[index, 5] = 1f - stdMatrix[index, 3] - stdMatrix[index, 4];
        }

        public static bool TransColorCoordination_ForceW(ref float[,] stdMatrix, int GL)
        {
            bool LvLow = false;
            float Tar_x = Tar_Wx, Tar_y = Tar_Wy;
            float Tar_z = 1 - Tar_x - Tar_y;

            float WY;
            if (UseLUM_Correction)
                WY = GetGL_LUM(GL);
            else
                WY = stdMatrix[0, 1] + stdMatrix[1, 1] + stdMatrix[2, 1];

            float WX = Tar_x * WY / Tar_y;
            float WZ = Tar_z * WY / Tar_y;

            var M = Matrix<float>.Build.DenseOfArray(new float[,]
            {
                { stdMatrix[0, 0], stdMatrix[1, 0], stdMatrix[2, 0] },
                { stdMatrix[0, 1], stdMatrix[1, 1], stdMatrix[2, 1] },
                { stdMatrix[0, 2], stdMatrix[1, 2], stdMatrix[2, 2] }
            });

            var target = Vector<float>.Build.Dense(new float[] { WX, WY, WZ });
            var weights = M.Solve(target);

            for (int i = 0; i < 3; i++)
            {
                stdMatrix[i, 0] = stdMatrix[i, 0] * weights[i];
                stdMatrix[i, 1] = stdMatrix[i, 1] * weights[i];
                stdMatrix[i, 2] = stdMatrix[i, 2] * weights[i];
            }

            return LvLow;
        }

        public static void TransColorCoordinationRGB(ref float[,] stdMatrix)
        {
            float Xn, Zn;
            for (int i = 0; i < 3; i++)
            {
                Xn = Tar_RGB[i, 0] / Tar_RGB[i, 1] * stdMatrix[i, 1] / stdMatrix[i, 0];
                Zn = (1 - Tar_RGB[i, 0] - Tar_RGB[i, 1]) / Tar_RGB[i, 1] * stdMatrix[i, 1] / stdMatrix[i, 2];

                stdMatrix[i, 0] = stdMatrix[i, 0] * Xn;
                stdMatrix[i, 1] = stdMatrix[i, 1];
                stdMatrix[i, 2] = stdMatrix[i, 2] * Zn;
                stdMatrix[i, 3] = stdMatrix[i, 0] / (stdMatrix[i, 0] + stdMatrix[i, 1] + stdMatrix[i, 2]);
                stdMatrix[i, 4] = stdMatrix[i, 1] / (stdMatrix[i, 0] + stdMatrix[i, 1] + stdMatrix[i, 2]);
                stdMatrix[i, 5] = 1 - stdMatrix[i, 3] - stdMatrix[i, 4];
            }
        }

        public static float GetGL_LUM(int GL)
        {
            double Tar_GL = double.Parse(GL_set[GL]);
            double Tar_GL_NF = Tar_GL / 255.0;
            double Curve = 2.0;
            double Tar_LUM = Max_LUM * Math.Pow(Tar_GL_NF, Curve);
            return (float)Tar_LUM;
        }

        public static float[,,,] ComputeT(float[,,,] CM, float[,] std, int ROW, int COL)
        {
            float[,,,] T = new float[ROW, COL, 3, 3];
            int total = ROW * COL;

            Parallel.For(0, total, idx =>
            {
                int row = idx / COL;
                int col = idx % COL;

                float delta = (CM[row, col, 0, 3] * CM[row, col, 1, 4] * CM[row, col, 2, 5] + CM[row, col, 1, 3] * CM[row, col, 2, 4] * CM[row, col, 0, 5] + CM[row, col, 2, 3] * CM[row, col, 1, 5] * CM[row, col, 0, 4]) - (CM[row, col, 2, 3] * CM[row, col, 1, 4] * CM[row, col, 0, 5] + CM[row, col, 1, 3] * CM[row, col, 0, 4] * CM[row, col, 2, 5] + CM[row, col, 0, 3] * CM[row, col, 1, 5] * CM[row, col, 2, 4]);

                for (int tcol = 0; tcol < 3; tcol++)
                {
                    float det1 = (std[tcol, 3] * CM[row, col, 1, 4] * CM[row, col, 2, 5] + CM[row, col, 1, 3] * CM[row, col, 2, 4] * std[tcol, 5] + CM[row, col, 2, 3] * CM[row, col, 1, 5] * std[tcol, 4]) - (CM[row, col, 2, 3] * CM[row, col, 1, 4] * std[tcol, 5] + CM[row, col, 1, 3] * std[tcol, 4] * CM[row, col, 2, 5] + std[tcol, 3] * CM[row, col, 1, 5] * CM[row, col, 2, 4]);
                    float coef1 = (std[tcol, 1] / std[tcol, 4]) / (CM[row, col, 0, 1] / CM[row, col, 0, 4]);
                    T[row, col, 0, tcol] = coef1 * det1 / delta;

                    float det2 = (CM[row, col, 0, 3] * std[tcol, 4] * CM[row, col, 2, 5] + std[tcol, 3] * CM[row, col, 2, 4] * CM[row, col, 0, 5] + CM[row, col, 2, 3] * std[tcol, 5] * CM[row, col, 0, 4]) - (CM[row, col, 2, 3] * std[tcol, 4] * CM[row, col, 0, 5] + std[tcol, 3] * CM[row, col, 0, 4] * CM[row, col, 2, 5] + CM[row, col, 0, 3] * std[tcol, 5] * CM[row, col, 2, 4]);
                    float coef2 = (std[tcol, 1] / std[tcol, 4]) / (CM[row, col, 1, 1] / CM[row, col, 1, 4]);
                    T[row, col, 1, tcol] = coef2 * det2 / delta;

                    float det3 = (CM[row, col, 0, 3] * CM[row, col, 1, 4] * std[tcol, 5] + CM[row, col, 1, 3] * std[tcol, 4] * CM[row, col, 0, 5] + std[tcol, 3] * CM[row, col, 1, 5] * CM[row, col, 0, 4]) - (std[tcol, 3] * CM[row, col, 1, 4] * CM[row, col, 0, 5] + CM[row, col, 1, 3] * CM[row, col, 0, 4] * std[tcol, 5] + CM[row, col, 0, 3] * CM[row, col, 1, 5] * std[tcol, 4]);
                    float coef3 = (std[tcol, 1] / std[tcol, 4]) / (CM[row, col, 2, 1] / CM[row, col, 2, 4]);
                    T[row, col, 2, tcol] = coef3 * det3 / delta;
                }
            });

            return T;
        }

        public static float[,,,] ComputeCompLv(int GL, float[,,,] LvMatrix, float[,,,] TMatrix)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] CompLv = new float[ROW, COL, 3, 3];
            int total = ROW * COL * 3 * 3;

            int indexGL = 0;
            if (GL == 0) indexGL = 0;
            else if (GL == 6) indexGL = 2;
            else indexGL = 1;

            Parallel.For(0, total, idx =>
            {
                int tmp = idx;
                int color = tmp % 3; tmp /= 3;
                int ColorIndex = tmp % 3; tmp /= 3;
                int col = tmp % COL;
                int row = tmp / COL;

                double TMtmp = TMatrix[row, col, ColorIndex, color];
                if (Double.IsNaN(TMtmp)) { TMtmp = 0; TMatrix[row, col, ColorIndex, color] = 0; }

                double LMtmp = LvMatrix[row, col, ColorIndex, indexGL];
                double Lvtmp = LMtmp * TMtmp;
                CompLv[row, col, color, ColorIndex] = (float)Lvtmp;
            });
            return CompLv;
        }

        public static float[,,] ComputeCompLvW(int GL, float[,,,] LvMatrix, float[,,,] TMatrix)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,] CompLv = new float[ROW, COL, 3];
            int total = ROW * COL;

            int indexGL = 0;
            if (GL == 0) indexGL = 0;
            else if (GL == 6) indexGL = 2;
            else indexGL = 1;

            Parallel.For(0, total, idx =>
            {
                int row = idx / COL;
                int col = idx % COL;

                for (int ColorIndex = 0; ColorIndex < 3; ColorIndex++)
                {
                    double sum = 0;
                    for (int color = 0; color < 3; color++)
                    {
                        if (Double.IsNaN(TMatrix[row, col, ColorIndex, color]))
                            TMatrix[row, col, ColorIndex, color] = 0;

                        double LMtmp = LvMatrix[row, col, ColorIndex, indexGL];
                        double TMtmp = TMatrix[row, col, ColorIndex, color];
                        sum += LMtmp * TMtmp;
                    }
                    CompLv[row, col, ColorIndex] = (float)sum;
                }
            });
            return CompLv;
        }

        public static void FitGammaCurve(ref double a, ref double gamma, double[] GL, double[] Lv)
        {
            int N = GL.Length;
            List<double> xLog = new List<double>();
            List<double> yLog = new List<double>();

            for (int i = 0; i < N; i++)
            {
                double x = GL[i] / 255.0;
                double y = Lv[i];
                if (x > 0 && y > 0) { xLog.Add(Math.Log(x)); yLog.Add(Math.Log(y)); }
            }

            double sumX = xLog.Sum();
            double sumY = yLog.Sum();
            double sumXX = xLog.Select(x => x * x).Sum();
            double sumXY = xLog.Zip(yLog, (x, y) => x * y).Sum();
            int count = xLog.Count;

            gamma = (count * sumXY - sumX * sumY) / (count * sumXX - sumX * sumX);
            double ln_a = (sumY - gamma * sumX) / count;
            a = Math.Exp(ln_a);
        }

        private static float[,,,] GetCompGLMinus(float[,,,] LvMatrix, float[,,,] CompLv, bool LvLow, int GL)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] CompGL = new float[ROW, COL, 3, 3];

            int indexStr = 0;
            if (GL == 0) indexStr = 0;
            else if (GL == 6) indexStr = 4;
            else indexStr = GL - 1;

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    double[] xValue = new double[3];
                    double[] yValue = new double[3];

                    for (int colorIndex = 0; colorIndex < colorCode.Length; colorIndex++)
                    {
                        for (int index = 0; index < 3; index++)
                        {
                            xValue[index] = LvMatrix[row, col, colorIndex, index];
                            yValue[index] = Int32.Parse(GL_set[indexStr + index]);
                        }

                        for (int color = 0; color < colorCode.Length; color++)
                        {
                            double inputValue = CompLv[row, col, color, colorIndex];
                            double interpolatedValue = 0;

                            if (inputValue < 0)
                            {
                                interpolatedValue = 0;
                            }
                            else
                            {
                                if (UseLinear)
                                {
                                    IInterpolation interpolation = LinearSpline.Interpolate(xValue, yValue);
                                    interpolatedValue = interpolation.Interpolate(inputValue);
                                }
                                else
                                {
                                    double a = 0, gamma = 0;
                                    FitGammaCurve(ref a, ref gamma, yValue, xValue);
                                    double normalized = Math.Pow(inputValue / a, 1.0 / gamma);
                                    interpolatedValue = normalized * 255.0;
                                }

                                if (Double.IsNaN(interpolatedValue))
                                    interpolatedValue = 0;
                                else if (Double.IsInfinity(interpolatedValue))
                                    interpolatedValue = yValue[2];
                            }
                            CompGL[row, col, color, colorIndex] = (float)interpolatedValue;
                        }
                    }
                }
            }

            return CompGL;
        }

        private static float[,,] GetCompGLWMinus(float[,,,] LvMatrix, float[,,] CompLv, bool LvLow, int GL)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,] CompGL = new float[ROW, COL, 3];

            int indexStr = 0;
            if (GL == 0) indexStr = 0;
            else if (GL == 6) indexStr = 4;
            else indexStr = GL - 1;

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    double[] xValue = new double[3];
                    double[] yValue = new double[3];

                    for (int colorIndex = 0; colorIndex < colorCode.Length; colorIndex++)
                    {
                        for (int index = 0; index < 3; index++)
                        {
                            xValue[index] = LvMatrix[row, col, colorIndex, index];
                            yValue[index] = Int32.Parse(GL_set[indexStr + index]);
                        }

                        IInterpolation interpolation = LinearSpline.Interpolate(xValue, yValue);

                        double inputValue = CompLv[row, col, colorIndex];
                        double interpolatedValue;

                        if (inputValue < 0)
                        {
                            interpolatedValue = 0;
                        }
                        else
                        {
                            double a = 0, gamma = 0;
                            FitGammaCurve(ref a, ref gamma, yValue, xValue);
                            double normalized = Math.Pow(inputValue / a, 1.0 / gamma);
                            interpolatedValue = normalized * 255.0;
                        }

                        if (Double.IsNaN(interpolatedValue))
                            interpolatedValue = 0;
                        else if (Double.IsInfinity(interpolatedValue))
                            interpolatedValue = yValue[2];

                        if (LvLow)
                            CompGL[row, col, colorIndex] = (float)interpolatedValue * 0.8f;
                        else
                            CompGL[row, col, colorIndex] = (float)interpolatedValue;
                    }
                }
            }

            return CompGL;
        }

        private static void OutputGLcsv(int GL, float[,,,] CompGL, string CSV_FolderPath)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            for (int color = 0; color < colorCode.GetLength(0); color++)
            {
                for (int colorIndex = 0; colorIndex < colorCode.GetLength(0); colorIndex++)
                {
                    var pathFile = CSV_FolderPath + "\\GL" + GL_set[GL] + colorCode[color] + colorCode[colorIndex] + ".csv";
                    try
                    {
                        var file = new StreamWriter(pathFile);
                        for (int row = 0; row < ROW; row++)
                        {
                            for (int col = 0; col < COL; col++)
                            {
                                file.Write("{0}", CompGL[row, col, color, colorIndex]);
                                if (col != CompGL.GetLength(1) - 1) file.Write(",");
                            }
                            file.WriteLine("");
                        }
                        file.Flush(); file.Close();
                    }
                    catch (Exception ex) { Console.WriteLine(ex.Message); }
                }
            }
        }

        private static void OutputGLWcsv(int GL, float[,,] CompGL, string CSV_FolderPath)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            for (int colorIndex = 0; colorIndex < colorCode.GetLength(0); colorIndex++)
            {
                var pathFile = CSV_FolderPath + "\\GL" + GL_set[GL] + "W" + colorCode[colorIndex] + ".csv";
                try
                {
                    var file = new StreamWriter(pathFile);
                    for (int row = 0; row < ROW; row++)
                    {
                        for (int col = 0; col < COL; col++)
                        {
                            file.Write("{0}", CompGL[row, col, colorIndex]);
                            if (col != CompGL.GetLength(1) - 1) file.Write(",");
                        }
                        file.WriteLine("");
                    }
                    file.Flush(); file.Close();
                }
                catch (Exception ex) { Console.WriteLine(ex.Message); }
            }
        }

        private static void OutputStd_format(string Std_FolderPath)
        {
            for (int colorIndex = 0; colorIndex < colorCode.GetLength(0); colorIndex++)
            {
                var pathFile = Std_FolderPath + "\\" + colorCode[colorIndex] + "_std.csv";
                try
                {
                    var file = new StreamWriter(pathFile);
                    string[] title = { "GL", "X", "Y", "Z", "x", "y", "z" };
                    file.WriteLine(string.Join(",", title));
                    file.Flush(); file.Close();
                }
                catch (Exception ex) { Console.WriteLine(ex.Message); }
            }
        }

        private static void OutputStd(int GL, float[,] CMstd, string Std_FolderPath)
        {
            for (int colorIndex = 0; colorIndex < colorCode.GetLength(0); colorIndex++)
            {
                var pathFile = Std_FolderPath + "\\" + colorCode[colorIndex] + "_std.csv";
                try
                {
                    var file = new StreamWriter(pathFile, true);
                    file.Write(GL_set[GL] + ",");
                    for (int index = 0; index < 6; index++)
                    {
                        file.Write("{0}", CMstd[colorIndex, index]);
                        if (index != CMstd.GetLength(1) - 1) file.Write(",");
                    }
                    file.WriteLine("");
                    file.Flush(); file.Close();
                }
                catch (Exception ex) { Console.WriteLine(ex.Message); }
            }
        }

        public static void BmpOutProcess(int GL, float[,,,] CompGL, float[,,] CompGLW, string BMP_FolderPath)
        {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            int width = LocalWH[0] * (LocalAddr[0] + COL);
            int height = LocalWH[1] * (LocalAddr[1] + ROW);

            Bitmap[] bitmaps = new Bitmap[4];
            BitmapData[] bitmapData = new BitmapData[4];
            IntPtr[] ptrs = new IntPtr[4];
            byte[][] buffers = new byte[4][];

            for (int i = 0; i < 4; i++)
            {
                bitmaps[i] = new Bitmap(width, height, PixelFormat.Format24bppRgb);
                bitmapData[i] = bitmaps[i].LockBits(new Rectangle(0, 0, width, height),
                                                     ImageLockMode.WriteOnly,
                                                     PixelFormat.Format24bppRgb);
                ptrs[i] = bitmapData[i].Scan0;
                buffers[i] = new byte[bitmapData[i].Stride * height];
            }

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    for (int pixelH = 0; pixelH < LocalWH[1]; pixelH++)
                    {
                        for (int pixelW = 0; pixelW < LocalWH[0]; pixelW++)
                        {
                            int x = (LocalAddr[0] + col) * LocalWH[0] + pixelW;
                            int y = (LocalAddr[1] + row) * LocalWH[1] + pixelH;
                            int stride = bitmapData[0].Stride;
                            int offset = y * stride + x * 3;

                            byte Clamp(float v) => (byte)Math.Max(0, Math.Min(255, v));

                            byte WR = Clamp(CompGLW[row, col, 0]);
                            byte WG = Clamp(CompGLW[row, col, 1]);
                            byte WB = Clamp(CompGLW[row, col, 2]);

                            byte RR = Clamp(CompGL[row, col, 0, 0]);
                            byte RG = Clamp(CompGL[row, col, 0, 1]);
                            byte RB = Clamp(CompGL[row, col, 0, 2]);

                            byte GR = Clamp(CompGL[row, col, 1, 0]);
                            byte GG = Clamp(CompGL[row, col, 1, 1]);
                            byte GB = Clamp(CompGL[row, col, 1, 2]);

                            byte BR = Clamp(CompGL[row, col, 2, 0]);
                            byte BG = Clamp(CompGL[row, col, 2, 1]);
                            byte BB = Clamp(CompGL[row, col, 2, 2]);

                            buffers[0][offset + 0] = WB; buffers[0][offset + 1] = WG; buffers[0][offset + 2] = WR;
                            buffers[1][offset + 0] = RB; buffers[1][offset + 1] = RG; buffers[1][offset + 2] = RR;
                            buffers[2][offset + 0] = GB; buffers[2][offset + 1] = GG; buffers[2][offset + 2] = GR;
                            buffers[3][offset + 0] = BB; buffers[3][offset + 1] = BG; buffers[3][offset + 2] = BR;
                        }
                    }
                }
            }

            for (int i = 0; i < 4; i++)
            {
                Marshal.Copy(buffers[i], 0, ptrs[i], buffers[i].Length);
                bitmaps[i].UnlockBits(bitmapData[i]);
            }

            bitmaps[0].Save($"{BMP_FolderPath}\\W{GL_set[GL]}.bmp", ImageFormat.Bmp);
            bitmaps[1].Save($"{BMP_FolderPath}\\R{GL_set[GL]}.bmp", ImageFormat.Bmp);
            bitmaps[2].Save($"{BMP_FolderPath}\\G{GL_set[GL]}.bmp", ImageFormat.Bmp);
            bitmaps[3].Save($"{BMP_FolderPath}\\B{GL_set[GL]}.bmp", ImageFormat.Bmp);

            for (int i = 0; i < 4; i++) bitmaps[i].Dispose();
        }

































        //----------------------------------------------------------------------
        // 32位元加法 CheckSum
        //----------------------------------------------------------------------
        static uint UpdateCheckSum(uint currentSum, byte[] data, int length)
        {
            // 使用 unchecked 允許自動溢位（超過 0xFFFFFFFF 後自動從 0 開始）
            unchecked
            {
                for (int i = 0; i < length; i++)
                {
                    currentSum += data[i];
                }
            }
            return currentSum;
        }


        public static byte[] Uart_bin_Main(string FolderPath, string portName)
        {
            
            SerialPort mySerialPort = null;
            byte[] rxBytes = new byte[2];

            string baseDir_uart = FolderPath + "\\";   // 定義三組路徑        路徑後面+"\"
            
            string filePath = Path.Combine(baseDir_uart, "test.bin");   //string filePath = "123.bin";

            using (mySerialPort = new SerialPort(portName, baudRate_3M, Parity.None, 8, StopBits.One))  //////////////    baudRate_3M       //////////////
            {
                mySerialPort.WriteBufferSize = 65536;
                mySerialPort.WriteTimeout = 5000;
                mySerialPort.ReadTimeout = 300000;////

                try
                {
                    if (!File.Exists(filePath)) { Console.WriteLine($"[錯誤] 找不到檔案: {filePath}");  }

                    mySerialPort.Open();
                    Console.Write($"   === {portName} ===");
                    Console.WriteLine($"bin已開啟傳輸 {portName}，速率: {baudRate_3M} bps");

                    FileInfo fileInfo = new FileInfo(filePath);
                    long totalBytes = fileInfo.Length;

                    byte[] buffer = new byte[8192];

                        //Console.WriteLine($"\n========== Round======");

                        long bytesSent = 0;

                        Stopwatch sw = new Stopwatch();
                        sw.Start();

                        // CheckSum 初始化為 0
                        uint checkSum = 0;

                        using (FileStream fs = new FileStream(filePath, FileMode.Open, FileAccess.Read))
                        {
                            int bytesRead;

                            while ((bytesRead = fs.Read(buffer, 0, buffer.Length)) > 0)
                            {
                                // UART 傳送
                                mySerialPort.Write(buffer, 0, bytesRead);

                                // CheckSum 更新 (加法累加)
                                checkSum = UpdateCheckSum(checkSum, buffer, bytesRead);

                                bytesSent += bytesRead;
                            }
                        }

                        // 確保資料送出
                        mySerialPort.BaseStream.Flush();

                        // CheckSum 傳送 (4個位元組)
                        byte[] checksumBytes = BitConverter.GetBytes(checkSum);
                        mySerialPort.Write(checksumBytes, 0, checksumBytes.Length);
                        mySerialPort.BaseStream.Flush();

                        // ── 2. 收 2 Bytes ──────────────────────────────────────
                        int totalReceived = 0;
                        while (totalReceived < 2)
                        {
                            int received = mySerialPort.Read(rxBytes, totalReceived, 2 - totalReceived);
                            totalReceived += received;
                        }
                        Console.Write($"   === {portName} ===");
                        Console.WriteLine($"[RX] 收到 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
            
                        sw.Stop();
                        Console.Write($"   === {portName} ===");
                        Console.Write($" CheckSum = 0x{checkSum:X8}");
                        Console.WriteLine($" [完成] 用時: {sw.Elapsed.TotalSeconds:F2} 秒");
                        //Console.WriteLine($"平均速度: " + $"{(totalBytes / 1024.0 / sw.Elapsed.TotalSeconds):F2} KB/s");
                        Thread.Sleep(100);

                        return rxBytes;
                    
                }
                catch (TimeoutException)
                {
                    Console.Write($"   === {portName} ===");
                    Console.Write($"[RX] 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                    Console.WriteLine("     [錯誤] UART 傳輸超時");
                    return null;
                }
                catch (Exception ex)
                {
                    Console.Write($"   === {portName} ===");
                    Console.Write($"[RX] 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                    Console.WriteLine("     [錯誤] " + ex.Message);
                    return null;
                }
                finally
                {
                    // 確保資源一定被回收
                    if (mySerialPort != null)
                    {
                        if (mySerialPort.IsOpen)
                            mySerialPort.Close();

                        mySerialPort.Dispose();
                        mySerialPort = null;
                    }
                }
            }
            //return null;
           
        }


        public static byte[] Uart_bin_Main_DG(string FolderPath, string portName)
        {

            SerialPort mySerialPort = null;
            byte[] rxBytes = new byte[2];

            string baseDir_uart = FolderPath + "\\";   // 定義三組路徑        路徑後面+"\"

            string filePath = Path.Combine(baseDir_uart, "DG.bin");   //string filePath = "123.bin";

            using (mySerialPort = new SerialPort(portName, baudRate, Parity.None, 8, StopBits.One))
            {
                mySerialPort.WriteBufferSize = 65536;
                mySerialPort.WriteTimeout = 5000;
                mySerialPort.ReadTimeout = 300000;////

                try
                {
                    if (!File.Exists(filePath)) { Console.WriteLine($"[錯誤] 找不到檔案: {filePath}"); }

                    mySerialPort.Open();
                    Console.Write($"   === {portName} ===");
                    Console.WriteLine($"bin已開啟傳輸 {portName}，速率: {baudRate} bps");

                    FileInfo fileInfo = new FileInfo(filePath);
                    long totalBytes = fileInfo.Length;

                    byte[] buffer = new byte[8192];

                    //Console.WriteLine($"\n========== Round======");

                    long bytesSent = 0;

                    Stopwatch sw = new Stopwatch();
                    sw.Start();

                    // CheckSum 初始化為 0
                    uint checkSum = 0;

                    using (FileStream fs = new FileStream(filePath, FileMode.Open, FileAccess.Read))
                    {
                        int bytesRead;

                        while ((bytesRead = fs.Read(buffer, 0, buffer.Length)) > 0)
                        {
                            // UART 傳送
                            mySerialPort.Write(buffer, 0, bytesRead);

                            // CheckSum 更新 (加法累加)
                            checkSum = UpdateCheckSum(checkSum, buffer, bytesRead);

                            bytesSent += bytesRead;
                        }
                    }

                    // 確保資料送出
                    mySerialPort.BaseStream.Flush();

                    // CheckSum 傳送 (4個位元組)
                    byte[] checksumBytes = BitConverter.GetBytes(checkSum);
                    mySerialPort.Write(checksumBytes, 0, checksumBytes.Length);
                    mySerialPort.BaseStream.Flush();

                    // ── 2. 收 2 Bytes ──────────────────────────────────────
                    int totalReceived = 0;
                    while (totalReceived < 2)
                    {
                        int received = mySerialPort.Read(rxBytes, totalReceived, 2 - totalReceived);
                        totalReceived += received;
                    }
                    Console.Write($"   === {portName} ===");
                    Console.WriteLine($"[RX] 收到 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");

                    sw.Stop();
                    Console.Write($"   === {portName} ===");
                    Console.Write($" CheckSum = 0x{checkSum:X8}");
                    Console.WriteLine($" [完成] 用時: {sw.Elapsed.TotalSeconds:F2} 秒");
                    //Console.WriteLine($"平均速度: " + $"{(totalBytes / 1024.0 / sw.Elapsed.TotalSeconds):F2} KB/s");
                    Thread.Sleep(100);

                    return rxBytes;

                }
                catch (TimeoutException)
                {
                    Console.Write($"   === {portName} ===");
                    Console.Write($"[RX] 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                    Console.WriteLine("     [錯誤] UART 傳輸超時");
                    return null;
                }
                catch (Exception ex)
                {
                    Console.Write($"   === {portName} ===");
                    Console.Write($"[RX] 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                    Console.WriteLine("     [錯誤] " + ex.Message);
                    return null;
                }
                finally
                {
                    // 確保資源一定被回收
                    if (mySerialPort != null)
                    {
                        if (mySerialPort.IsOpen)
                            mySerialPort.Close();

                        mySerialPort.Dispose();
                        mySerialPort = null;
                    }
                }
            }
            //return null;

        }

        public static byte[] UART_cmdTXRX(string portName, byte addr, byte value)
        {
            SerialPort sp;
            lock (_dictLock)
            {
                if (!_ports.TryGetValue(portName, out sp) || sp == null || !sp.IsOpen)
                {
                    Console.WriteLine($"   === {portName} === UART 尚未開啟");
                    throw new Exception("UART 尚未開啟");
                }
            }

            lock (sp) // 序列化同一個 port 的 TX+RX，避免自己跟自己的下一次呼叫交錯
            {
                byte[] rxBytes = { 0x00, 0x00 };
                try
                {
                    byte[] txBytes = { addr, value };
                    sp.Write(txBytes, 0, txBytes.Length);
                    Console.WriteLine($"   === {portName} === [TX] 0x{txBytes[0]:X2} 0x{txBytes[1]:X2}");

                    int totalReceived = 0;
                    while (totalReceived < 2)
                        totalReceived += sp.Read(rxBytes, totalReceived, 2 - totalReceived);

                    Console.WriteLine($"   === {portName} === [RX] 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                    return rxBytes;
                }
                catch (TimeoutException)
                {
                    Console.WriteLine($"   === {portName} === [錯誤] UART 傳輸超時");
                    return rxBytes;
                }
                catch (Exception ex)
                {
                    Console.WriteLine($"   === {portName} === [錯誤] {ex.Message}");
                    return rxBytes;
                }
            }
        }




        public static byte[] UART_cmdTXRX_4B(string portName, byte addr, byte value, byte value2, byte value3)
        {                                                                     //R           G            B
            SerialPort sp;
            lock (_dictLock)
            {
                if (!_ports.TryGetValue(portName, out sp) || sp == null || !sp.IsOpen)
                {
                    Console.WriteLine($"   === {portName} === UART 尚未開啟");
                    throw new Exception("UART 尚未開啟");
                }
            }

            lock (sp) // 序列化同一個 port 的 TX+RX，避免自己跟自己的下一次呼叫交錯
            {
                byte[] rxBytes = { 0x00, 0x00 , 0x00, 0x00 };
                try
                {
                    byte[] txBytes = { addr, value, value2, value3 };
                    sp.Write(txBytes, 0, txBytes.Length);
                    Console.WriteLine($"   === {portName} === [TX] 0x{txBytes[0]:X2}      0x{txBytes[1]:X2}      0x{txBytes[2]:X2}      0x{txBytes[3]:X2}");

                    int totalReceived = 0;
                    while (totalReceived < 4)
                        totalReceived += sp.Read(rxBytes, totalReceived, 4 - totalReceived);

                    Console.WriteLine($"   === {portName} === [RX] 0x{rxBytes[0]:X2}      0x{rxBytes[1]:X2}      0x{rxBytes[2]:X2}      0x{rxBytes[3]:X2}            ");
                    return rxBytes;
                }
                catch (TimeoutException)
                {
                    Console.WriteLine($"   === {portName} === [錯誤] UART 傳輸超時");
                    return rxBytes;
                }
                catch (Exception ex)
                {
                    Console.WriteLine($"   === {portName} === [錯誤] {ex.Message}");
                    return rxBytes;
                }
            }
        }




        public static void UART_cmd_TX(string portName, byte addr, byte value)
        {
            SerialPort sp;
            lock (_dictLock)
            {
                if (!_ports.TryGetValue(portName, out sp) || sp == null || !sp.IsOpen)
                {
                    Console.WriteLine($"   === {portName} === UART 尚未開啟");
                    throw new Exception("UART 尚未開啟");
                }
            }

            lock (sp)
            {
                try
                {
                    byte[] txBytes = { addr, value };
                    sp.Write(txBytes, 0, txBytes.Length);
                    Console.WriteLine($"   === {portName} === [TX] 0x{txBytes[0]:X2} 0x{txBytes[1]:X2}");                 
                }
                catch (Exception ex)
                {
                    Console.WriteLine($"   === {portName} === [錯誤] {ex.Message}");                  
                }
            }

        }











        public bool UART_Open(string portName)
        {
            lock (_dictLock)
            {
                try
                {
                    if (_ports.TryGetValue(portName, out var existing) && existing != null && existing.IsOpen)
                        return true;

                    var sp = new SerialPort(portName, baudRate, Parity.None, 8, StopBits.One);
                    sp.WriteBufferSize = 65536;
                    sp.WriteTimeout = 5000;
                    sp.ReadTimeout = 300000;
                    sp.Open();

                    _ports[portName] = sp;
                    //Console.WriteLine($"=== {portName} === Open Success {baudRate} bps");
                    return true;
                }
                catch (Exception ex)
                {
                    Console.WriteLine($"=== {portName} === Open Failed : {ex.Message}");
                    return false;
                }
            }
        }

        public void UART_Close(string portName)
        {
            lock (_dictLock)
            {
                try
                {
                    if (_ports.TryGetValue(portName, out var sp) && sp != null)
                    {
                        if (sp.IsOpen) sp.Close();
                        sp.Dispose();
                        _ports.Remove(portName);
                        //Console.WriteLine($"   === {portName} === UART Close");
                    }
                }
                catch (Exception ex)
                {
                    Console.WriteLine($"   === {portName} === UART Close Error : {ex.Message}");
                }
            }
        }











        /*
        public static byte[] UART_cmd_RX(string portName)
        {
            SerialPort mySerialPort = null;
            byte[] rxBytes = new byte[2];
            try
            {
                mySerialPort = new SerialPort(portName, baudRate, Parity.None, 8, StopBits.One);
                mySerialPort.WriteBufferSize = 65536;
                mySerialPort.ReadTimeout = 300000;///////////////      10000 ms    10sec    ///////////////////////////////////////////////////
                mySerialPort.Open();
                Console.Write($"RX_CMD已開啟 {portName}，速率: {baudRate} bps     ");
                // ── 2. 收 2 Bytes ──────────────────────────────────────          
                int totalReceived = 0;
                while (totalReceived < 2)
                {
                    int received = mySerialPort.Read(rxBytes, totalReceived, 2 - totalReceived);
                    totalReceived += received;
                }
                Console.WriteLine($"[RX] 收到 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                return rxBytes;
            }
            catch (TimeoutException)
            {
                Console.Write($"[RX] 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                Console.WriteLine("     [錯誤] UART 傳輸超時");
                return null;
            }
            catch (Exception ex)
            {
                Console.Write($"[RX] 2 Bytes: 0x{rxBytes[0]:X2} 0x{rxBytes[1]:X2}");
                Console.WriteLine("     [錯誤] " + ex.Message);
                return null;
            }
            finally
            {
                // 確保資源一定被回收
                if (mySerialPort != null)
                {
                    if (mySerialPort.IsOpen)
                        mySerialPort.Close();
                    mySerialPort.Dispose();
                    mySerialPort = null;
                }
            }
        }
        */

        public static int[,] TransposeArray(int[,] input)
        {
            int rows = input.GetLength(0);
            int cols = input.GetLength(1);

            // 建立新陣列
            int[,] result = new int[cols, rows];

            // 執行轉置
            for (int i = 0; i < rows; i++)
            {
                for (int j = 0; j < cols; j++)
                {
                    result[j, i] = input[i, j];
                }
            }

            return result;
        }



    }




    /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


}
