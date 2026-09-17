using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Text;
using System.Diagnostics;
using System.Windows.Forms;
using DMC_Lib;
using CDMC_Lib;
using System.Threading;
using System.Threading.Tasks;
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
                //    C:\Users\User\Desktop\報告\2026\志揚\DMC_Example_7_level\Function_test\bin\x64\Debug\clustering_bridge.exe
                if (!File.Exists(exePath))
                    throw new Exception("找不到 clustering_bridge.exe，請確認 EXE 放在 Debug 資料夾。");

                Clustering.Enabled = false;
                Cursor = Cursors.WaitCursor;

                CDMC_Lib.CDMC_Lib lib = new CDMC_Lib.CDMC_Lib();
                lib.SetImages(bmpR, bmpG, bmpB);

                ClusteringResult result = await Task.Run(() =>
                {
                    return lib.RunClustering(method, k, exePath);              //    method = 1;     k == 16384  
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






        private void button1_Click(object sender, EventArgs e)
        {
            try
            {
                string portName = "COM4";
                string FolderPath = @"C:\1036x6602";




                //string FolderPath = @"C:\Users\User\Desktop\報告\2026\RVS";

                //string FolderPath = @"C:\Users\User\Desktop\報告\2026\LIC\1036x660";

                //string FolderPath = @"C:\Users\User\Desktop\報告\2026\RVS\TEST3_1036_660";    

                
                System.Diagnostics.Stopwatch sw = new System.Diagnostics.Stopwatch();     sw.Start();     // 建立並啟動計時器



                CDMC_Lib.CDMC_Lib lib = new CDMC_Lib.CDMC_Lib();
                // 執行目標函式
                //lib.CDMC3(FolderPath, portName); ////測試用

                lib.Step2_RunClustering(FolderPath, portName);



                int err = 1;




                /*
                err = lib.Step2_RunClustering(FolderPath, portName); ////測試用
                if (err != 0)
                {
                    MessageBox.Show("Step2_RunClustering 錯誤");
                }
                err = lib.Step3_uartFLASH(FolderPath, portName); ////測試用
                if (err != 0)
                {
                    MessageBox.Show("Step3_uartFLASH 錯誤");
                }





                byte R = 10;
                byte G = 100;
                byte B = 10;
                err = lib.RGB_test(portName, R, G, B, 1);
                if (err != 0)
                {
                    MessageBox.Show("RGB_test 錯誤");
                }
                 */






                sw.Stop();   // 停止計時
                string message = string.Format("執行完成！\n總花費時間: {0:mm\\:ss\\.fff}", sw.Elapsed);   // 顯示結果
                MessageBox.Show(message, "執行結果");
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Clustering Error");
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