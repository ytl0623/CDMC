using System;
using System.Collections.Generic;
using System.Data;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using CDMC_Lib;
using DMC_Lib;
using Newtonsoft.Json;

namespace Function_test
{    
    public partial class Form1 : Form
    {
        private Bitmap[] bmpR = new Bitmap[7];
        private Bitmap[] bmpG = new Bitmap[7];
        private Bitmap[] bmpB = new Bitmap[7];

        private int[,] R_Index;
        private int[,] G_Index;
        private int[,] B_Index;

        private int[,] R_Rule;
        private int[,] G_Rule;
        private int[,] B_Rule;

        // 從 LUT2.bin 解析回來的 Rule 表
        private int[,] R_Rule_Loaded;
        private int[,] G_Rule_Loaded;
        private int[,] B_Rule_Loaded;

        private int[,] R_Index_Loaded;
        private int[,] G_Index_Loaded;
        private int[,] B_Index_Loaded;
        private int[,] R_Rule_FullLoaded;
        private int[,] G_Rule_FullLoaded;
        private int[,] B_Rule_FullLoaded;

        DMC_function dmc = new DMC_function();

        DateTime firsttime, localDate;

        public Form1()
        {
            var exepath = System.Environment.CurrentDirectory + "\\temp.csv";
            InitializeComponent();

            try
            {
                var file = new StreamReader(exepath);
                string line;
                string[] temp;
                short count = 0;
                while ((line = file.ReadLine()) != null)
                {
                    temp = line.Split(',');
                    switch (count)
                    {
                        case 0:
                            resolution_width.Text = temp[0];
                            resolution_high.Text = temp[1];
                            break;
                        case 1:
                            blocksize_wight.SelectedIndex = int.Parse(temp[0]);
                            blocksize_high.SelectedIndex = int.Parse(temp[1]);
                            break;
                        case 2:
                            index_bit.SelectedIndex = int.Parse(temp[0]);
                            break;
                        case 3:
                            levelB.Text = temp[0];
                            break;
                        case 4:
                            level1.Text = temp[0];
                            break;
                        case 5:
                            level2.Text = temp[0];
                            break;
                        case 6:
                            level3.Text = temp[0];
                            break;
                        case 7:
                            level4.Text = temp[0];
                            break;
                        case 8:
                            level5.Text = temp[0];
                            break;
                        case 9:
                            levelW.Text = temp[0];
                            break;
                        default:
                            break;
                    }
                    count++;
                }
                file.Dispose();
                file.Close();
            }
            catch { }
        }

