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

    /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


    /// <summary>存放一個CSV檔解析出來的 X / Y / Z 三個矩陣。</summary>
    public class XyzData
    {
        public int Row;
        public int Column;
        public double[,] X;
        public double[,] Y;
        public double[,] Z;
    }

    /// <summary>單一檔案的暗點/CV分析結果。</summary>
    public class DarkPointResult
    {
        public string FileName;
        public int Row;
        public int Column;
        public double Average;
        public double Threshold;
        public int DarkPointCount;
        public double MeanMasked;
        public double StdDevMasked;
        public double CV;
        public int[,] Mask;
    }

    /// <summary>
    /// 暗點/變異係數(CV)分析工具。
    /// 參數: FolderPath (要搜尋的目錄), IdPattern (檔名???部分), multiple (暗點threshold倍率)
    /// </summary>
    public static class DarkPointAnalyzer
    {
        /// <summary>
        /// 搜尋 folderPath 底下符合 R/G/B + idPattern + .csv 的檔案，逐一分析並輸出 Summary.csv 到 folderPath。
        /// </summary>
        /// <param name="folderPath">要搜尋的目錄，例如 @"C:\1036x6601"</param>
        /// <param name="idPattern">檔名??? 部分，例如 "224"、"???"、"*"</param>
        /// <param name="multiple">暗點threshold倍率，例如 0.2 代表平均值的20%</param>
        /// <param name="summaryFileName">輸出的summary檔名，預設 "Summary.csv"</param>
        public static List<DarkPointResult> AnalyzeFolder(
            string folderPath,                  
            string summaryFileName = "Summary.csv")
        {



            string idPattern = "224"; /////////////////////////////////////////////////////////////////////////////////
            double multiple = 0.2;/////////////////////////////////////////////////////////////////////////////////////


            var results = new List<DarkPointResult>();

            if (!Directory.Exists(folderPath))
                throw new DirectoryNotFoundException($"找不到目錄: {folderPath}");

            string[] searchPatterns =
            {
                $"R{idPattern}.csv",
                $"G{idPattern}.csv",
                $"B{idPattern}.csv"
            };

            var paths = new List<string>();
            foreach (var pattern in searchPatterns)
            {
                paths.AddRange(Directory.GetFiles(folderPath, pattern));
            }

            if (paths.Count == 0)
                return results;

            string summaryPath = Path.Combine(folderPath, summaryFileName);
            File.WriteAllText(summaryPath, "FileName,DarkPointCount,CV" + Environment.NewLine);

            foreach (var path in paths)
            {
                var result = ProcessFile(path, multiple);
                if (result == null) continue;

                results.Add(result);

                string line = $"{result.FileName},{result.DarkPointCount},{result.CV.ToString(CultureInfo.InvariantCulture)}";
                File.AppendAllText(summaryPath, line + Environment.NewLine);
            }

            return results;
        }

        /// <summary>分析單一檔案，不寫入summary，供需要單檔處理的呼叫端使用。</summary>
        public static DarkPointResult ProcessFile(string path, double multiple)
        {
            if (!File.Exists(path))
                return null;

            XyzData data = XyzCsvReader.ReadFile(path);

            int row = data.Row;
            int column = data.Column;

            double sum = 0;
            for (int r = 0; r < row; r++)
                for (int c = 0; c < column; c++)
                    sum += data.Y[r, c];

            double average = sum / (row * column);
            double threshold = average * multiple;

            int[,] mask = new int[row, column];
            int countBelowThreshold = 0;
            for (int r = 0; r < row; r++)
            {
                for (int c = 0; c < column; c++)
                {
                    if (data.Y[r, c] < threshold)
                    {
                        mask[r, c] = 0;
                        countBelowThreshold++;
                    }
                    else
                    {
                        mask[r, c] = 1;
                    }
                }
            }

            double sumMasked = 0;
            int countMasked = 0;
            for (int r = 0; r < row; r++)
            {
                for (int c = 0; c < column; c++)
                {
                    if (mask[r, c] == 1)
                    {
                        sumMasked += data.Y[r, c];
                        countMasked++;
                    }
                }
            }
            double meanMasked = countMasked > 0 ? sumMasked / countMasked : 0;

            double sumSqDiff = 0;
            for (int r = 0; r < row; r++)
            {
                for (int c = 0; c < column; c++)
                {
                    if (mask[r, c] == 1)
                    {
                        double diff = data.Y[r, c] - meanMasked;
                        sumSqDiff += diff * diff;
                    }
                }
            }
            double stdDevMasked = countMasked > 0 ? Math.Sqrt(sumSqDiff / countMasked) : 0;
            double cv = meanMasked != 0 ? stdDevMasked / meanMasked : 0;

            return new DarkPointResult
            {
                FileName = Path.GetFileName(path),
                Row = row,
                Column = column,
                Average = average,
                Threshold = threshold,
                DarkPointCount = countBelowThreshold,
                MeanMasked = meanMasked,
                StdDevMasked = stdDevMasked,
                CV = cv,
                Mask = mask
            };
        }
    }

    /// <summary>
    /// 讀取格式如下的CSV檔案：
    ///   第1行： Column,Row,,,          -> 例如 "5,660,,,"
    ///   第2行： X,,,,                  -> 區塊標記
    ///   接下來 Row 行： X 資料 (每行 Column 個數值)
    ///   接著： Y,,,,  再接 Row 行 Y 資料
    ///   接著： Z,,,,  再接 Row 行 Z 資料
    /// </summary>
    internal static class XyzCsvReader
    {
        public static XyzData ReadFile(string path)
        {
            string[] lines = File.ReadAllLines(path);

            string[] header = lines[0].Split(',');
            int column = int.Parse(header[0], CultureInfo.InvariantCulture);
            int row = int.Parse(header[1], CultureInfo.InvariantCulture);

            int idx = 1;

            double[,] x = ReadBlock(lines, ref idx, "X", row, column);
            double[,] y = ReadBlock(lines, ref idx, "Y", row, column);
            double[,] z = ReadBlock(lines, ref idx, "Z", row, column);

            return new XyzData { Row = row, Column = column, X = x, Y = y, Z = z };
        }

        private static double[,] ReadBlock(string[] lines, ref int idx, string marker, int row, int column)
        {
            while (lines[idx].Split(',')[0].Trim() != marker)
                idx++;
            idx++;

            var block = new double[row, column];
            for (int r = 0; r < row; r++)
            {
                string[] fields = lines[idx].Split(',');
                for (int c = 0; c < column; c++)
                    block[r, c] = double.Parse(fields[c], CultureInfo.InvariantCulture);
                idx++;
            }
            return block;
        }
    }

}