        private void Form1_FormClosing(object sender, FormClosingEventArgs e)
        {
            var pathFile = System.Environment.CurrentDirectory + "\\temp.csv";
            try
            {
                var file = new StreamWriter(pathFile);
                file.WriteLine("{0},{1}", resolution_width.Text, resolution_high.Text);
                file.WriteLine("{0},{1}", blocksize_wight.SelectedIndex, blocksize_high.SelectedIndex);
                file.WriteLine(index_bit.SelectedIndex);
                file.WriteLine("{0}", levelB.Text);
                file.WriteLine("{0}", level1.Text);
                file.WriteLine("{0}", level2.Text);
                file.WriteLine("{0}", level3.Text);
                file.WriteLine("{0}", level4.Text);
                file.WriteLine("{0}", level5.Text);
                file.WriteLine("{0}", levelW.Text);
                file.Flush();
                file.Close();
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Load_setting_Click(object sender, EventArgs e)
        {
            string pathFile = "";

            OpenFileDialog dialog = new OpenFileDialog
            {
                Title = "Select file",
                InitialDirectory = ".\\",
                Filter = "CSV Files|*.csv"
            };
            dialog.ShowDialog();
            if (dialog.FileName != "")
            {
                pathFile = dialog.FileName.ToString();
            }
            try
            {
                var file = new StreamReader(pathFile);
                string line;
                string[] temp;
                short count = 0;
                while ((line = file.ReadLine()) != null)
                {
                    temp = line.Split(',');
                    switch (count)
                    {
                        case 0:
                            resolution_width.Text = temp[0];
                            resolution_high.Text = temp[1];
                            break;
                        case 1:
                            blocksize_wight.SelectedIndex = int.Parse(temp[0]);
                            blocksize_high.SelectedIndex = int.Parse(temp[1]);
                            break;
                        case 2:
                            index_bit.SelectedIndex = int.Parse(temp[0]);
                            break;
                        case 3:
                            levelB.Text = temp[0];
                            break;
                        case 4:
                            level1.Text = temp[0];
                            break;
                        case 5:
                            level2.Text = temp[0];
                            break;
                        case 6:
                            level3.Text = temp[0];
                            break;
                        case 7:
                            level4.Text = temp[0];
                            break;
                        case 8:
                            level5.Text = temp[0];
                            break;
                        case 9:
                            levelW.Text = temp[0];
                            break;
                        default:
                            break;
                    }
                    count++;
                }
                file.Dispose();
                file.Close();
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Save_setting_Click(object sender, EventArgs e)
        {
            string pathFile = "";
            try
            {
                SaveFileDialog saveFileDialog1 = new SaveFileDialog
                {
                    Filter = "CSV Files|*.csv",
                    Title = "儲存檔案"
                };
                saveFileDialog1.ShowDialog();
                if (saveFileDialog1.FileName != "")
                {
                    pathFile = saveFileDialog1.FileName.ToString();
                }

                var file = new StreamWriter(pathFile);
                file.WriteLine("{0},{1}", resolution_width.Text, resolution_high.Text);
                file.WriteLine("{0},{1}", blocksize_wight.SelectedIndex, blocksize_high.SelectedIndex);
                file.WriteLine(index_bit.SelectedIndex);
                file.WriteLine("{0}", levelB.Text);
                file.WriteLine("{0}", level1.Text);
                file.WriteLine("{0}", level2.Text);
                file.WriteLine("{0}", level3.Text);
                file.WriteLine("{0}", level4.Text);
                file.WriteLine("{0}", level5.Text);
                file.WriteLine("{0}", levelW.Text);
                file.Flush();
                file.Close();
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Load_BMP_Click(object sender, EventArgs e)
        {
            Bitmap[] bm = new Bitmap[7];
            try
            {
                OpenFileDialog dialog = new OpenFileDialog
                {
                    Title = "Select 7 DeMura Image files",
                    InitialDirectory = ".\\",
                    Filter = "Image Files|*.bmp",
                    Multiselect = true
                };
                if (dialog.ShowDialog() == DialogResult.OK)
                {
                    for (int i = 0; i < dialog.FileNames.Length; i++)
                    {
                        bm[i] = (Bitmap)Image.FromFile(dialog.FileNames[i]);
                    }
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }

            try
            {
                var time = new Stopwatch();
                time.Restart();
                bool result;
                result = dmc.Load_bmp(bm);
                Console.WriteLine("load bmp image {0},time cost {1} ms ", result, time.ElapsedMilliseconds);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
            Algo_run.Enabled = true;
            alg_result.Enabled = true;
        }

        private void Algo_run_Click(object sender, EventArgs e)
        {
            firsttime = DateTime.Now;

            dmc.H_size = short.Parse(blocksize_wight.Text);
            dmc.V_size = short.Parse(blocksize_high.Text);
            dmc.Level_B = short.Parse(levelB.Text);
            dmc.Level_1 = short.Parse(level1.Text);
            dmc.Level_2 = short.Parse(level2.Text);
            dmc.Level_3 = short.Parse(level3.Text);
            dmc.Level_4 = short.Parse(level4.Text);
            dmc.Level_5 = short.Parse(level5.Text);
            dmc.Level_6 = short.Parse(level6.Text);
            dmc.Level_7 = short.Parse(level7.Text);

            dmc.Level_W = short.Parse(levelW.Text);
            dmc.Bit_num = short.Parse(index_bit.Text);
            dmc.JND_diff = float.Parse(jnd_diff.Text);
            dmc.Max_rule_number = (float)(Math.Pow(2, (double)dmc.Bit_num));

            try
            {
                var time = new Stopwatch();
                var T1 = new Thread(dmc.JND_Alg);
                T1.Start();
                step3.Text = "Step3 Algorithm Execution...";
                step3.ForeColor = Color.Red;
                time.Restart();
                T1.Join();
                Console.WriteLine("JND Alg. runtime time cost {0} ms ", time.ElapsedMilliseconds);
                step3.Text = ("Step3 Algorithm Finish\r R=" + dmc.Rule_table_R.GetLength(0).ToString() + ",G=" +
                                dmc.Rule_table_G.GetLength(0).ToString() + ",B=" + dmc.Rule_table_B.GetLength(0).ToString());
                step3.ForeColor = Color.Green;
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }

            Save_NOVA.Enabled = true;
            Save_MTK.Enabled = true;
            localDate = DateTime.Now;
            TimeSpan ts = firsttime - localDate;
            Console.WriteLine("花費時間 = " + ts.ToString());
        }

        private void Alg_result_Click(object sender, EventArgs e)
        {
            string pathFile = "";
            try
            {
                SaveFileDialog saveFileDialog1 = new SaveFileDialog
                {
                    Filter = "Files|*",
                    Title = "儲存檔案",
                    FileName = (dmc.H_size + "X" + dmc.V_size)
                };
                saveFileDialog1.ShowDialog();
                if (saveFileDialog1.FileName != "")
                {
                    pathFile = saveFileDialog1.FileName.ToString();
                }
                dmc.DMC_v3_output(pathFile);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Save_NOVA_Click(object sender, EventArgs e)
        {
            string pathFile = "";
            try
            {
                SaveFileDialog saveFileDialog1 = new SaveFileDialog
                {
                    Filter = "Files|*.bin",
                    Title = "儲存檔案",
                    FileName = "DMC.bin"
                };
                saveFileDialog1.ShowDialog();
                if (saveFileDialog1.FileName != "")
                {
                    pathFile = saveFileDialog1.FileName.ToString();
                }

                var time = new Stopwatch();
                time.Restart();
                dmc.Cal_packet_num();
                dmc.NOVA_BIN_output(pathFile, "SPI_DATA", bin_spilt.Checked);
                Console.WriteLine("{0} runtime time cost {1} ms ", nameof(dmc.NOVA_BIN_output), time.ElapsedMilliseconds);
                Save_Result.Enabled = true;
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Save_MTK_Click(object sender, EventArgs e)
        {
            string pathFile = "";
            try
            {
                SaveFileDialog saveFileDialog1 = new SaveFileDialog
                {
                    Filter = "Files|*.bin",
                    Title = "儲存檔案",
                    FileName = "MTK.bin"
                };
                saveFileDialog1.ShowDialog();
                if (saveFileDialog1.FileName != "")
                {
                    pathFile = saveFileDialog1.FileName.ToString();
                }

                var time = new Stopwatch();
                time.Restart();
                dmc.DMC_v2_BIN_output(pathFile, "SPI_DATA", false);
                Console.WriteLine("{0} runtime time cost {1} ms ", nameof(dmc.DMC_v2_BIN_output), time.ElapsedMilliseconds);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Save_Result_Click(object sender, EventArgs e)
        {
            string pathFile = "";
            try
            {
                SaveFileDialog saveFileDialog1 = new SaveFileDialog
                {
                    Filter = "Files|*.bmp",
                    Title = "儲存檔案",
                    FileName = "DMCv3"
                };
                saveFileDialog1.ShowDialog();
                if (saveFileDialog1.FileName != "")
                {
                    pathFile = saveFileDialog1.FileName.ToString();
                }

                var time = new Stopwatch();
                time.Restart();
                short[] demo_level;
                demo_level = dmc.Gray_Level;
                demo_level = new short[] { 100, 180, 210, 224, 230 };
                for (int i = 0; i < demo_level.Length; i++)
                {
                    dmc.HW_demo(pathFile, (int)demo_level[i]);
                }
                Console.WriteLine("{0} runtime time cost {1} ms ", nameof(dmc.HW_demo), time.ElapsedMilliseconds);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        public string[,,] CSV_Read(string path, int num)
        {
            string[,,] csv_data;
            using (var reader = new StreamReader(path))
            {
                List<List<string>> data = new List<List<string>>();
                while (!reader.EndOfStream)
                {
                    var line = reader.ReadLine();
                    var values = line.Split(',');
                    List<string> row = new List<string>();
                    for (int i = 0; i < values.Length; i++)
                    {
                        if ((values[i] != " ") && (values[i] != null) && (values[i] != ""))
                        {
                            row.Add(values[i]);
                        }
                    }
                    data.Add(row);
                }
                csv_data = new string[9, data[0].Count, data.Count];

                for (int j = 0; j < data.Count; j++)
                {
                    for (int i = 0; i < data[0].Count; i++)
                    {
                        csv_data[num, i, j] = data[j][i];
                    }
                }
            }
            return csv_data;
        }

        //=======================CDMC=======================
        private void Load_CDMC_R_Click(object sender, EventArgs e)
        {
            try
            {
                Bitmap[] tmp = Load7Bitmaps("Select 7 R BMP files");
                if (tmp != null) bmpR = tmp;
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Load R Error");
            }
        }

        private void Load_CDMC_G_Click(object sender, EventArgs e)
        {
            try
            {
                Bitmap[] tmp = Load7Bitmaps("Select 7 G BMP files");
                if (tmp != null) bmpG = tmp;
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Load G Error");
            }
        }

        private void Load_CDMC_B_Click(object sender, EventArgs e)
        {
            try
            {
                Bitmap[] tmp = Load7Bitmaps("Select 7 B BMP files");
                if (tmp != null) bmpB = tmp;
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Load B Error");
            }
        }

        private int ExtractGrayLevelFromFileName(string path)
        {
            string name = Path.GetFileNameWithoutExtension(path);
            string digits = new string(name.Where(char.IsDigit).ToArray());

            if (string.IsNullOrWhiteSpace(digits))
                throw new Exception($"檔名中找不到灰階數值：{name}");

            if (!int.TryParse(digits, out int gray))
                throw new Exception($"無法解析灰階數值：{name}");

            return gray;
        }

        private Bitmap[] Load7Bitmaps(string title)
        {
            Bitmap[] arr = new Bitmap[7];

            using (OpenFileDialog dialog = new OpenFileDialog())
            {
                dialog.Title = title;
                dialog.Filter = "BMP|*.bmp";
                dialog.Multiselect = true;

                if (dialog.ShowDialog() != DialogResult.OK)
                    return null;

                if (dialog.FileNames == null || dialog.FileNames.Length != 7)
                    throw new Exception("請一次選擇剛好 7 張 BMP。");

                string[] files = dialog.FileNames
                    .Select(f => new
                    {
                        FilePath = f,
                        Gray = ExtractGrayLevelFromFileName(f)
                    })
                    .OrderBy(x => x.Gray)
                    .Select(x => x.FilePath)
                    .ToArray();

                int[] grays = files.Select(f => ExtractGrayLevelFromFileName(f)).ToArray();
                if (grays.Distinct().Count() != 7)
                    throw new Exception("選取的 7 張圖中，灰階值有重複。");

                int refW = -1;
                int refH = -1;

                for (int i = 0; i < 7; i++)
                {
                    if (!File.Exists(files[i]))
                        throw new Exception($"檔案不存在：{files[i]}");

                    Bitmap bmp = new Bitmap(files[i]);

                    if (refW < 0)
                    {
                        refW = bmp.Width;
                        refH = bmp.Height;
                    }
                    else
                    {
                        if (bmp.Width != refW || bmp.Height != refH)
                        {
                            bmp.Dispose();
                            throw new Exception(
                                $"第 {i + 1} 張尺寸不一致。預期 {refW}x{refH}，實際 {bmp.Width}x{bmp.Height}\r\n檔名：{Path.GetFileName(files[i])}");
                        }
                    }

                    arr[i] = bmp;
                }

                return arr;
            }
        }

        private void CheckCDMCImagesReadyForUI()
        {
            for (int i = 0; i < 7; i++)
            {
                if (bmpR[i] == null) throw new Exception($"R 第 {i + 1} 張尚未載入");
                if (bmpG[i] == null) throw new Exception($"G 第 {i + 1} 張尚未載入");
                if (bmpB[i] == null) throw new Exception($"B 第 {i + 1} 張尚未載入");
            }

            int w = bmpR[0].Width;
            int h = bmpR[0].Height;

            for (int i = 0; i < 7; i++)
            {
                if (bmpR[i].Width != w || bmpR[i].Height != h)
                    throw new Exception($"R 第 {i + 1} 張尺寸不一致");

                if (bmpG[i].Width != w || bmpG[i].Height != h)
                    throw new Exception($"G 第 {i + 1} 張尺寸不一致");

                if (bmpB[i].Width != w || bmpB[i].Height != h)
                    throw new Exception($"B 第 {i + 1} 張尺寸不一致");
            }
        }

        private void SaveIntTableToCsv(string filePath, int[,] table)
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

        private void SaveAllClusteringTables(string baseFilePath)
        {
            if (R_Index == null || G_Index == null || B_Index == null ||
                R_Rule == null || G_Rule == null || B_Rule == null)
            {
                throw new Exception("尚未有分群結果可輸出。請先執行 Clustering。");
            }

            string dir = Path.GetDirectoryName(baseFilePath);
            string baseName = Path.GetFileNameWithoutExtension(baseFilePath);

            if (string.IsNullOrWhiteSpace(dir))
                dir = Application.StartupPath;

            SaveIntTableToCsv(Path.Combine(dir, baseName + "_R_Index.csv"), R_Index);
            SaveIntTableToCsv(Path.Combine(dir, baseName + "_G_Index.csv"), G_Index);
            SaveIntTableToCsv(Path.Combine(dir, baseName + "_B_Index.csv"), B_Index);

            SaveIntTableToCsv(Path.Combine(dir, baseName + "_R_Rule.csv"), R_Rule);
            SaveIntTableToCsv(Path.Combine(dir, baseName + "_G_Rule.csv"), G_Rule);
            SaveIntTableToCsv(Path.Combine(dir, baseName + "_B_Rule.csv"), B_Rule);
        }

        private void ExportClusteringCsv()
        {
            if (R_Index == null || G_Index == null || B_Index == null ||
                R_Rule == null || G_Rule == null || B_Rule == null)
            {
                MessageBox.Show("尚未有分群結果，請先執行 Clustering。", "Export CSV");
                return;
            }

            saveFileDialog1.Title = "Save Clustering CSV";
            saveFileDialog1.Filter = "CSV File|*.csv";
            saveFileDialog1.FileName = "ClusteringResult.csv";

            if (saveFileDialog1.ShowDialog() == DialogResult.OK)
            {
                SaveAllClusteringTables(saveFileDialog1.FileName);

                MessageBox.Show(
                    "CSV 輸出完成：\r\n" +
                    Path.GetDirectoryName(saveFileDialog1.FileName),
                    "Export CSV");
            }
        }

        private async void Clustering_Click(object sender, EventArgs e)
        {
            int k = 2 << (Int32.Parse(CDMC_Bit.Text) - 1);
            Console.WriteLine(k);
            try
            {
                CheckCDMCImagesReadyForUI();

                int method = 1;
                if (Kmeans_Radio.Checked) method = 0;
                else if (Mini_Radio.Checked) method = 1;
                else if (Mini_MSE_Radio.Checked) method = 2;
                else throw new Exception("請先選擇分群方法。");

                string exePath = Path.Combine(Application.StartupPath, "clustering_bridge.exe");

                if (!File.Exists(exePath))
                    throw new Exception("找不到 clustering_bridge.exe，請確認 EXE 放在 Debug 資料夾。");

                Clustering.Enabled = false;
                Cursor = Cursors.WaitCursor;

                CDMC_Lib.CDMC_Lib lib = new CDMC_Lib.CDMC_Lib();
                lib.SetImages(bmpR, bmpG, bmpB);

                ClusteringResult result = await Task.Run(() =>
                {
                    return lib.RunClustering(method, k, exePath);
                });

                R_Index = result.R_Index;
                G_Index = result.G_Index;
                B_Index = result.B_Index;

                R_Rule = result.R_Rule;
                G_Rule = result.G_Rule;
                B_Rule = result.B_Rule;

                DialogResult dr = MessageBox.Show(
                    $"Clustering Done\r\n" +
                    $"Method = {method}\r\n" +
                    $"Rule Upper Limit = {k}\r\n" +
                    $"R_Index Size = {R_Index.GetLength(0)} x {R_Index.GetLength(1)}\r\n" +
                    $"G_Index Size = {G_Index.GetLength(0)} x {G_Index.GetLength(1)}\r\n" +
                    $"B_Index Size = {B_Index.GetLength(0)} x {B_Index.GetLength(1)}\r\n" +
                    $"R_Rule Size = {R_Rule.GetLength(0)} x {R_Rule.GetLength(1)}\r\n" +
                    $"G_Rule Size = {G_Rule.GetLength(0)} x {G_Rule.GetLength(1)}\r\n" +
                    $"B_Rule Size = {B_Rule.GetLength(0)} x {B_Rule.GetLength(1)}\r\n\r\n" +
                    $"是否要輸出 CSV？",
                    "CDMC",
                    MessageBoxButtons.YesNo);

                if (dr == DialogResult.Yes)
                {
                    ExportClusteringCsv();
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Clustering Error");
            }
            finally
            {
                Cursor = Cursors.Default;
                Clustering.Enabled = true;
            }
        }

        private void Export_CSV_Click(object sender, EventArgs e)
        {
            try
            {
                ExportClusteringCsv();
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Export CSV Error");
            }
        }

        private void button_Load_Optics_Click(object sender, EventArgs e)
        {
            string exePath = @"C:\Users\user\Desktop\Python Code\CDMC最佳色點\包EXE\dist\CDMC最佳色座標_接口版本.exe";

            var inputObj = new
            {
                INPUT_DIR = @"C:\Users\user\Desktop\C300_混Bin\GB05N30J10T0791",
                GL_LIST = new int[] { 32, 64, 96, 128, 192, 224 },
                MODE = "ntsc",
                USE_MASK = true,
                MASK_PATH = @"C:\Users\user\Desktop\C300_混Bin\C300_mask_rotated_right_90.csv",
                USE_CONE_COVERAGE_CONSTRAINT = true,
                MIN_CONE_COVERAGE = 0.95
            };

            string jsonInput = JsonConvert.SerializeObject(inputObj);

            try
            {
                if (!File.Exists(exePath))
                {
                    MessageBox.Show("找不到 Python EXE：\n" + exePath);
                    return;
                }

                string exeFolder = Path.GetDirectoryName(exePath);

                ProcessStartInfo psi = new ProcessStartInfo
                {
                    FileName = exePath,
                    WorkingDirectory = exeFolder,
                    UseShellExecute = false,
                    RedirectStandardInput = true,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true,
                    StandardOutputEncoding = Encoding.UTF8,
                    StandardErrorEncoding = Encoding.UTF8,
                    //StandardInputEncoding = Encoding.UTF8
                };

                using (Process p = new Process())
                {
                    p.StartInfo = psi;
                    p.Start();

                    byte[] inputBytes = Encoding.UTF8.GetBytes(jsonInput);
                    p.StandardInput.BaseStream.Write(inputBytes, 0, inputBytes.Length);
                    p.StandardInput.BaseStream.Flush();
                    p.StandardInput.Close();

                    string resultJson = p.StandardOutput.ReadToEnd();
                    string logText = p.StandardError.ReadToEnd();

                    p.WaitForExit();

                    OptimizerResult result = JsonConvert.DeserializeObject<OptimizerResult>(resultJson);

                    if (result == null)
                    {
                        MessageBox.Show("無法解析 EXE 回傳結果");
                        return;
                    }

                    if (!result.ok)
                    {
                        MessageBox.Show("Python EXE 回傳錯誤：\n" + result.error + "\n\nLog:\n" + logText);
                        return;
                    }

                    string msg =
                        "最佳色點計算完成\n\n" +
                        "R_opt = (" + result.R_opt[0].ToString("F6") + ", " + result.R_opt[1].ToString("F6") + ")\n" +
                        "G_opt = (" + result.G_opt[0].ToString("F6") + ", " + result.G_opt[1].ToString("F6") + ")\n" +
                        "B_opt = (" + result.B_opt[0].ToString("F6") + ", " + result.B_opt[1].ToString("F6") + ")\n\n" +
                        "Cone coverage R/G/B = " +
                        result.cone_coverage.R_percent.ToString("F2") + "% / " +
                        result.cone_coverage.G_percent.ToString("F2") + "% / " +
                        result.cone_coverage.B_percent.ToString("F2") + "%\n\n" +
                        "Min Cone Coverage = " + result.min_cone_coverage_percent.ToString("F2") + "%\n" +
                        "Feasible = " + result.feasible + "\n" +
                        "Fail Colors = " + result.cone_fail_colors + "\n\n" +
                        "圖片輸出路徑：\n" + result.output_bmp;

                    MessageBox.Show(msg, "完成", MessageBoxButtons.OK, MessageBoxIcon.Information);
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show("呼叫 Python EXE 發生錯誤：\n" + ex.Message);
            }
        }


        private void NX_sim_Click(object sender, EventArgs e)
        {
            // ===== Full Bin 結構常數 (對齊 CDMC_Lib.BuildFullBin) =====
            const int Lut2DataOffset = 0x001002;
            const int Lut1DataOffset = 0x100002;

            const int RowsPerColor = 16384;
            const int ColsPerColor = 21;
            const int BytesPerColor = RowsPerColor * ColsPerColor;   // 344,064
            const int Lut2TotalBytes = BytesPerColor * 3;             // 1,032,192

            string pathFile = "";

            using (OpenFileDialog dialog = new OpenFileDialog
            {
                Title = "Select CDMC_Full_Bin_Format.bin",
                InitialDirectory = ".\\",
                Filter = "BIN Files|*.bin",
                Multiselect = false
            })
            {
                if (dialog.ShowDialog() != DialogResult.OK)
                    return;

                pathFile = dialog.FileName;
            }

            try
            {
                byte[] raw = File.ReadAllBytes(pathFile);

                if (raw.Length < Lut1DataOffset + 1)
                {
                    throw new Exception(
                        $"檔案過小，不像 Full Bin。\r\n" +
                        $"至少需要 {Lut1DataOffset} bytes，實際 {raw.Length} bytes。");
                }

                // ----------- 驗證 Header magic -----------
                if (!(raw[0] == 0xAA && raw[1] == 0x55 && raw[2] == 0x5A && raw[3] == 0xA5))
                {
                    throw new Exception(
                        $"Header magic 不符。預期 AA 55 5A A5，" +
                        $"實際 {raw[0]:X2} {raw[1]:X2} {raw[2]:X2} {raw[3]:X2}。");
                }

                // ----------- 從 Header 解出設定 -----------
                int indexBitSel = (raw[0x006] >> 5) & 0x07;
                int hsizeCode = (raw[0x006] >> 3) & 0x03;
                int vsizeCode = (raw[0x006] >> 1) & 0x03;

                int lutBits = indexBitSel + 8;
                int blockWidth = SizeCodeToValue(hsizeCode);
                int blockHeight = SizeCodeToValue(vsizeCode);

                if (lutBits != 13 && lutBits != 14)
                    throw new Exception($"從 Header 解出的 lutBits = {lutBits}，目前僅支援 13 或 14。");

                int vActiveHi = (raw[0x006 + 0x9E] >> 3) & 0x0F;
                int vActiveLo = raw[0x006 + 0x9F];
                int vActive = (vActiveHi << 8) | vActiveLo;

                int pktHi = (raw[0x006 + 0x9D] >> 7) & 0x01;
                int pktLo = raw[0x006 + 0xA0];
                int packetNum = (pktHi << 8) | pktLo;

                uint lut1Length = ReadUInt32BigEndian(raw, 326);
                uint lut2Length = ReadUInt32BigEndian(raw, 330);

                if (lut2Length != Lut2TotalBytes)
                    throw new Exception($"Header 內 LUT2 長度 = {lut2Length}，與規格 {Lut2TotalBytes} 不符。");

                long requiredSize = (long)Lut1DataOffset + lut1Length;
                if (raw.Length < requiredSize)
                    throw new Exception($"檔案大小不足以容納 LUT1。預期 {requiredSize}，實際 {raw.Length}。");

                // ----------- 解 Rule 三張表 -----------
                R_Rule_FullLoaded = ParseColorBlock(raw, Lut2DataOffset + 0 * BytesPerColor, RowsPerColor, ColsPerColor);
                G_Rule_FullLoaded = ParseColorBlock(raw, Lut2DataOffset + 1 * BytesPerColor, RowsPerColor, ColsPerColor);
                B_Rule_FullLoaded = ParseColorBlock(raw, Lut2DataOffset + 2 * BytesPerColor, RowsPerColor, ColsPerColor);

                // ----------- 解 Index 三張表 -----------
                byte[] lut1Bytes = new byte[lut1Length];
                Buffer.BlockCopy(raw, Lut1DataOffset, lut1Bytes, 0, (int)lut1Length);

                DecodeLut1ToIndexTables(
                    lut1Bytes, lutBits, blockWidth, blockHeight,
                    vActive, packetNum,
                    out R_Index_Loaded, out G_Index_Loaded, out B_Index_Loaded);

                // ----------- 顯示 Load 摘要 + 詢問是否輸出 CSV -----------
                DialogResult drCsv = MessageBox.Show(
                    $"Full Bin 解析完成\r\n\r\n" +
                    $"檔案: {Path.GetFileName(pathFile)}\r\n" +
                    $"檔案大小: {raw.Length:N0} bytes\r\n\r\n" +
                    $"-- Header --\r\n" +
                    $"lutBits    = {lutBits}\r\n" +
                    $"BlockSize  = {blockWidth} x {blockHeight}\r\n" +
                    $"v_active   = {vActive}\r\n" +
                    $"packet_num = {packetNum}\r\n\r\n" +
                    $"-- Index --\r\n" +
                    $"R_Index = {R_Index_Loaded.GetLength(0)} x {R_Index_Loaded.GetLength(1)}\r\n\r\n" +
                    $"-- Rule --\r\n" +
                    $"R_Rule  = {RowsPerColor} x {ColsPerColor}\r\n\r\n" +
                    $"是否要輸出 6 張 CSV？",
                    "Load Full Bin",
                    MessageBoxButtons.YesNo);

                if (drCsv == DialogResult.Yes)
                    ExportFullBinLoadedCsv(pathFile);

                // ----------- 詢問是否進行補償模擬 -----------
                DialogResult drSim = MessageBox.Show(
                    "是否要進行補償模擬並輸出 BMP？\r\n\r\n" +
                    "模擬流程參考 dmc.HW_demo:\r\n" +
                    "  1. 輸入灰階 ×4 (8-bit → 12-bit)\r\n" +
                    "  2. Find_plane 找到所在 level 區間\r\n" +
                    "  3. 由 4 角 Index 查 Rule 表做 Block 內插\r\n" +
                    "  4. 加上 Offset、套用 Mag\r\n" +
                    "  5. Plane linear interpolation 得到 12-bit 輸出\r\n" +
                    "  6. ÷4 寫入 8-bit BMP",
                    "Simulate Compensation",
                    MessageBoxButtons.YesNo);

                if (drSim != DialogResult.Yes)
                    return;

                RunSimulationFromLoadedBin(pathFile, blockWidth, blockHeight);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Load Full Bin / Simulate Error");
            }
        }

        // =============================================================================
        //   模擬補償主流程：對每個指定的灰階值跑完整 pipeline，輸出 BMP + value CSV
        // =============================================================================
        private void RunSimulationFromLoadedBin(string sourceBinPath, int hSize, int vSize)
        {
            if (R_Index_Loaded == null || G_Index_Loaded == null || B_Index_Loaded == null ||
                R_Rule_FullLoaded == null || G_Rule_FullLoaded == null || B_Rule_FullLoaded == null)
            {
                MessageBox.Show("尚未解析 Full Bin，請先成功載入。", "Simulate");
                return;
            }

            // 從 UI 抓 Level 設定
            int lvB, lv1, lv2, lv3, lv4, lv5, lv6, lv7, lvW;
            try
            {
                lvB = int.Parse(this.levelB.Text);
                lv1 = int.Parse(this.level1.Text);
                lv2 = int.Parse(this.level2.Text);
                lv3 = int.Parse(this.level3.Text);
                lv4 = int.Parse(this.level4.Text);
                lv5 = int.Parse(this.level5.Text);
                lv6 = int.Parse(this.level6.Text);
                lv7 = int.Parse(this.level7.Text);
                lvW = int.Parse(this.levelW.Text);
            }
            catch
            {
                MessageBox.Show("請先正確設定 LevelB ~ LevelW。", "Simulate");
                return;
            }

            // 建 DMC_LEVEL (×4 轉 12-bit)
            float[] DMC_LEVEL = new float[10];
            DMC_LEVEL[0] = 0;
            DMC_LEVEL[1] = lvB * 4;
            DMC_LEVEL[2] = lv1 * 4;
            DMC_LEVEL[3] = lv2 * 4;
            DMC_LEVEL[4] = lv3 * 4;
            DMC_LEVEL[5] = lv4 * 4;
            DMC_LEVEL[6] = lv5 * 4;
            DMC_LEVEL[7] = lv6 * 4;
            DMC_LEVEL[8] = lv7 * 4;
            DMC_LEVEL[9] = lvW * 4 + 3;

            // 計算 COEF (對齊 NOVA_BIN_output)
            float[] COEF = new float[8];
            COEF[0] = (lv1 != lvB) ? Sim_RoundHalf(262144f / ((lv1 - lvB) * 4)) : 0f;
            COEF[1] = Sim_RoundHalf(262144f / ((lv2 - lv1) * 4));
            COEF[2] = Sim_RoundHalf(262144f / ((lv3 - lv2) * 4));
            COEF[3] = Sim_RoundHalf(262144f / ((lv4 - lv3) * 4));
            COEF[4] = Sim_RoundHalf(262144f / ((lv5 - lv4) * 4));
            COEF[5] = Sim_RoundHalf(262144f / ((lv6 - lv5) * 4));
            COEF[6] = Sim_RoundHalf(262144f / ((lv7 - lv6) * 4));
            COEF[7] = (lvW != lv7) ? Sim_RoundHalf(262144f / ((lvW - lv7) * 4)) : 0f;

            // 預設 Mag = 2 (代表 ×1)、Offset = 0
            // 若日後可從 Header reg payload 解出，請改成從 raw[] 抽出後填入
            float[] Mag_R = new float[7] { 2, 2, 2, 2, 2, 2, 2 };
            float[] Mag_G = new float[7] { 2, 2, 2, 2, 2, 2, 2 };
            float[] Mag_B = new float[7] { 2, 2, 2, 2, 2, 2, 2 };
            float[] Off_R = new float[7] { 0, 0, 0, 0, 0, 0, 0 };
            float[] Off_G = new float[7] { 0, 0, 0, 0, 0, 0, 0 };
            float[] Off_B = new float[7] { 0, 0, 0, 0, 0, 0, 0 };

            // 推算輸出影像尺寸 (idx table → 還原成 panel pixel)
            int idxRows = R_Index_Loaded.GetLength(0);
            int idxCols = R_Index_Loaded.GetLength(1);
            int height = idxRows * vSize;
            int width = idxCols * hSize;

            if (width <= 0 || height <= 0)
            {
                MessageBox.Show($"無效尺寸: {width} x {height}", "Simulate");
                return;
            }

            // 選輸出資料夾
            string outputFolder;
            using (FolderBrowserDialog fbd = new FolderBrowserDialog())
            {
                fbd.Description = "Select BMP output folder";
                if (fbd.ShowDialog() != DialogResult.OK)
                    return;
                outputFolder = fbd.SelectedPath;
            }

            string baseName = Path.GetFileNameWithoutExtension(sourceBinPath);

            // 模擬的灰階值清單 (對齊 Save_Result_Click 的 demo_level)
            int[] grayLevels = new int[] { 100, 180, 210, 224, 230 };

            Cursor = Cursors.WaitCursor;
            try
            {
                Stopwatch sw = Stopwatch.StartNew();

                foreach (int gl in grayLevels)
                {
                    Sim_RenderOneGrayLevel(
                        gl, outputFolder, baseName,
                        width, height, hSize, vSize,
                        idxRows, idxCols,
                        DMC_LEVEL, COEF,
                        Mag_R, Mag_G, Mag_B,
                        Off_R, Off_G, Off_B);
                }

                sw.Stop();
                MessageBox.Show(
                    $"模擬完成\r\n\r\n" +
                    $"輸出資料夾:\r\n{outputFolder}\r\n\r\n" +
                    $"灰階: {string.Join(", ", grayLevels)}\r\n" +
                    $"耗時: {sw.ElapsedMilliseconds} ms",
                    "Simulate");
            }
            finally
            {
                Cursor = Cursors.Default;
            }
        }

        // =============================================================================
        //   單一灰階的完整模擬：輸出 BMP + value CSV + himax HEX txt
        // =============================================================================
        private void Sim_RenderOneGrayLevel(
            int grayLevel,
            string outputFolder,
            string baseName,
            int width, int height,
            int hSize, int vSize,
            int idxRows, int idxCols,
            float[] DMC_LEVEL, float[] COEF,
            float[] Mag_R, float[] Mag_G, float[] Mag_B,
            float[] Off_R, float[] Off_G, float[] Off_B)
        {
            float[,,] out_image = new float[width, height, 3];

            // 對每個 pixel 平行運算三通道 (mirror HW_demo)
            Parallel.For(0, height, y =>
            {
                for (int x = 0; x < width; x++)
                {
                    out_image[x, y, 0] = Sim_ComputePixel(
                        x, y, grayLevel,
                        R_Index_Loaded, R_Rule_FullLoaded,
                        DMC_LEVEL, COEF, Mag_R, Off_R,
                        hSize, vSize, idxRows, idxCols);

                    out_image[x, y, 1] = Sim_ComputePixel(
                        x, y, grayLevel,
                        G_Index_Loaded, G_Rule_FullLoaded,
                        DMC_LEVEL, COEF, Mag_G, Off_G,
                        hSize, vSize, idxRows, idxCols);

                    out_image[x, y, 2] = Sim_ComputePixel(
                        x, y, grayLevel,
                        B_Index_Loaded, B_Rule_FullLoaded,
                        DMC_LEVEL, COEF, Mag_B, Off_B,
                        hSize, vSize, idxRows, idxCols);
                }
            });

            // CDMC RGB 為三條獨立 channel，輸出時也各自獨立成檔
            Sim_DumpChannel(out_image, 0, "R", width, height, outputFolder, baseName, grayLevel);
            Sim_DumpChannel(out_image, 1, "G", width, height, outputFolder, baseName, grayLevel);
            Sim_DumpChannel(out_image, 2, "B", width, height, outputFolder, baseName, grayLevel);
        }

        // =============================================================================
        //   單一 channel 的檔案輸出 (12-bit value CSV + Himax HEX + 灰階 BMP)
        //   BMP 以灰階呈現該 channel 的補償結果，方便直接檢視 mura pattern
        // =============================================================================
        private void Sim_DumpChannel(
            float[,,] out_image, int colorIdx, string colorTag,
            int width, int height,
            string outputFolder, string baseName, int grayLevel)
        {
            string tag = $"{baseName}_sim_{grayLevel}_{colorTag}";

            // 1) 12-bit value CSV (該 channel 的 float 值)
            string csvPath = Path.Combine(outputFolder, tag + "_value.csv");
            using (StreamWriter sw = new StreamWriter(csvPath, false, Encoding.UTF8))
            {
                for (int y = 0; y < height; y++)
                {
                    StringBuilder sb = new StringBuilder(width * 8);
                    for (int x = 0; x < width; x++)
                    {
                        if (x > 0) sb.Append(',');
                        sb.Append(out_image[x, y, colorIdx]);
                    }
                    sw.WriteLine(sb.ToString());
                }
            }

            // 2) Himax HEX txt (12-bit 再 ×4 寫 3-hex digit，單 channel)
            string hexPath = Path.Combine(outputFolder, tag + "_himax_value.txt");
            using (StreamWriter sw = new StreamWriter(hexPath, false, Encoding.UTF8))
            {
                for (int y = 0; y < height; y++)
                {
                    for (int x = 0; x < width; x++)
                    {
                        int v = Convert.ToInt32(out_image[x, y, colorIdx]) * 4;
                        sw.WriteLine(v.ToString("X3"));
                    }
                }
            }

            // 3) 灰階 BMP (12-bit ÷4 → 8-bit，三 channel 寫同值)
            Bitmap bmp = new Bitmap(width, height);
            for (int y = 0; y < height; y++)
            {
                for (int x = 0; x < width; x++)
                {
                    int v8 = Sim_Clamp8((int)Math.Round(out_image[x, y, colorIdx] / 4f));
                    bmp.SetPixel(x, y, Color.FromArgb(v8, v8, v8));
                }
            }

            string bmpPath = Path.Combine(outputFolder, tag + "_result.bmp");
            bmp.Save(bmpPath, System.Drawing.Imaging.ImageFormat.Bmp);
            bmp.Dispose();
        }

        // =============================================================================
        //   單一 pixel 單一 channel 的補償計算 (邏輯完全對齊 dmc.HW_demo)
        // =============================================================================
        private float Sim_ComputePixel(
            int x, int y, int grayLevel,
            int[,] idxTable, int[,] ruleTable,
            float[] DMC_LEVEL, float[] COEF,
            float[] Mag, float[] Offset,
            int hSize, int vSize, int idxRows, int idxCols)
        {
            // Step 1: 8-bit → 12-bit
            float in12 = grayLevel * 4f;

            // Step 2: 找區間
            int bl = Sim_FindPlane(in12, DMC_LEVEL);

            // Step 3: 超出補償範圍直接 pass-through
            if (bl == 0 || bl == 9)
                return in12;

            // Step 4: 四角 Rule Index
            int by = y / vSize;
            int bx = x / hSize;
            if (by >= idxRows) by = idxRows - 1;
            if (bx >= idxCols) bx = idxCols - 1;

            int idxA = idxTable[by, bx];
            int idxB = (hSize != 1 && (bx + 1) < idxCols) ? idxTable[by, bx + 1] : 0;
            int idxC = (vSize != 1 && (by + 1) < idxRows) ? idxTable[by + 1, bx] : 0;
            int idxD = (hSize != 1 && vSize != 1 && (bx + 1) < idxCols && (by + 1) < idxRows)
                ? idxTable[by + 1, bx + 1] : 0;

            float Hf = (float)(x % hSize) / hSize;
            float Vf = (float)(y % vSize) / vSize;

            // Step 5: V1
            float V1;
            if (bl == 1)
            {
                V1 = DMC_LEVEL[bl];
            }
            else
            {
                int lvIdx = bl - 2;  // 0 ~ 6
                float rA = Sim_GetRule(ruleTable, idxA, lvIdx);
                float rB = Sim_GetRule(ruleTable, idxB, lvIdx);
                float rC = Sim_GetRule(ruleTable, idxC, lvIdx);
                float rD = Sim_GetRule(ruleTable, idxD, lvIdx);
                float V1_d = Sim_BlockInterp(rA, rB, rC, rD, Hf, Vf);

                V1 = DMC_LEVEL[bl] + Offset[lvIdx];
                if (V1 > 1023.75f) V1 = 1023.75f;
                V1 = Sim_MagPoint(Mag[lvIdx], V1_d) + V1;
            }

            // Step 6: V2
            float V2;
            if (bl == 8)
            {
                V2 = DMC_LEVEL[bl + 1];
            }
            else
            {
                int lvIdx = bl - 1;  // 0 ~ 6
                float rA = Sim_GetRule(ruleTable, idxA, lvIdx);
                float rB = Sim_GetRule(ruleTable, idxB, lvIdx);
                float rC = Sim_GetRule(ruleTable, idxC, lvIdx);
                float rD = Sim_GetRule(ruleTable, idxD, lvIdx);
                float V2_d = Sim_BlockInterp(rA, rB, rC, rD, Hf, Vf);

                V2 = DMC_LEVEL[bl + 1] + Offset[lvIdx];
                if (V2 > 1023.75f) V2 = 1023.75f;
                V2 = Sim_MagPoint(Mag[lvIdx], V2_d) + V2;
            }

            // Step 7: clamp
            if (V1 > 1023.9375f) V1 = 1023.9375f;
            if (V1 < 0) V1 = 0;
            if (V2 > 1023.9375f) V2 = 1023.9375f;
            if (V2 < 0) V2 = 0;

            // Step 8: linear interpolation
            return Sim_PlaneLerp(in12, DMC_LEVEL[bl], V1, V2, COEF[bl - 1]);
        }

        // =============================================================================
        //   假設 Rule 表 21 欄中 col 0~6 對應 7 個 level 的 rule byte
        //   若 CDMC LUT2 實際 layout 不同，只需改這個方法
        // =============================================================================
        private float Sim_GetRule(int[,] ruleTable, int indax, int lvIdx)
        {
            int rows = ruleTable.GetLength(0);
            int cols = ruleTable.GetLength(1);

            if (indax < 0 || indax >= rows) return 0f;
            if (lvIdx < 0 || lvIdx >= 7) return 0f;
            if (lvIdx >= cols) return 0f;

            return ruleTable[indax, lvIdx];
        }

        // =============================================================================
        //   以下 helper 全部對齊 DMC_function 內同名 private 函式
        // =============================================================================
        private int Sim_FindPlane(float point, float[] DMC_LEVEL)
        {
            if (point > DMC_LEVEL[9]) return 9;
            if (point >= DMC_LEVEL[8] && DMC_LEVEL[8] != DMC_LEVEL[9]) return 8;
            if (point >= DMC_LEVEL[7]) return 7;
            if (point >= DMC_LEVEL[6]) return 6;
            if (point >= DMC_LEVEL[5]) return 5;
            if (point >= DMC_LEVEL[4]) return 4;
            if (point >= DMC_LEVEL[3]) return 3;
            if (point >= DMC_LEVEL[2]) return 2;
            if (point >= DMC_LEVEL[1]) return 1;
            return 0;
        }

        private float Sim_Round(float v)
        {
            return (v > 0.0f) ? (float)Math.Floor(v + 0.5f) : (float)Math.Ceiling(v - 0.5f);
        }

        private float Sim_RoundHalf(float v)
        {
            // 對齊 DMC_function.Round_float(float)，square=2 (0.5 倍數)
            int square = 2;
            v *= square;
            v = (v > 0.0f) ? (float)Math.Floor(v + 0.5f) : (float)Math.Ceiling(v - 0.5f);
            v /= square;
            return v;
        }

        private float Sim_BlockInterp(float A, float B, float C, float D, float H, float V)
        {
            float HAB = A + (B - A) * H;
            HAB = Sim_Round(HAB * 4) / 4;

            float HCD = C + (D - C) * H;
            HCD = Sim_Round(HCD * 4) / 4;

            float Vout = HAB + (HCD - HAB) * V;
            Vout = Sim_Round(Vout * 4) / 4;
            return Vout;
        }

        private float Sim_MagPoint(float mag, float value)
        {
            double diff;
            switch ((int)mag)
            {
                case 0: diff = value * 4; break;
                case 1: diff = value * 2; break;
                case 2: diff = value; break;
                case 3: diff = value / 2.0; break;
                case 4: diff = value / 4.0; break;
                case 5: diff = value / 8.0; break;
                case 6: diff = (double)value / 16.0; break;
                default: diff = (double)value; break;
            }
            return (float)Math.Floor(diff * 16) / 16f;
        }

        private float Sim_PlaneLerp(float x, float x1, float v1, float v2, float COEF)
        {
            float y = x - x1;
            if (y < 0) y = 0;

            y = y * COEF;
            y = y / (float)Math.Pow(2, 18);
            y = Sim_Round(y * (float)Math.Pow(2, 14)) / (float)Math.Pow(2, 14);
            if (y >= 1) y = 1 - (float)Math.Pow(2, -14);

            float v2_v1 = v2 - v1;
            if (v2_v1 < 0) v2_v1 = 0;

            y = y * v2_v1;
            y = Sim_Round(y * 16) / 16;
            if (y > 1023.9375f) y = 1023.9375f;

            y = y + v1;
            return Sim_Round(y * 4) / 4;
        }

        private int Sim_Clamp8(int v)
        {
            if (v < 0) return 0;
            if (v > 255) return 255;
            return v;
        }

        private static uint ReadUInt32BigEndian(byte[] src, int offset)
        {
            return ((uint)src[offset + 0] << 24) |
                   ((uint)src[offset + 1] << 16) |
                   ((uint)src[offset + 2] << 8) |
                    (uint)src[offset + 3];
        }

        private static int SizeCodeToValue(int code)
        {
            switch (code)
            {
                case 0: return 1;
                case 1: return 2;
                case 2: return 4;
                default:
                    throw new Exception($"Unsupported size code from header: {code}");
            }
        }

        private void DecodeLut1ToIndexTables(
            byte[] lut1Bytes,
            int lutBits,
            int blockWidth,
            int blockHeight,
            int vActive,
            int packetNum,
            out int[,] rIndex,
            out int[,] gIndex,
            out int[,] bIndex)
        {
            // Step 1. byte → 完整位元字串
            StringBuilder bitsBuilder = new StringBuilder(lut1Bytes.Length * 8);
            foreach (byte b in lut1Bytes)
                bitsBuilder.Append(Convert.ToString(b, 2).PadLeft(8, '0'));
            string allBits = bitsBuilder.ToString();

            // Step 2. 依封包邊界拆回每一壓縮列
            // 由 BuildPacketsFromMergedLines 可知:
            //   每一壓縮列 = packetNum 個 512-bit packet
            //   每一壓縮列實際攜帶 dCount 個 D-block (12 個 token × lutBits bits)
            int valuesPerD = 12;
            int dBits = valuesPerD * lutBits;

            int rowCount = vActive > 0 ? vActive : 1;
            if (packetNum <= 0) packetNum = 1;

            int bitsPerCompressedRow = packetNum * 512;
            int dCountPerRow = bitsPerCompressedRow / dBits;
            int tokensPerRow = dCountPerRow * valuesPerD;

            // 每壓縮列 token 拆解
            // BuildMergedLine 結構:
            //   block 內每隔 blockWidth 取一次 RGB → tokensMain
            //   若 blockWidth > 1 額外尾端補一次 RGB
            // tokensPerRow = (mainSamples * 3) + (blockWidth > 1 ? 3 : 0)
            int trailing = (blockWidth > 1) ? 3 : 0;
            int mainTokenCount = tokensPerRow - trailing;
            int mainSamples = mainTokenCount / 3;

            // 還原回 colCount (壓縮前每列原始格數)
            int colCount = mainSamples * blockWidth;

            rIndex = new int[rowCount, colCount];
            gIndex = new int[rowCount, colCount];
            bIndex = new int[rowCount, colCount];

            int totalRowsAvailable = allBits.Length / bitsPerCompressedRow;
            int useRows = Math.Min(rowCount, totalRowsAvailable);

            for (int row = 0; row < useRows; row++)
            {
                int rowBitOffset = row * bitsPerCompressedRow;

                for (int t = 0; t < tokensPerRow; t++)
                {
                    int tokenBitOffset = rowBitOffset + t * lutBits;
                    if (tokenBitOffset + lutBits > allBits.Length)
                        break;

                    string tokenBits = allBits.Substring(tokenBitOffset, lutBits);
                    int value = Convert.ToInt32(tokenBits, 2);

                    // 三個一組: R, G, B
                    int triple = t / 3;
                    int channel = t % 3;

                    int targetCol;
                    if (triple < mainSamples)
                    {
                        targetCol = triple * blockWidth;
                    }
                    else
                    {
                        // 尾端補的最後一格
                        targetCol = colCount - 1;
                    }

                    if (targetCol >= colCount) break;

                    switch (channel)
                    {
                        case 0: rIndex[row, targetCol] = value; break;
                        case 1: gIndex[row, targetCol] = value; break;
                        case 2: bIndex[row, targetCol] = value; break;
                    }
                }
            }
        }

        private void ExportFullBinLoadedCsv(string sourceBinPath)
        {
            if (R_Index_Loaded == null || G_Index_Loaded == null || B_Index_Loaded == null ||
                R_Rule_FullLoaded == null || G_Rule_FullLoaded == null || B_Rule_FullLoaded == null)
                return;

            string defaultName = Path.GetFileNameWithoutExtension(sourceBinPath) + "_Decoded.csv";
            string baseFilePath = "";

            using (SaveFileDialog dialog = new SaveFileDialog
            {
                Title = "Save Decoded Tables CSV",
                Filter = "CSV File|*.csv",
                FileName = defaultName
            })
            {
                if (dialog.ShowDialog() != DialogResult.OK)
                    return;

                baseFilePath = dialog.FileName;
            }

            string dir = Path.GetDirectoryName(baseFilePath);
            string baseName = Path.GetFileNameWithoutExtension(baseFilePath);

            if (string.IsNullOrWhiteSpace(dir))
                dir = Application.StartupPath;

            DialogResult trimDr = MessageBox.Show(
                "Rule 表是否只輸出有效列 (Trim)？\r\n\r\n" +
                "[是] 只輸出實際有資料的列，方便和分群 Rule CSV 直接 diff\r\n" +
                "[否] 輸出完整 16384 列 (含 padding 0)，與 LUT2 結構一致\r\n\r\n" +
                "(Index 表一律輸出完整尺寸)",
                "Rule 輸出模式",
                MessageBoxButtons.YesNo,
                MessageBoxIcon.Question);

            bool trimToValid = trimDr == DialogResult.Yes;

            string rIdxPath = Path.Combine(dir, baseName + "_R_Index.csv");
            string gIdxPath = Path.Combine(dir, baseName + "_G_Index.csv");
            string bIdxPath = Path.Combine(dir, baseName + "_B_Index.csv");
            string rRulePath = Path.Combine(dir, baseName + "_R_Rule.csv");
            string gRulePath = Path.Combine(dir, baseName + "_G_Rule.csv");
            string bRulePath = Path.Combine(dir, baseName + "_B_Rule.csv");

            SaveIntTableToCsv(rIdxPath, R_Index_Loaded);
            SaveIntTableToCsv(gIdxPath, G_Index_Loaded);
            SaveIntTableToCsv(bIdxPath, B_Index_Loaded);

            SaveRuleTableToCsv(R_Rule_FullLoaded, rRulePath, trimToValid);
            SaveRuleTableToCsv(G_Rule_FullLoaded, gRulePath, trimToValid);
            SaveRuleTableToCsv(B_Rule_FullLoaded, bRulePath, trimToValid);

            MessageBox.Show(
                $"6 張 CSV 輸出完成\r\n\r\n" +
                $"-- Index --\r\n" +
                $"R: {rIdxPath}\r\n" +
                $"G: {gIdxPath}\r\n" +
                $"B: {bIdxPath}\r\n\r\n" +
                $"-- Rule (mode = {(trimToValid ? "Trim" : "Full")}) --\r\n" +
                $"R: {rRulePath}\r\n" +
                $"G: {gRulePath}\r\n" +
                $"B: {bRulePath}",
                "Save Decoded CSV");
        }

        private int[,] ParseColorBlock(byte[] raw, int baseOffset, int rows, int cols)
        {
            int[,] table = new int[rows, cols];
            for (int r = 0; r < rows; r++)
            {
                int rowBase = baseOffset + r * cols;
                for (int c = 0; c < cols; c++)
                {
                    table[r, c] = raw[rowBase + c];
                }
            }
            return table;
        }

        private int CountNonZeroRows(int[,] table)
        {
            int rows = table.GetLength(0);
            int cols = table.GetLength(1);
            int lastNonZero = -1;

            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < cols; c++)
                {
                    if (table[r, c] != 0)
                    {
                        lastNonZero = r;
                        break;
                    }
                }
            }

            return lastNonZero + 1;
        }

        private void ExportLut2LoadedCsv(string sourceBinPath)
        {
            if (R_Rule_Loaded == null || G_Rule_Loaded == null || B_Rule_Loaded == null)
                return;

            string defaultName = Path.GetFileNameWithoutExtension(sourceBinPath) + "_Rule.csv";

            string baseFilePath = "";

            using (SaveFileDialog dialog = new SaveFileDialog
            {
                Title = "Save LUT2 Rule CSV",
                Filter = "CSV File|*.csv",
                FileName = defaultName
            })
            {
                if (dialog.ShowDialog() != DialogResult.OK)
                    return;

                baseFilePath = dialog.FileName;
            }

            string dir = Path.GetDirectoryName(baseFilePath);
            string baseName = Path.GetFileNameWithoutExtension(baseFilePath);

            if (string.IsNullOrWhiteSpace(dir))
                dir = Application.StartupPath;

            DialogResult trimDr = MessageBox.Show(
                "是否只輸出有效列 (Trim)？\r\n\r\n" +
                "[是] 只輸出實際有資料的列，方便和分群 Rule CSV 直接 diff\r\n" +
                "[否] 輸出完整 16384 列 (含 padding 0)，與 LUT2.bin 結構一致",
                "輸出模式",
                MessageBoxButtons.YesNo,
                MessageBoxIcon.Question);

            bool trimToValid = trimDr == DialogResult.Yes;

            string rPath = Path.Combine(dir, baseName + "_R.csv");
            string gPath = Path.Combine(dir, baseName + "_G.csv");
            string bPath = Path.Combine(dir, baseName + "_B.csv");

            SaveRuleTableToCsv(R_Rule_Loaded, rPath, trimToValid);
            SaveRuleTableToCsv(G_Rule_Loaded, gPath, trimToValid);
            SaveRuleTableToCsv(B_Rule_Loaded, bPath, trimToValid);

            MessageBox.Show(
                $"LUT2 Rule CSV 輸出完成\r\n\r\n" +
                $"模式: {(trimToValid ? "Trim (只輸出有效列)" : "Full (含 padding 0)")}\r\n\r\n" +
                $"R: {rPath}\r\n" +
                $"G: {gPath}\r\n" +
                $"B: {bPath}",
                "Save LUT2 CSV");
        }

        private void SaveRuleTableToCsv(int[,] table, string filePath, bool trimToValid)
        {
            int totalRows = table.GetLength(0);
            int cols = table.GetLength(1);

            int outputRows = trimToValid ? CountNonZeroRows(table) : totalRows;
            if (outputRows <= 0) outputRows = 1;

            using (StreamWriter sw = new StreamWriter(filePath, false, Encoding.UTF8))
            {
                for (int r = 0; r < outputRows; r++)
                {
                    StringBuilder sb = new StringBuilder(cols * 4);

                    for (int c = 0; c < cols; c++)
                    {
                        if (c > 0) sb.Append(',');
                        sb.Append(table[r, c]);
                    }

                    sw.WriteLine(sb.ToString());
                }
            }
        }

        //private static readonly int[] CDMC_FixedGrayLevels = new int[] { 12, 30, 50, 80, 100, 150, 200, 240 };
        private static readonly int[] CDMC_FixedGrayLevels = new int[] { 20, 32, 64, 96, 128, 192, 224 };

        private void CDMC_Click(object sender, EventArgs e)
        {
            try
            {
                // ---- 0. 確保 Clustering 結果存在 ----
                //      若記憶體沒有，嘗試從 CSV 讀回；都沒有才跳錯
                if (R_Index == null || G_Index == null || B_Index == null ||
                    R_Rule == null || G_Rule == null || B_Rule == null)
                {
                    if (!TryLoadClusteringFromCsv())
                    {
                        MessageBox.Show(
                            "尚未有 Clustering 結果。\r\n\r\n" +
                            "請先執行分群，或選擇 6 張 CSV 檔載入。",
                            "CDMC Render");
                        return;
                    }
                }

                DumpRuleLayout();
                if (blocksize_H.SelectedItem == null || blocksize_W.SelectedItem == null)
                {
                    MessageBox.Show("請先選擇 Block Height / Block Width。", "CDMC Render");
                    return;
                }

                int hSize = int.Parse(blocksize_W.SelectedItem.ToString());
                int vSize = int.Parse(blocksize_H.SelectedItem.ToString());

                // ---- 1. 取得 7 個 level 邊界 (8-bit, 對應 Rule 表的 7 欄組) ----
                int[] levelArr = new int[]
{
                    int.Parse(textBox9.Text),   // CDMC Gray Level 1st (預設 20)
                    int.Parse(textBox8.Text),   // CDMC Gray Level 2nd (預設 32)
                    int.Parse(textBox3.Text),   // CDMC Gray Level 3rd (預設 64)
                    int.Parse(textBox6.Text),   // CDMC Gray Level 4th (預設 96)
                    int.Parse(textBox5.Text),   // CDMC Gray Level 5th (預設 128)
                    int.Parse(textBox2.Text),   // CDMC Gray Level 6th (預設 192)
                    int.Parse(textBox1.Text)    // CDMC Gray Level 7th (預設 224)
                };

                // 確認 level 嚴格遞增，否則內插會除以零
                for (int i = 1; i < levelArr.Length; i++)
                {
                    if (levelArr[i] <= levelArr[i - 1])
                        throw new Exception(
                            $"Level 設定必須嚴格遞增。Level{i} = {levelArr[i - 1]}, " +
                            $"Level{i + 1} = {levelArr[i]}");
                }
                DumpLevelArr(levelArr);
                // ---- 2. 選輸出資料夾 ----
                string outFolder;
                using (FolderBrowserDialog fbd = new FolderBrowserDialog())
                {
                    fbd.Description = "Select output folder for CDMC rendered bitmaps";
                    if (fbd.ShowDialog() != DialogResult.OK)
                        return;
                    outFolder = fbd.SelectedPath;
                }

                // ---- 3. 渲染每個固定灰階 ----
                Cursor = Cursors.WaitCursor;
                Stopwatch sw = Stopwatch.StartNew();

                foreach (int gray in CDMC_FixedGrayLevels)
                {
                    Bitmap[] bmps = CDMC_RenderOneGraySplitted(gray, levelArr, hSize, vSize);

                    string pathR = Path.Combine(outFolder, $"CDMC_render_R_g{gray:D3}.bmp");
                    string pathG = Path.Combine(outFolder, $"CDMC_render_G_g{gray:D3}.bmp");
                    string pathB = Path.Combine(outFolder, $"CDMC_render_B_g{gray:D3}.bmp");

                    bmps[0].Save(pathR, System.Drawing.Imaging.ImageFormat.Bmp);
                    bmps[1].Save(pathG, System.Drawing.Imaging.ImageFormat.Bmp);
                    bmps[2].Save(pathB, System.Drawing.Imaging.ImageFormat.Bmp);

                    // 手動釋放記憶體
                    bmps[0].Dispose();
                    bmps[1].Dispose();
                    bmps[2].Dispose();
            }

            sw.Stop();
            Cursor = Cursors.Default;

            MessageBox.Show(
                    $"渲染完成\r\n" +
                    $"灰階: {string.Join(", ", CDMC_FixedGrayLevels)}\r\n" +
                    $"耗時: {sw.ElapsedMilliseconds} ms\r\n" +
                    $"輸出資料夾:\r\n{outFolder}",
                    "CDMC Render");
            }
            catch (Exception ex)
            {
                Cursor = Cursors.Default;
                MessageBox.Show(ex.Message, "CDMC Render Error");
            }
        }

        /// <summary>
        /// 嘗試從 CSV 讀回 Clustering 結果。
        /// 讀檔成功會把 R_Index, G_Index, B_Index, R_Rule, G_Rule, B_Rule 填好。
        /// </summary>
        private bool TryLoadClusteringFromCsv()
        {
            // 跳 OpenFileDialog 讓使用者挑「其中一張」CSV，自動推算其他 5 張
            string anchorPath;
            using (OpenFileDialog dialog = new OpenFileDialog())
            {
                dialog.Title = "Select any clustering CSV (will auto-detect the other 5)";
                dialog.Filter = "Clustering CSV|*_R_Index.csv;*_G_Index.csv;*_B_Index.csv;" +
                                "*_R_Rule.csv;*_G_Rule.csv;*_B_Rule.csv|All CSV|*.csv";
                dialog.Multiselect = false;

                if (dialog.ShowDialog() != DialogResult.OK)
                    return false;

                anchorPath = dialog.FileName;
            }

            // 從檔名反推 baseName (拿掉 _R_Index / _G_Rule 等尾巴)
            string dir = Path.GetDirectoryName(anchorPath);
            string fileName = Path.GetFileNameWithoutExtension(anchorPath);

            string[] suffixes = {
        "_R_Index", "_G_Index", "_B_Index",
        "_R_Rule",  "_G_Rule",  "_B_Rule"
    };

            string baseName = fileName;
            foreach (string s in suffixes)
            {
                if (fileName.EndsWith(s, StringComparison.OrdinalIgnoreCase))
                {
                    baseName = fileName.Substring(0, fileName.Length - s.Length);
                    break;
                }
            }

            // 算出 6 張預期路徑
            string rIdxPath = Path.Combine(dir, baseName + "_R_Index.csv");
            string gIdxPath = Path.Combine(dir, baseName + "_G_Index.csv");
            string bIdxPath = Path.Combine(dir, baseName + "_B_Index.csv");
            string rRulePath = Path.Combine(dir, baseName + "_R_Rule.csv");
            string gRulePath = Path.Combine(dir, baseName + "_G_Rule.csv");
            string bRulePath = Path.Combine(dir, baseName + "_B_Rule.csv");

            // 確認 6 張都在
            string[] required = { rIdxPath, gIdxPath, bIdxPath, rRulePath, gRulePath, bRulePath };
            var missing = required.Where(p => !File.Exists(p)).ToList();
            if (missing.Count > 0)
            {
                MessageBox.Show(
                    "缺少以下 CSV：\r\n\r\n" + string.Join("\r\n", missing),
                    "Load Clustering CSV");
                return false;
            }

            // 讀檔
            try
            {
                int[,] rIdx = LoadIntTableFromCsv(rIdxPath);
                int[,] gIdx = LoadIntTableFromCsv(gIdxPath);
                int[,] bIdx = LoadIntTableFromCsv(bIdxPath);
                int[,] rRule = LoadIntTableFromCsv(rRulePath);
                int[,] gRule = LoadIntTableFromCsv(gRulePath);
                int[,] bRule = LoadIntTableFromCsv(bRulePath);

                // 基本一致性檢查
                if (rIdx.GetLength(0) != gIdx.GetLength(0) || rIdx.GetLength(1) != gIdx.GetLength(1) ||
                    rIdx.GetLength(0) != bIdx.GetLength(0) || rIdx.GetLength(1) != bIdx.GetLength(1))
                    throw new Exception("R/G/B Index 尺寸不一致。");

                if (rRule.GetLength(1) != 21 || gRule.GetLength(1) != 21 || bRule.GetLength(1) != 21)
                    throw new Exception($"Rule 欄數必須為 21，實際 R={rRule.GetLength(1)}, " +
                                        $"G={gRule.GetLength(1)}, B={bRule.GetLength(1)}");

                // 一切 OK 才覆寫
                R_Index = rIdx;
                G_Index = gIdx;
                B_Index = bIdx;
                R_Rule = rRule;
                G_Rule = gRule;
                B_Rule = bRule;

                Console.WriteLine(
                    $"[TryLoadClusteringFromCsv] Loaded from baseName={baseName}\r\n" +
                    $"  R_Index = {rIdx.GetLength(0)} x {rIdx.GetLength(1)}\r\n" +
                    $"  R_Rule  = {rRule.GetLength(0)} x {rRule.GetLength(1)}");

                return true;
            }
            catch (Exception ex)
            {
                MessageBox.Show("讀取 CSV 失敗：\r\n" + ex.Message, "Load Clustering CSV");
                // 不要保留半套資料，免得後面 render 出錯訊息更難追
                R_Index = G_Index = B_Index = null;
                R_Rule = G_Rule = B_Rule = null;
                return false;
            }
        }

        /// <summary>
        /// 讀一張 int 矩陣 CSV。容忍：
        ///   1. 開頭/結尾空白
        ///   2. 結尾有空欄（trailing comma）
        ///   3. 完全空白行（跳過）
        ///   4. 各 row 寬度不同（取最長那行的欄數，缺的補 0）
        /// </summary>
        private int[,] LoadIntTableFromCsv(string path)
        {
            var rows = new List<int[]>();
            int maxCols = 0;

            using (StreamReader sr = new StreamReader(path, Encoding.UTF8))
            {
                string line;
                while ((line = sr.ReadLine()) != null)
                {
                    if (string.IsNullOrWhiteSpace(line)) continue;

                    string[] tokens = line.Split(',');
                    var row = new List<int>(tokens.Length);

                    foreach (string t in tokens)
                    {
                        string s = t.Trim();
                        if (s.Length == 0) continue;  // 容忍 trailing comma
                        if (!int.TryParse(s, out int v))
                            throw new Exception($"CSV parse error in {Path.GetFileName(path)}: '{t}' 不是整數");
                        row.Add(v);
                    }

                    if (row.Count == 0) continue;

                    rows.Add(row.ToArray());
                    if (row.Count > maxCols) maxCols = row.Count;
                }
            }

            if (rows.Count == 0)
                throw new Exception($"CSV 為空：{Path.GetFileName(path)}");

            int[,] table = new int[rows.Count, maxCols];
            for (int r = 0; r < rows.Count; r++)
                for (int c = 0; c < rows[r].Length; c++)
                    table[r, c] = rows[r][c];

            return table;
        }
        private void DumpLevelArr(int[] levelArr)
        {
            var sb = new System.Text.StringBuilder();
            sb.AppendLine("===== levelArr dump =====");
            sb.AppendLine($"levelArr.Length = {levelArr.Length}");
            sb.AppendLine();

            sb.Append("lvIdx :");
            for (int i = 0; i < levelArr.Length; i++) sb.AppendFormat(" {0,4}", i);
            sb.AppendLine();

            sb.Append("level :");
            for (int i = 0; i < levelArr.Length; i++) sb.AppendFormat(" {0,4}", levelArr[i]);
            sb.AppendLine();

            sb.AppendLine();
            sb.AppendLine("-- 對應 UI 欄位 --");
            sb.AppendLine($"Level1 (lvIdx=0) = {levelArr[0]}");
            sb.AppendLine($"Level2 (lvIdx=1) = {levelArr[1]}");
            sb.AppendLine($"Level3 (lvIdx=2) = {levelArr[2]}");
            sb.AppendLine($"Level4 (lvIdx=3) = {levelArr[3]}");
            sb.AppendLine($"Level5 (lvIdx=4) = {levelArr[4]}");
            sb.AppendLine($"Level6 (lvIdx=5) = {levelArr[5]}");
            sb.AppendLine($"Level7 (lvIdx=6) = {levelArr[6]}");

            sb.AppendLine();
            sb.AppendLine("-- 對照 CDMC_FixedGrayLevels --");
            int[] tests = { 20, 32, 64, 96, 128, 192, 224 };
            foreach (int g in tests)
            {
                string hit = "(in-between, 走 lerp)";
                for (int i = 0; i < levelArr.Length; i++)
                {
                    if (g == levelArr[i])
                    {
                        hit = $"= Level{i + 1} (lvIdx={i}, 精確命中)";
                        break;
                    }
                }
                if (g < levelArr[0]) hit = $"< Level1 ({levelArr[0]})，走 Seg 2";
                if (g > levelArr[levelArr.Length - 1]) hit = $"> Level7 ({levelArr[levelArr.Length - 1]})，走 Seg 9";
                sb.AppendLine($"gray={g,4}  →  {hit}");
            }

            sb.AppendLine("=========================");

            Console.WriteLine(sb.ToString());

            // 同時寫檔，避免 Console 看不到
            string path = System.IO.Path.Combine(Application.StartupPath, "level_arr_dump.txt");
            System.IO.File.WriteAllText(path, sb.ToString());
        }
        private void DumpRuleLayout()
        {
            // 從 R_Index 找一個實際被用到、且非 0 的 cluster id
            // (cluster 0 通常是 padding 或 background，rule 全 0 看不出 layout)
            int targetCluster = -1;
            int rows = R_Index.GetLength(0);
            int cols = R_Index.GetLength(1);

            for (int y = 0; y < rows && targetCluster < 0; y++)
                for (int x = 0; x < cols && targetCluster < 0; x++)
                    if (R_Index[y, x] > 0)
                        targetCluster = R_Index[y, x];

            if (targetCluster < 0)
            {
                Console.WriteLine("[DumpRuleLayout] 找不到非 0 的 cluster id");
                return;
            }

            if (targetCluster >= R_Rule.GetLength(0))
            {
                Console.WriteLine($"[DumpRuleLayout] cluster id {targetCluster} 超出 R_Rule 範圍");
                return;
            }

            Console.WriteLine("===== R_Rule layout dump =====");
            Console.WriteLine($"R_Rule shape = {R_Rule.GetLength(0)} x {R_Rule.GetLength(1)}");
            Console.WriteLine($"Inspecting cluster id = {targetCluster}");
            Console.WriteLine();

            // 一次印完 21 欄，方便整體比對
            var sb = new System.Text.StringBuilder();
            sb.Append("col   :");
            for (int c = 0; c < 21; c++) sb.AppendFormat(" {0,4}", c);
            Console.WriteLine(sb.ToString());

            sb.Clear();
            sb.Append("value :");
            for (int c = 0; c < 21; c++) sb.AppendFormat(" {0,4}", R_Rule[targetCluster, c]);
            Console.WriteLine(sb.ToString());

            Console.WriteLine();

            // Layout A 假設: 7 欄 rr | 7 欄 rg | 7 欄 rb
            Console.WriteLine("-- Layout A 解讀: [rr × 7][rg × 7][rb × 7] --");
            Console.Write("rr (col 0..6)   :");
            for (int c = 0; c < 7; c++) Console.Write($" {R_Rule[targetCluster, c],4}");
            Console.WriteLine();
            Console.Write("rg (col 7..13)  :");
            for (int c = 7; c < 14; c++) Console.Write($" {R_Rule[targetCluster, c],4}");
            Console.WriteLine();
            Console.Write("rb (col 14..20) :");
            for (int c = 14; c < 21; c++) Console.Write($" {R_Rule[targetCluster, c],4}");
            Console.WriteLine();

            Console.WriteLine();

            // Layout B 假設: L1(r,g,b) | L2(r,g,b) | ... | L7(r,g,b)
            Console.WriteLine("-- Layout B 解讀: [L1.rgb][L2.rgb]...[L7.rgb] --");
            for (int lv = 0; lv < 7; lv++)
            {
                int baseCol = lv * 3;
                Console.WriteLine(
                    $"L{lv + 1} (col {baseCol}..{baseCol + 2}): " +
                    $"r={R_Rule[targetCluster, baseCol],4}  " +
                    $"g={R_Rule[targetCluster, baseCol + 1],4}  " +
                    $"b={R_Rule[targetCluster, baseCol + 2],4}");
            }

            Console.WriteLine("==============================");
        }

        private Bitmap[] CDMC_RenderOneGraySplitted(
            int grayLevel,
            int[] levelArr,
            int hSize, int vSize)
        {
            int idxRows = R_Index.GetLength(0);
            int idxCols = R_Index.GetLength(1);
            int width = idxCols * hSize;
            int height = idxRows * vSize;

            // 計算各個 Index 表 (R, G, B) 獨立的 Rule 貢獻
            // 陣列維度為 [maxClusterId, 3]，裡面依序存著對應的：
            // R_Rule -> rr, rg, rb
            // G_Rule -> gr, gg, gb
            // B_Rule -> br, bg, bb
            float[,] rContrib = CDMC_BuildClusterContribCache(R_Rule, R_Index, grayLevel, levelArr);
            float[,] gContrib = CDMC_BuildClusterContribCache(G_Rule, G_Index, grayLevel, levelArr);
            float[,] bContrib = CDMC_BuildClusterContribCache(B_Rule, B_Index, grayLevel, levelArr);

            // 建立 3 張獨立的彩色 Bitmap，用來呈現 R/G/B 單一面板的實際光學補償結果
            Bitmap bmpR = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
            Bitmap bmpG = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
            Bitmap bmpB = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format24bppRgb);

            var rect = new Rectangle(0, 0, width, height);
            var bdR = bmpR.LockBits(rect, System.Drawing.Imaging.ImageLockMode.WriteOnly, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
            var bdG = bmpG.LockBits(rect, System.Drawing.Imaging.ImageLockMode.WriteOnly, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
            var bdB = bmpB.LockBits(rect, System.Drawing.Imaging.ImageLockMode.WriteOnly, System.Drawing.Imaging.PixelFormat.Format24bppRgb);

            int stride = bdR.Stride;
            byte[] bufR = new byte[stride * height];
            byte[] bufG = new byte[stride * height];
            byte[] bufB = new byte[stride * height];

            try
            {
                Parallel.For(0, idxRows, by =>
                {
                    int y0 = by * vSize;
                    int y1 = Math.Min(y0 + vSize, height);

                    for (int bx = 0; bx < idxCols; bx++)
                    {
                        int rC = R_Index[by, bx];
                        int gC = G_Index[by, bx];
                        int bC = B_Index[by, bx];

                        // === R 影像 (紅光面板) === 
                        // 只看 R_Index 與 R_Rule，產生 rr, rg, rb 存入 R/G/B
                        byte outR_R = (byte)CDMC_Clamp8((int)Math.Round(rContrib[rC, 0])); // rr
                        byte outG_R = (byte)CDMC_Clamp8((int)Math.Round(rContrib[rC, 1])); // rg
                        byte outB_R = (byte)CDMC_Clamp8((int)Math.Round(rContrib[rC, 2])); // rb

                        // === G 影像 (綠光面板) === 
                        // 只看 G_Index 與 G_Rule，產生 gr, gg, gb 存入 R/G/B
                        byte outR_G = (byte)CDMC_Clamp8((int)Math.Round(gContrib[gC, 0])); // gr
                        byte outG_G = (byte)CDMC_Clamp8((int)Math.Round(gContrib[gC, 1])); // gg
                        byte outB_G = (byte)CDMC_Clamp8((int)Math.Round(gContrib[gC, 2])); // gb

                        // === B 影像 (藍光面板) === 
                        // 只看 B_Index 與 B_Rule，產生 br, bg, bb 存入 R/G/B
                        byte outR_B = (byte)CDMC_Clamp8((int)Math.Round(bContrib[bC, 0])); // br
                        byte outG_B = (byte)CDMC_Clamp8((int)Math.Round(bContrib[bC, 1])); // bg
                        byte outB_B = (byte)CDMC_Clamp8((int)Math.Round(bContrib[bC, 2])); // bb

                        int x0 = bx * hSize;
                        int x1 = Math.Min(x0 + hSize, width);

                        for (int y = y0; y < y1; y++)
                        {
                            int rowOffset = y * stride + x0 * 3;
                            for (int x = x0; x < x1; x++)
                            {
                                // 寫入 bmpR (Format24bppRgb 的記憶體順序是 B, G, R)
                                bufR[rowOffset + 0] = outB_R;
                                bufR[rowOffset + 1] = outG_R;
                                bufR[rowOffset + 2] = outR_R;

                                // 寫入 bmpG
                                bufG[rowOffset + 0] = outB_G;
                                bufG[rowOffset + 1] = outG_G;
                                bufG[rowOffset + 2] = outR_G;

                                // 寫入 bmpB
                                bufB[rowOffset + 0] = outB_B;
                                bufB[rowOffset + 1] = outG_B;
                                bufB[rowOffset + 2] = outR_B;

                                rowOffset += 3;
                            }
                        }
                    }
                });

                System.Runtime.InteropServices.Marshal.Copy(bufR, 0, bdR.Scan0, bufR.Length);
                System.Runtime.InteropServices.Marshal.Copy(bufG, 0, bdG.Scan0, bufG.Length);
                System.Runtime.InteropServices.Marshal.Copy(bufB, 0, bdB.Scan0, bufB.Length);
            }
            finally
            {
                bmpR.UnlockBits(bdR);
                bmpG.UnlockBits(bdG);
                bmpB.UnlockBits(bdB);
            }

            return new Bitmap[] { bmpR, bmpG, bmpB };
        }

        // =================================================================================
        //   建立每個 cluster 在目前灰階下對 R/G/B 三個輸出的貢獻表
        //   結果 shape: [maxClusterId + 1, 3]
        //
        //   只計算 index 表中實際出現的 cluster id (未出現的留 0 不影響結果)
        // =================================================================================
        private float[,] CDMC_BuildClusterContribCache(int[,] ruleTable, int[,] idxTable, int gray, int[] levelArr)
        {
            int maxId = 0;
            int rows = idxTable.GetLength(0);
            int cols = idxTable.GetLength(1);

            for (int y = 0; y < rows; y++)
                for (int x = 0; x < cols; x++)
                    if (idxTable[y, x] > maxId)
                        maxId = idxTable[y, x];

            int ruleRows = ruleTable.GetLength(0);
            if (maxId >= ruleRows) maxId = ruleRows - 1;

            float[,] cache = new float[maxId + 1, 3];

            // 只算有用到的 cluster id (用 bitset 標記)
            bool[] used = new bool[maxId + 1];
            for (int y = 0; y < rows; y++)
                for (int x = 0; x < cols; x++)
                {
                    int v = idxTable[y, x];
                    if (v >= 0 && v <= maxId) used[v] = true;
                }

            for (int c = 0; c <= maxId; c++)
            {
                if (!used[c]) continue;
                cache[c, 0] = CDMC_RuleInterp10Seg(ruleTable, c, gray, levelArr, 0);
                cache[c, 1] = CDMC_RuleInterp10Seg(ruleTable, c, gray, levelArr, 1);
                cache[c, 2] = CDMC_RuleInterp10Seg(ruleTable, c, gray, levelArr, 2);
            }

            return cache;
        }
        private float CDMC_RuleInterp10Seg(int[,] ruleTable, int cluster, int gray, int[] levels, int outChannel)
        {
            int n = levels.Length; // 預期 = 7

            // Seg 1 : < 0 不補償
            if (gray < 0) return 0f;

            // Seg 10: > 255 不補償
            if (gray > 255) return 0f;

            // Seg 2 : 0 ~ L1
            if (gray < levels[0])
            {
                float r1 = CDMC_RuleAt(ruleTable, cluster, 0, outChannel);
                return r1 * gray / levels[0];
            }

            // Seg 9 : > L7 且 <= 255 → 用最後一段的斜率外推
            if (gray > levels[n - 1])
            {
                float rN1 = CDMC_RuleAt(ruleTable, cluster, n - 2, outChannel);  // r6
                float rN = CDMC_RuleAt(ruleTable, cluster, n - 1, outChannel);   // r7
                int span = levels[n - 1] - levels[n - 2];
                float slope = span == 0 ? 0f : (rN - rN1) / span;
                return rN + slope * (gray - levels[n - 1]);
            }

            // Seg 3 ~ 8 : 內部區段 (L1 ~ L7)
            for (int i = 0; i < n - 1; i++)
            {
                if (gray >= levels[i] && gray <= levels[i + 1])
                {
                    float vLo = CDMC_RuleAt(ruleTable, cluster, i, outChannel);
                    float vHi = CDMC_RuleAt(ruleTable, cluster, i + 1, outChannel);
                    int span = levels[i + 1] - levels[i];
                    if (span == 0) return vLo;
                    float t = (float)(gray - levels[i]) / span;
                    return vLo + (vHi - vLo) * t;
                }
            }

            return 0f;
        }

        // =================================================================================
        //   讀取某 cluster、某 level、某輸出 channel 的 rule 值
        //   邏輯：col = lvIdx * 3 + outChannel
        //   outChannel: 0=R, 1=G, 2=B
        // =================================================================================
        private float CDMC_RuleAt(int[,] ruleTable, int cluster, int lvIdx, int outChannel)
        {
            int rows = ruleTable.GetLength(0);
            int cols = ruleTable.GetLength(1);

            if (cluster < 0 || cluster >= rows) return 0f;
            if (lvIdx < 0 || lvIdx >= 7) return 0f;

            // 恢復為原始正確的邏輯
            int col = lvIdx * 3 + outChannel;
            if (col < 0 || col >= cols) return 0f;

            return ruleTable[cluster, col];
        }

        private int CDMC_Clamp8(int v)
        {
            if (v < 0) return 0;
            if (v > 255) return 255;
            return v;
        }

        private void level1_TextChanged(object sender, EventArgs e)
        {

        }

        private void textBox9_TextChanged(object sender, EventArgs e)
        {

        }

        private void CDMC_Package_Click(object sender, EventArgs e)
        {
            try
            {
                if (R_Index == null || G_Index == null || B_Index == null ||
                    R_Rule == null || G_Rule == null || B_Rule == null)
                {
                    MessageBox.Show("尚未有 Clustering 結果，請先執行分群。", "CDMC Package");
                    return;
                }

                if (blocksize_H.SelectedItem == null || blocksize_W.SelectedItem == null)
                {
                    MessageBox.Show("請先選擇 Block Height / Block Width。", "CDMC Package");
                    return;
                }

                int blockHeight = int.Parse(blocksize_H.SelectedItem.ToString());
                int blockWidth = int.Parse(blocksize_W.SelectedItem.ToString());
                int lutBits = int.Parse(CDMC_Bit.Text);
                int expectedHeight = 0;

                using (FolderBrowserDialog fbd = new FolderBrowserDialog())
                {
                    fbd.Description = "Select package output folder";

                    if (fbd.ShowDialog() != DialogResult.OK)
                        return;

                    string outputRoot = fbd.SelectedPath;

                    CDMC_Lib.CDMC_Lib lib = new CDMC_Lib.CDMC_Lib();

                    ClusteringResult result = new ClusteringResult
                    {
                        R_Index = R_Index,
                        G_Index = G_Index,
                        B_Index = B_Index,
                        R_Rule = R_Rule,
                        G_Rule = G_Rule,
                        B_Rule = B_Rule
                    };

                    CdmcBinConfig config = new CdmcBinConfig
                    {
                        DmcEnable = 1,
                        HSize = blockWidth,
                        VSize = blockHeight,
                        LutBits = lutBits,

                        // 直接沿用原本 UI 的灰階設定
                        LevelB = int.Parse(levelB.Text),
                        Level1 = int.Parse(level1.Text),
                        Level2 = int.Parse(level2.Text),
                        Level3 = int.Parse(level3.Text),
                        Level4 = int.Parse(level4.Text),
                        Level5 = int.Parse(level5.Text),
                        Level6 = int.Parse(level6.Text),
                        Level7 = int.Parse(level7.Text),
                        LevelW = int.Parse(levelW.Text),

                        // 若 expectedHeight > 0 則可改成 expectedHeight
                        // 否則由 Library 依壓縮後高度自動帶入
                        VActive = 0,
                        PacketNum = 0,
                        TransNum = 0,

                        // 這份完整 Bin Format 的 reg payload 固定為 320 bytes (0x0006~0x0145)
                        RegSectionBytes = 320
                    };

                    PackageResult pack = lib.PackageClusteringTables(
                        result,
                        blockHeight,
                        blockWidth,
                        lutBits,
                        expectedHeight,
                        outputRoot,
                        config
                    );

                    MessageBox.Show(
                        $"Package 完成\r\n\r\n" +
                        $"Output Root   : {pack.OutputRoot}\r\n" +
                        $"BigTable CSV  : {pack.BigTableCsvPath}\r\n" +
                        $"LUT1 HEX      : {pack.Lut1HexPath}\r\n" +
                        $"LUT1 BIN      : {pack.Lut1BinaryPath}\r\n" +
                        $"Reg CSV       : {pack.RegCsvPath}\r\n" +
                        $"Reg BIN       : {pack.RegBinaryPath}\r\n" +
                        $"LUT2 BIN      : {pack.Lut2BinaryPath}\r\n" +
                        $"New BIN       : {pack.CombinedBinPath}\r\n\r\n" +
                        $"Packet Count  : {pack.PacketCount}\r\n" +
                        $"Compressed Row: {pack.BigTableCompressedLineCount}\r\n" +
                        $"Reg Bytes     : {pack.RegByteCount}\r\n" +
                        $"LUT2 Bytes    : {pack.Lut2ByteCount}\r\n" +
                        $"BIN Bytes     : {pack.CombinedBinByteCount}\r\n\r\n" +
                        $"Rule HEX 輸出仍位於 lut2_output 資料夾",
                        "CDMC Package");
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "CDMC Package Error");
            }
        }
    }
    public class OptimizerResult
    {
        public bool ok { get; set; }
        public string output_bmp { get; set; }

        public double[] R_opt { get; set; }
        public double[] G_opt { get; set; }
        public double[] B_opt { get; set; }

        public ConeCoverage cone_coverage { get; set; }

        public double min_cone_coverage { get; set; }
        public double min_cone_coverage_percent { get; set; }

        public bool feasible { get; set; }
        public string cone_fail_colors { get; set; }

        public string message { get; set; }
        public string error { get; set; }
    }

    public class ConeCoverage
    {
        public double R { get; set; }
        public double G { get; set; }
        public double B { get; set; }

        public double R_percent { get; set; }
        public double G_percent { get; set; }
        public double B_percent { get; set; }
    }
}