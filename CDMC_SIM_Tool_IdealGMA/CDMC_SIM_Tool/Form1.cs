using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Threading.Tasks;
using System.Windows.Forms;
using MathNet.Numerics.Interpolation;
using MathNet.Numerics.LinearAlgebra.Double;
using MathNet.Numerics.LinearAlgebra;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace CDMC_SIM_Tool {

    public partial class Form1 :Form {

        public sealed class FolderPicker {
            public string Title { get; set; } = "Select Folder";
            public string InitialFolder { get; set; } = "";

            public bool ShowDialog(IntPtr ownerHandle, out string selectedPath) {
                selectedPath = "";

                var dialog = (IFileDialog)new FileOpenDialog();

                try
                {
                    // Options
                    dialog.GetOptions(out uint options);
                    options |= (uint)FOS.FOS_PICKFOLDERS;      // pick folders
                    options |= (uint)FOS.FOS_FORCEFILESYSTEM;  // file system only
                    options |= (uint)FOS.FOS_PATHMUSTEXIST;    // must exist
                    dialog.SetOptions(options);

                    if (!string.IsNullOrWhiteSpace(Title))
                        dialog.SetTitle(Title);

                    // Set initial folder if valid
                    if (!string.IsNullOrWhiteSpace(InitialFolder) &&
                        TryCreateItemFromPath(InitialFolder, out IShellItem folderItem))
                    {
                        dialog.SetFolder(folderItem);
                    }

                    // Show dialog
                    int hr = dialog.Show(ownerHandle);
                    if (hr != 0) return false; // Cancel or error

                    dialog.GetResult(out IShellItem item);
                    item.GetDisplayName(SIGDN.SIGDN_FILESYSPATH, out IntPtr pszString);

                    try
                    {
                        selectedPath = Marshal.PtrToStringUni(pszString);
                        return !string.IsNullOrWhiteSpace(selectedPath);
                    }
                    finally
                    {
                        Marshal.FreeCoTaskMem(pszString);
                    }
                }
                finally
                {
                    Marshal.ReleaseComObject(dialog);
                }
            }

            private static bool TryCreateItemFromPath(string path, out IShellItem item) {
                item = null;
                int hr = SHCreateItemFromParsingName(path, IntPtr.Zero, typeof(IShellItem).GUID, out item);
                return hr == 0 && item != null;
            }

            // ===== COM Interop =====

            [ComImport]
            [Guid("DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7")]
            private class FileOpenDialog { }

            [ComImport]
            [Guid("42F85136-DB7E-439C-85F1-E4075D135FC8")]
            [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
            private interface IFileDialog {
                [PreserveSig] int Show(IntPtr parent);
                void SetFileTypes(uint cFileTypes, IntPtr rgFilterSpec);
                void SetFileTypeIndex(uint iFileType);
                void GetFileTypeIndex(out uint piFileType);
                void Advise(IntPtr pfde, out uint pdwCookie);
                void Unadvise(uint dwCookie);
                void SetOptions(uint fos);
                void GetOptions(out uint pfos);
                void SetDefaultFolder(IShellItem psi);
                void SetFolder(IShellItem psi);
                void GetFolder(out IShellItem ppsi);
                void GetCurrentSelection(out IShellItem ppsi);
                void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string pszName);
                void GetFileName(out IntPtr pszName);
                void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string pszTitle);
                void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string pszText);
                void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string pszLabel);
                void GetResult(out IShellItem ppsi);
                void AddPlace(IShellItem psi, int fdap);
                void SetDefaultExtension([MarshalAs(UnmanagedType.LPWStr)] string pszDefaultExtension);
                void Close(int hr);
                void SetClientGuid(ref Guid guid);
                void ClearClientData();
                void SetFilter(IntPtr pFilter);
            }

            [ComImport]
            [Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE")]
            [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
            private interface IShellItem {
                void BindToHandler(IntPtr pbc, ref Guid bhid, ref Guid riid, out IntPtr ppv);
                void GetParent(out IShellItem ppsi);
                void GetDisplayName(SIGDN sigdnName, out IntPtr ppszName);
                void GetAttributes(uint sfgaoMask, out uint psfgaoAttribs);
                void Compare(IShellItem psi, uint hint, out int piOrder);
            }

            private enum SIGDN :uint {
                SIGDN_FILESYSPATH = 0x80058000
            }

            [Flags]
            private enum FOS :uint {
                FOS_PICKFOLDERS = 0x00000020,
                FOS_FORCEFILESYSTEM = 0x00000040,
                FOS_PATHMUSTEXIST = 0x00000800
            }

            [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = true)]
            private static extern int SHCreateItemFromParsingName(
                [MarshalAs(UnmanagedType.LPWStr)] string pszPath,
                IntPtr pbc,
                [MarshalAs(UnmanagedType.LPStruct)] Guid riid,
                [MarshalAs(UnmanagedType.Interface)] out IShellItem ppv);
        }

        string[] colorCode = { "R", "G", "B"/*, "W"*/ };
        string[] colorFeature = { "X", "Y", "Z" };
        int[] ResolutionWH = { 1920, 1080 }; //default
        string[] GL_set;

        int[] LocalWH = { 1, 1 };
        int[] LocalAddr = { 0, 0 };

        string FolderPath;
        string[] fileList;
        //string FolderPathSTD;
        string[] fileListSTD;

        string CSV_FolderPath;
        string BMP_FolderPath;
        string Std_FolderPath;

        new bool[] Enabled = { true, true, true, true };
        private delegate void FormEnabled(bool[] GroupBoxEnabled);

        public Form1() {
            InitializeComponent();
        }

        //For UI Enable
        public void EnabledSW(bool SW) {
            for (int index = 0; index < Enabled.Length; index++)
            {
                Enabled[index] = SW;
            }
        }
        public void GroupBoxEnabled(bool[] Enabled) {
            groupBox1.Enabled = Enabled[0];
            groupBox2.Enabled = Enabled[1];
            groupBox3.Enabled = Enabled[2];
            groupBox4.Enabled = Enabled[3];
        }

        //Set Resolution
        private void Resolution_Set_Click(object sender, EventArgs e) {
            try
            {
                ResolutionWH[0] = Convert.ToInt32(textBoxRow.Text);
                ResolutionWH[1] = Convert.ToInt32(textBoxCol.Text);
                groupBox2.Enabled = true;
                groupBox3.Enabled = false;
                groupBox4.Enabled = false;
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }
        //Set GrayLevel
        private void Set_GL_Click(object sender, EventArgs e) {
            try
            {
                GL_set = new string[7];
                GL_set[0] = GL0.Text;
                GL_set[1] = GL1.Text;
                GL_set[2] = GL2.Text;
                GL_set[3] = GL3.Text;
                GL_set[4] = GL4.Text;
                GL_set[5] = GL5.Text;
                GL_set[6] = GL6.Text;

                groupBox3.Enabled = true;
                groupBox4.Enabled = false;
                textBox_FolderPath.Text = "";
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        //Get Raw Data
        private void ButtonGetFolder_Click(object sender, EventArgs e) {
            Button btn = (Button)sender;
            string Path = "E://MEA";

            try
            {
                var picker = new FolderPicker
                {
                    Title = "Select Folder",
                    InitialFolder = Path
                };

                if (picker.ShowDialog(this.Handle, out string selectedFolder))
                {
                    FolderPath = selectedFolder;
                    textBox_FolderPath.Text = FolderPath;

                    SearchFiles(0, FolderPath, checkBox_Expand.Checked);
                    PrintFileList(fileList);
                    groupBox4.Enabled = true;
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private string FindCsvByCondition(string folder, string color, string gl, string ft, bool useRExpanded, bool useFT) {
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
        private static bool IsRglExpandExact(string fileName) {
            if (fileName == null) return false;
            if (!fileName.EndsWith("_expand.csv", StringComparison.OrdinalIgnoreCase)) return false;
            if (!fileName.StartsWith("R", StringComparison.OrdinalIgnoreCase)) return false;
            var middle = fileName.Substring(1, fileName.Length - "_expand.csv".Length - 1); 
            return middle.All(char.IsDigit);
        }
        private void PrintFileList(string[] filelist) {
            foreach (string file in filelist)
            {
                Console.WriteLine(file);
            }
        }
        private void SearchFiles(int path, string folder, bool useRExpanded) {
            try
            {
                if (!Directory.Exists(folder))
                    throw new DirectoryNotFoundException($"找不到資料夾：{folder}");

                bool useFT = radioBtnLIC.Checked;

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
                                    {
                                        results.Add(hit);
                                    }
                                    else
                                    {
                                        // ★ 關鍵：直接丟 Exception
                                        throw new FileNotFoundException(
                                            $"缺少檔案：{color}{gl}_{ft}\n資料夾：{folder}");
                                    }
                                }
                            }
                            else
                            {
                                var hit = FindCsvByCondition(folder, color, gl, "X", useRExpanded, useFT: false);

                                if (hit != null)
                                {
                                    results.Add(hit);
                                }
                                else
                                {
                                    // ★ 關鍵：直接丟 Exception
                                    throw new FileNotFoundException(
                                        $"缺少檔案：{color}{gl}\n資料夾：{folder}");
                                }
                            }
                        }
                    }

                    fileList = results.ToArray();

                    if (fileList.Length == 0)
                        throw new FileNotFoundException("未找到任何符合條件的 CSV 檔案（path == 0）。");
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
                        {
                            picks.Add(picked);
                        }
                        else
                        {
                            // ★ 關鍵：直接丟 Exception
                            throw new FileNotFoundException(
                                $"未找到代表檔（color={color}）\n資料夾：{folder}");
                        }
                    }

                    fileListSTD = picks.ToArray();
                }
                else
                {
                    throw new ArgumentOutOfRangeException(nameof(path), "path 只能是 0 或 1");
                }
            }
            catch (Exception ex)
            {
                // ★ 統一在這裡顯示錯誤視窗並中止
                MessageBox.Show(
                    ex.Message,
                    "檔案錯誤",
                    MessageBoxButtons.OK,
                    MessageBoxIcon.Error);
            }
        }
        public static void Get_csv_width_height(string csv_data_path, ref int height, ref int width) {
            height = 0;
            string[] ReadLine_Array;
            using (StreamReader SR = new StreamReader(csv_data_path))
            {
                string Line;
                while ((Line = SR.ReadLine()) != null)
                {
                    ReadLine_Array = Line.Split(',');
                    if (ReadLine_Array[ReadLine_Array.Length - 1] == "")
                        for (int i = 0; i <= ReadLine_Array.Length - 1; i++)
                            width = i;
                    else
                        for (int i = 0; i <= ReadLine_Array.Length; i++)
                            width = i;
                    height++;
                }
            }
        }
        public static void Get_csv_data(string csv_data_path, ref string[,] Data) {
            try
            {
                string[] ReadLine_Array;
                using (StreamReader SR = new StreamReader(csv_data_path))
                {
                    string Line;
                    string[,] Data_int = new string[Data.GetLength(0), Data.GetLength(1)];
                    int num = 0;
                    int i = 0;
                    while ((Line = SR.ReadLine()) != null && num < Data.GetLength(0))
                    {
                        ReadLine_Array = Line.Split(',');
                        for (i = 0; i < ReadLine_Array.Length; i++)
                            Data[num, i] = ReadLine_Array[i];
                        num++;
                    }
                    Console.Write("");
                }
            }
            catch (FormatException e)
            {
                MessageBox.Show("Csv data was wrong, please check your csv data.\n" + e.Message);
                return;
            }
            catch (FileNotFoundException e) { MessageBox.Show("The file was not found.\n" + e.Message); }
            catch (DirectoryNotFoundException e) { MessageBox.Show("The directory was not found.\n" + e.Message); }
            catch (IOException e) { MessageBox.Show("The file could not be opened.\n" + e.Message); }
        }

        public float[,,,] GetLvProcess(string[] FileList) {
            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B
            //dimension 4: GL
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] LvMatrix = new float[ROW, COL, 3, 3];
            string[,] csvdata = new string[ROW* 3 + 4, COL];

            for (int GL = 0; GL < GL_set.Length; GL++)
            {
                for (int color = 0; color < colorCode.Length; color++)
                {
                    Get_csv_data(FileList[GL_set.Length * color + GL], ref csvdata);
                    GetLvMatrix(csvdata, color, GL, LvMatrix, false);
                }
            }

            return LvMatrix;
        }
        public float[,,,] GetLvProcess(string[] FileList, int GL) {
            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B
            //dimension 4: GL
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] LvMatrix = new float[ROW, COL, 3, 3];
            string[,] csvdata = new string[ROW * 3 + 4, COL];

            int indexStr = 0;
            if (GL == 0)
                indexStr = 0;
            else if (GL == 6)
                indexStr = 4;
            else
                indexStr = GL - 1;

            for (int index = 0; index < 3; index++)
            {
                for (int color = 0; color < colorCode.Length; color++)
                {
                    Get_csv_data(FileList[GL_set.Length * color + indexStr + index], ref csvdata);
                    GetLvMatrix(csvdata, color, index, LvMatrix, false);
                }
            }

            return LvMatrix;
        }
        public float[,,,] GetLvProcess(string[] FileList, int GL, bool Useft) {
            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B
            //dimension 4: GL
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] LvMatrix = new float[ROW, COL, 3, 3];

            if (Useft)
            {
                string[,] csvdata = new string[ROW, COL];

                int indexStr = 0;
                if (GL == 0)
                    indexStr = 0;
                else if (GL == 6)
                    indexStr = 4;
                else
                    indexStr = GL - 1;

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
                if (GL == 0)
                    indexStr = 0;
                else if (GL == 6)
                    indexStr = 4;
                else
                    indexStr = GL - 1;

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
        public void GetLvMatrix(string[,] csvdata, int index, int GL, float[,,,] LvMatrix, bool Useft) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            int total = ROW * COL;

            if (Useft)
            {
                Parallel.For(0, total, idx =>
                {
                    int row = idx / COL;
                    int col = idx % COL;

                    LvMatrix[row, col, index, GL] = float.Parse(csvdata[row, col]);
                    //LvMatrix[row, col, index, GL] = float.Parse(csvdata[row + ROW + 3, col]);
                });
            }
            else
            {
                Parallel.For(0, total, idx =>
                {
                    int row = idx / COL;
                    int col = idx % COL;

                    LvMatrix[row, col, index, GL] = float.Parse(csvdata[2 + row, col]);
                    //LvMatrix[row, col, index, GL] = float.Parse(csvdata[row + ROW + 3, col]);
                });
            }

        }
        public void GetCMProcess(string[] FileList, string[] FileListSTD, int GL, ref float[,,,] ColorMatrix, ref float[,] stdMatrix, ref bool LvLow, bool Useft) {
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
                    //Get_stdDev(color, csvdata, stdMatrix);
                    Get_stdDev_ZScore(color, csvdata, stdMatrix, kNeg: 3f, kPos: 7f);
                }
            }

            LvLow = false;
            if (checkBoxRGB.Checked)
                TransColorCoordinationRGB(ref stdMatrix);
            if (checkBoxW.Checked)
                LvLow = TransColorCoordination_ForceW(ref stdMatrix, GL);
        }
        public void GetColorMatrix(string[,] csvdata, int index, int GL, float[,,,] ColorMatrix) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            int total = ROW * COL;

            Parallel.For(0, total, idx =>
            {
                int row = idx / COL;
                int col = idx % COL;


                // swap 0.1
                ColorMatrix[row, col, index, 0] = float.Parse(csvdata[row + 2, col]);
                ColorMatrix[row, col, index, 1] = float.Parse(csvdata[row + ROW + 3, col]);
                ColorMatrix[row, col, index, 2] = float.Parse(csvdata[row + (2 * ROW) + 4, col]);
                ColorMatrix[row, col, index, 3] = ColorMatrix[row, col, index, 0] / (ColorMatrix[row, col, index, 0] + ColorMatrix[row, col, index, 1] + ColorMatrix[row, col, index, 2]);
                ColorMatrix[row, col, index, 4] = ColorMatrix[row, col, index, 1] / (ColorMatrix[row, col, index, 0] + ColorMatrix[row, col, index, 1] + ColorMatrix[row, col, index, 2]);
                ColorMatrix[row, col, index, 5] = 1 - ColorMatrix[row, col, index, 3] - ColorMatrix[row, col, index, 4];
            });
        }
        public void RemapLICdata(string[,] LICdata, ref string[,] RVSdata, int ft) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];

            var index = 0;
            if (ft == 0) index = 1;
            else if (ft == 1) index = 0;
            else index = 2;

            var str = index * (ROW + 1) + 1;

            for(int row = 0; row < ROW; row++)
            {
                for(int col = 0; col < COL; col++)
                {
                    RVSdata[row + str + 1, col] = LICdata[row, col];
                }
            }
        }

        //Get Average std
        public void Get_std(int index, string[,] csvdata, float[,] stdMatrix) {
            float X_tmp = 0, X_std;
            float Y_tmp = 0, Y_std;
            float Z_tmp = 0, Z_std;
            for (int i = 1; i < csvdata.GetLength(0); i++)
            {
                X_tmp = X_tmp + float.Parse(csvdata[i, 1]);
                Y_tmp = Y_tmp + float.Parse(csvdata[i, 2]);
                Z_tmp = Z_tmp + float.Parse(csvdata[i, 3]);
            }
            X_std = X_tmp / (csvdata.GetLength(0) - 1);
            Y_std = Y_tmp / (csvdata.GetLength(0) - 1);
            Z_std = Z_tmp / (csvdata.GetLength(0) - 1);

            stdMatrix[index, 0] = X_std;
            stdMatrix[index, 1] = Y_std;
            stdMatrix[index, 2] = Z_std;
            stdMatrix[index, 3] = X_std / (X_std + Y_std + Z_std);
            stdMatrix[index, 4] = Y_std / (X_std + Y_std + Z_std);
            stdMatrix[index, 5] = 1 - stdMatrix[index, 3] - stdMatrix[index, 4];
        }
        //Get stdDev
        public void Get_stdDev(int index, string[,] csvdata, float[,] stdMatrix) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];

            //int X_addr = 2, Y_addr = ROW + 3, Z_addr = (2 * ROW) + 4;
            int X_addr = ROW + 3, Y_addr = 2, Z_addr = (2 * ROW) + 4;

            //int std_tar_size_x = 1080, std_tar_size_y = 1920;
            int std_tar_size_x = 300, std_tar_size_y = 300;
            //int std_tar_size_x = 100, std_tar_size_y = 200;
            //int std_tar_size_x = 192, std_tar_size_y = 180;
            int std_tar_addr_x = (COL / 2) - (std_tar_size_x / 2), std_tar_addr_y = (ROW / 2) - (std_tar_size_y / 2);
            //int std_tar_addr_x = 1535, std_tar_addr_y = 539;
            //int std_tar_addr_x = 359, std_tar_addr_y = 0;

            float X_tmp = 0, X_std, X_mean, X_stdDev = 0, XoutlierMax, XoutlierMin;
            float Y_tmp = 0, Y_std, Y_mean, Y_stdDev = 0, YoutlierMax, YoutlierMin;
            float Z_tmp = 0, Z_std, Z_mean, Z_stdDev = 0, ZoutlierMax, ZoutlierMin;

            for (int i = 0; i < std_tar_size_y; i++)
            {
                for (int j = 0; j < std_tar_size_x; j++)
                {
                    X_tmp += float.Parse(csvdata[std_tar_addr_y + X_addr + i, std_tar_addr_x + j]);
                    Y_tmp += float.Parse(csvdata[std_tar_addr_y + Y_addr + i, std_tar_addr_x + j]);
                    Z_tmp += float.Parse(csvdata[std_tar_addr_y + Z_addr + i, std_tar_addr_x + j]);
                }
            }

            X_mean = X_tmp / (std_tar_size_x * std_tar_size_y);
            Y_mean = Y_tmp / (std_tar_size_x * std_tar_size_y);
            Z_mean = Z_tmp / (std_tar_size_x * std_tar_size_y);

            for (int i = 0; i < std_tar_size_y; i++)
            {
                for (int j = 0; j < std_tar_size_x; j++)
                {
                    X_stdDev += (float)Math.Pow(float.Parse(csvdata[std_tar_addr_y + X_addr + i, std_tar_addr_x + j]) - X_mean, 2);
                    Y_stdDev += (float)Math.Pow(float.Parse(csvdata[std_tar_addr_y + Y_addr + i, std_tar_addr_x + j]) - Y_mean, 2);
                    Z_stdDev += (float)Math.Pow(float.Parse(csvdata[std_tar_addr_y + Z_addr + i, std_tar_addr_x + j]) - Z_mean, 2);
                }
            }

            X_stdDev = (float)Math.Sqrt(X_stdDev / (std_tar_size_x * std_tar_size_y));
            Y_stdDev = (float)Math.Sqrt(Y_stdDev / (std_tar_size_x * std_tar_size_y));
            Z_stdDev = (float)Math.Sqrt(Z_stdDev / (std_tar_size_x * std_tar_size_y));

            XoutlierMax = X_mean + 3 * X_stdDev;
            YoutlierMax = Y_mean + 3 * Y_stdDev;
            ZoutlierMax = Z_mean + 3 * Z_stdDev;

            XoutlierMin = X_mean - 3 * X_stdDev;
            YoutlierMin = Y_mean - 3 * Y_stdDev;
            ZoutlierMin = Z_mean - 3 * Z_stdDev;

            int n = 0;
            X_tmp = 0;
            Y_tmp = 0;
            Z_tmp = 0;

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    float X_val = float.Parse(csvdata[row + X_addr, col]);
                    float Y_val = float.Parse(csvdata[row + Y_addr, col]);
                    float Z_val = float.Parse(csvdata[row + Z_addr, col]);

                    bool isXValid = X_val > XoutlierMin && X_val < XoutlierMax;
                    bool isYValid = Y_val > YoutlierMin && Y_val < YoutlierMax;
                    bool isZValid = Z_val > ZoutlierMin && Z_val < ZoutlierMax;

                    if (isXValid && isYValid && isZValid)
                    {
                        if (Y_val > 0.05f)
                        {
                            X_tmp += X_val;
                            Y_tmp += Y_val;
                            Z_tmp += Z_val;
                            n++;
                        }
                    }
                }
            }

            X_std = X_tmp / n;
            Y_std = Y_tmp / n;
            Z_std = Z_tmp / n;

            stdMatrix[index, 0] = X_std;
            stdMatrix[index, 1] = Y_std;
            stdMatrix[index, 2] = Z_std;
            stdMatrix[index, 3] = X_std / (X_std + Y_std + Z_std);
            stdMatrix[index, 4] = Y_std / (X_std + Y_std + Z_std);
            stdMatrix[index, 5] = 1 - stdMatrix[index, 3] - stdMatrix[index, 4];
        }
        public void Get_stdDev_ZScore( int index, string[,] csvdata, float[,] stdMatrix, float kNeg = 3f, float kPos = 7f) 
        {
            int ROW = ResolutionWH[0];
            int COL = ResolutionWH[1];

            // X / Y / Z 在 CSV 裡的起始列
            int X_addr = ROW + 3;
            int Y_addr = 2;
            int Z_addr = (2 * ROW) + 4;

            // 中央區塊大小
            const int regionWidth = 100;
            const int regionHeight = 100;
            //const int regionWidth = 500;
            //const int regionHeight = 100;

            int regionXoffset = 0;
            int regionYoffset = 0;
            //int regionXoffset = 20;
            //int regionYoffset = 0;

            int regionStartX = (COL / 2) - (regionWidth / 2) + regionXoffset;
            int regionStartY = (ROW / 2) - (regionHeight / 2) + regionYoffset;
            int regionPixelCount = regionWidth * regionHeight;

            // ===== 1. 中央區塊：計算 X/Y/Z 平均值 =====
            double sumX = 0.0;
            double sumY = 0.0;
            double sumZ = 0.0;

            for (int i = 0; i < regionHeight; i++)
            {
                int rowX = regionStartY + X_addr + i;
                int rowY = regionStartY + Y_addr + i;
                int rowZ = regionStartY + Z_addr + i;

                for (int j = 0; j < regionWidth; j++)
                {
                    int col = regionStartX + j;

                    float xVal = float.Parse(csvdata[rowX, col]);
                    float yVal = float.Parse(csvdata[rowY, col]);
                    float zVal = float.Parse(csvdata[rowZ, col]);

                    sumX += xVal;
                    sumY += yVal;
                    sumZ += zVal;
                }
            }

            float X_mean = (float)(sumX / regionPixelCount);
            float Y_mean = (float)(sumY / regionPixelCount);
            float Z_mean = (float)(sumZ / regionPixelCount);

            // ===== 2. 中央區塊：計算標準差 =====
            double varX = 0.0;
            double varY = 0.0;
            double varZ = 0.0;

            for (int i = 0; i < regionHeight; i++)
            {
                int rowX = regionStartY + X_addr + i;
                int rowY = regionStartY + Y_addr + i;
                int rowZ = regionStartY + Z_addr + i;

                for (int j = 0; j < regionWidth; j++)
                {
                    int col = regionStartX + j;

                    float xVal = float.Parse(csvdata[rowX, col]);
                    float yVal = float.Parse(csvdata[rowY, col]);
                    float zVal = float.Parse(csvdata[rowZ, col]);

                    varX += Math.Pow(xVal - X_mean, 2);
                    varY += Math.Pow(yVal - Y_mean, 2);
                    varZ += Math.Pow(zVal - Z_mean, 2);
                }
            }

            float X_stdDev = (float)Math.Sqrt(varX / regionPixelCount);
            float Y_stdDev = (float)Math.Sqrt(varY / regionPixelCount);
            float Z_stdDev = (float)Math.Sqrt(varZ / regionPixelCount);

            // ===== 3. 全畫面掃描，用 z-score 判斷是否為有效點 =====
            double accX = 0.0;
            double accY = 0.0;
            double accZ = 0.0;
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

                    // 避免 stdDev = 0 時除以 0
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
                stdMatrix[index, 0] = 0;
                stdMatrix[index, 1] = 0;
                stdMatrix[index, 2] = 0;
                stdMatrix[index, 3] = 0;
                stdMatrix[index, 4] = 0;
                stdMatrix[index, 5] = 0;
                return;
            }

            // ===== 4. 有效點平均 & xy =====
            float X_std = (float)(accX / n);
            float Y_std = (float)(accY / n);
            float Z_std = (float)(accZ / n);

            float XYZ_sum = X_std + Y_std + Z_std;

            stdMatrix[index, 0] = X_std;
            stdMatrix[index, 1] = Y_std;
            stdMatrix[index, 2] = Z_std;

            stdMatrix[index, 3] = X_std / XYZ_sum; // x
            stdMatrix[index, 4] = Y_std / XYZ_sum; // y
            stdMatrix[index, 5] = 1f - stdMatrix[index, 3] - stdMatrix[index, 4]; // z
        }

        //Get std from csv
        public void Get_stdMatrix(int index, int GL, string[,] csvdata, float[,] stdMatrix) {
            stdMatrix[index, 0] = float.Parse(csvdata[GL, 0]);
            stdMatrix[index, 1] = float.Parse(csvdata[GL, 1]);
            stdMatrix[index, 2] = float.Parse(csvdata[GL, 2]);
            stdMatrix[index, 3] = float.Parse(csvdata[GL, 3]);
            stdMatrix[index, 4] = float.Parse(csvdata[GL, 4]);
            stdMatrix[index, 5] = 1 - stdMatrix[index, 3] - stdMatrix[index, 4];
        }
        //Get Color Weight
        private void FUN_CheckedChanged(object sender, EventArgs e) {
            CheckBox CB = (CheckBox)sender;
            if (CB == checkBoxW)
            {
                if (CB.Checked)
                {
                    textBoxWx.Enabled = true;
                    textBoxWy.Enabled = true;
                }
                else
                {
                    textBoxWx.Enabled = false;
                    textBoxWy.Enabled = false;
                }
            }
            else if (CB == checkBoxRGB)
            {
                if (CB.Checked)
                {
                    textBoxRx.Enabled = true;
                    textBoxRy.Enabled = true;
                    textBoxGx.Enabled = true;
                    textBoxGy.Enabled = true;
                    textBoxBx.Enabled = true;
                    textBoxBy.Enabled = true;
                }
                else
                {
                    textBoxRx.Enabled = false;
                    textBoxRy.Enabled = false;
                    textBoxGx.Enabled = false;
                    textBoxGy.Enabled = false;
                    textBoxBx.Enabled = false;
                    textBoxBy.Enabled = false;
                }
            }

            if (CB == checkBoxLUM)
            {
                if(CB.Checked)
                {
                    textBoxLUM.Enabled = true;
                }
                else
                {
                    textBoxLUM.Enabled = false;
                }
            }
        }
        public void LvLowFUN(ref float[,] stdMatrix) {
            float LvDec = 1.8F;

            for (int i = 0; i < 3; i++)
            {
                stdMatrix[i, 0] = stdMatrix[i, 0] * LvDec;
                stdMatrix[i, 1] = stdMatrix[i, 1] * LvDec;
                stdMatrix[i, 2] = stdMatrix[i, 2] * LvDec;

                stdMatrix[i, 3] = stdMatrix[i, 0] / (stdMatrix[i, 0] + stdMatrix[i, 1] + stdMatrix[i, 2]);
                stdMatrix[i, 4] = stdMatrix[i, 1] / (stdMatrix[i, 0] + stdMatrix[i, 1] + stdMatrix[i, 2]);
                stdMatrix[i, 5] = 1 - stdMatrix[i, 3] - stdMatrix[i, 4];
            }
        }

        //Transform Color Coordination
        public bool TransColorCoordination(int GL, ref float[,] stdMatrix) {
            float WX, WY, WZ;
            float Xn, Zn;
            float LvDec = 1.8F;
            //float LvDec = 1.0F;

            bool LvLow;

            //float[] Tar_x = { 0.313F, 0.313F, 0.313F, 0.313F, 0.313F };
            //float[] Tar_y = { 0.329F, 0.329F, 0.329F, 0.329F, 0.329F };

            //float[] Tar_x = { 0.25F, 0.25F, 0.25F, 0.25F, 0.25F };
            //float[] Tar_y = { 0.25F, 0.25F, 0.25F, 0.25F, 0.25F };

            float[] Tar_x = { 0.28F, 0.28F, 0.28F, 0.28F, 0.28F };
            float[] Tar_y = { 0.29F, 0.29F, 0.29F, 0.29F, 0.29F };

            //float[] Tar_x = { 0.281F, 0.281F, 0.281F, 0.281F, 0.281F };
            //float[] Tar_y = { 0.289F, 0.289F, 0.289F, 0.289F, 0.289F };

            //float[] Tar_x = { 0.30F, 0.30F, 0.30F, 0.30F, 0.30F };
            //float[] Tar_y = { 0.30F, 0.30F, 0.30F, 0.30F, 0.30F };
            float Tar_z = 1 - Tar_x[GL] - Tar_y[GL];

            WX = stdMatrix[0, 0] + stdMatrix[1, 0] + stdMatrix[2, 0];
            WY = stdMatrix[0, 1] + stdMatrix[1, 1] + stdMatrix[2, 1];
            WZ = stdMatrix[0, 2] + stdMatrix[1, 2] + stdMatrix[2, 2];

            if (WY <= 10)
            {
                LvLow = true;
                //LvDec = 0.65F;
                LvDec = 1.80F;
            }
            else
            {
                LvLow = false;
                LvDec = 1.00f;
            }
            //else
            //{
            //    LvLow = true;
            //    //LvDec = 0.65F;
            //    LvDec = 1.80F;
            //}

            Xn = Tar_x[GL] / Tar_y[GL] * WY / WX;
            Zn = Tar_z / Tar_y[GL] * WY / WZ;

            for (int i = 0; i < 3; i++)
            {
                stdMatrix[i, 0] = stdMatrix[i, 0] * LvDec * Xn;
                stdMatrix[i, 1] = stdMatrix[i, 1] * LvDec;
                stdMatrix[i, 2] = stdMatrix[i, 2] * LvDec * Zn;

                stdMatrix[i, 3] = stdMatrix[i, 0] / (stdMatrix[i, 0] + stdMatrix[i, 1] + stdMatrix[i, 2]);
                stdMatrix[i, 4] = stdMatrix[i, 1] / (stdMatrix[i, 0] + stdMatrix[i, 1] + stdMatrix[i, 2]);
                stdMatrix[i, 5] = 1 - stdMatrix[i, 3] - stdMatrix[i, 4];
            }

            return LvLow;
        }
        public bool TransColorCoordination_(int GL, ref float[,] stdMatrix) {
            //float LvDec = 1.8F;
            //float LvDec = 1.0F;

            bool LvLow = false;

            //float[] Tar_x = { 0.313F, 0.313F, 0.313F, 0.313F, 0.313F };
            //float[] Tar_y = { 0.329F, 0.329F, 0.329F, 0.329F, 0.329F };

            //float[] Tar_x = { 0.25F, 0.25F, 0.25F, 0.25F, 0.25F };
            //float[] Tar_y = { 0.25F, 0.25F, 0.25F, 0.25F, 0.25F };

            float[] Tar_x = { 0.28F, 0.28F, 0.28F, 0.28F, 0.28F };
            float[] Tar_y = { 0.29F, 0.29F, 0.29F, 0.29F, 0.29F };

            //float[] Tar_x = { 0.281F, 0.281F, 0.281F, 0.281F, 0.281F };
            //float[] Tar_y = { 0.289F, 0.289F, 0.289F, 0.289F, 0.289F };

            //float[] Tar_x = { 0.30F, 0.30F, 0.30F, 0.30F, 0.30F };
            //float[] Tar_y = { 0.30F, 0.30F, 0.30F, 0.30F, 0.30F };
            float Tar_z = 1 - Tar_x[GL] - Tar_y[GL];

            var C = Matrix<float>.Build.DenseOfArray(new float[,]
            {
                { stdMatrix[0, 3], stdMatrix[1, 3], stdMatrix[2, 3] },
                { stdMatrix[0, 4], stdMatrix[1, 4], stdMatrix[2, 4] },
                { 1, 1, 1 },
            });

            var target = Vector<float>.Build.Dense(new float[]
            {
                Tar_x[GL],
                Tar_y[GL],
                1
            });

            var weights = C.Solve(target);

            for (int i = 0; i < 3; i++)
            {
                stdMatrix[i, 0] = stdMatrix[i, 0] * weights[i];
                stdMatrix[i, 1] = stdMatrix[i, 1] * weights[i];
                stdMatrix[i, 2] = stdMatrix[i, 2] * weights[i];
            }

            return LvLow;
        }
        public bool TransColorCoordination_ForceW(ref float[,] stdMatrix, int GL) {
            //float LvDec = 1.8F;
            //float LvDec = 1.0F;

            bool LvLow = false;
            float Tar_x = (float)Convert.ToDouble(textBoxWx.Text), Tar_y = (float)Convert.ToDouble(textBoxWy.Text);

            float Tar_z = 1 - Tar_x - Tar_y;

            float WY;

            if (checkBoxLUM.Checked)
            {
                WY = GetGL_LUM(GL);
            }
            else
            {
                WY = stdMatrix[0, 1] + stdMatrix[1, 1] + stdMatrix[2, 1];
            }
            
            float WX = Tar_x * WY / Tar_y;
            float WZ = Tar_z * WY / Tar_y;

            var M = Matrix<float>.Build.DenseOfArray(new float[,]
            {
                { stdMatrix[0, 0], stdMatrix[1, 0], stdMatrix[2, 0] },  // X_R, X_G, X_B
                { stdMatrix[0, 1], stdMatrix[1, 1], stdMatrix[2, 1] },  // Y_R, Y_G, Y_B
                { stdMatrix[0, 2], stdMatrix[1, 2], stdMatrix[2, 2] }   // Z_R, Z_G, Z_B
            });

            var target = Vector<float>.Build.Dense(new float[]
            {
                WX, WY, WZ
            });

            var weights = M.Solve(target);

            for (int i = 0; i < 3; i++)
            {
                stdMatrix[i, 0] = stdMatrix[i, 0] * weights[i];
                stdMatrix[i, 1] = stdMatrix[i, 1] * weights[i];
                stdMatrix[i, 2] = stdMatrix[i, 2] * weights[i];
            }

            return LvLow;
        }
        public void TransColorCoordinationRGB(ref float[,] stdMatrix) {
            float Xn, Zn;

            //float[,] Tar_RGB = { { 0.684F, 0.315F },    //Tar_R
            //                     { 0.256F, 0.711F },    //Tar_G
            //                     { 0.138F, 0.047F } };  //Tar_B

            float[,] Tar_RGB = { { (float)Convert.ToDouble(textBoxRx.Text), (float)Convert.ToDouble(textBoxRy.Text) },    //Tar_R
                                 { (float)Convert.ToDouble(textBoxGx.Text), (float)Convert.ToDouble(textBoxGy.Text) },    //Tar_G
                                 { (float)Convert.ToDouble(textBoxBx.Text), (float)Convert.ToDouble(textBoxBy.Text) } };  //Tar_B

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

        public void ReduceColorCoordination(int GL, ref float[,] stdMatrix) {
            float ReNum = 0.9F;
            //float LvDec = 1.0F;

            float Tar_x = (float)Convert.ToDouble(textBoxWx.Text);
            float Tar_y = (float)Convert.ToDouble(textBoxWy.Text);

            float Tar_z = 1 - Tar_x - Tar_y;

            for (int i = 0; i < 3; i++)
            {
                stdMatrix[i, 3] = Tar_x + ReNum * (stdMatrix[i, 3] - Tar_x);
                stdMatrix[i, 4] = Tar_y + ReNum * (stdMatrix[i, 4] - Tar_y);
                stdMatrix[i, 5] = 1 - stdMatrix[i, 3] - stdMatrix[i, 4];

                stdMatrix[i, 0] = stdMatrix[i, 3] * stdMatrix[i, 1] / stdMatrix[i, 4];
                stdMatrix[i, 2] = stdMatrix[i, 5] * stdMatrix[i, 1] / stdMatrix[i, 4];
            }
        }
        public float GetGL_LUM(int GL) {
            double Max_LUM = double.Parse(textBoxLUM.Text);
            double Tar_GL = double.Parse(GL_set[GL]);
            double Tar_GL_NF = Tar_GL / 255.0;
            double Curve = 2.0;
            double Tar_LUM = Max_LUM * Math.Pow(Tar_GL_NF, Curve);

            return (float)Tar_LUM;
        }

        //Detect Dark Point
        public void DP_Detect(float[,,,] LvMatrix, float[,] stdMatrix, ref bool[,] DPMatrix, int ROW, int COL) {
            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    for (int color = 0; color < 3; color++)
                    {
                        if(LvMatrix[row, col, color, 1] < (stdMatrix[color, 1] * 0.70)) {
                            DPMatrix[row, col] = true;
                            break;
                        }
                    }
                }
            }
        }
        //Get T Matrix
        public float[,,,] ComputeT(float[,,,] CM, float[,] std, int ROW, int COL) {
            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B (row)        
            //dimension 4: 0 = R, 1 = G, 2 = B (column)     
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
        //Get Comp Lv
        public float[,,,] ComputeCompLv(int GL, float[,,,] LvMatrix, float[,,,] TMatrix) {
            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B              
            //dimension 4: 0 = R, 1 = G, 2 = B (compValue)
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] CompLv = new float[ROW, COL, 3, 3];
            int total = ROW * COL * 3 * 3;

            int indexGL = 0;
            if (GL == 0)
                indexGL = 0;
            else if (GL == 6)
                indexGL = 2;
            else
                indexGL = 1;

            Parallel.For(0, total, idx =>
            {
                int tmp = idx;
                int color = tmp % 3;
                tmp /= 3;
                int ColorIndex = tmp % 3;
                tmp /= 3;
                int col = tmp % COL;
                int row = tmp / COL;

                double TMtmp = TMatrix[row, col, ColorIndex, color];
                if (Double.IsNaN(TMtmp))
                {
                    TMtmp = 0;
                    TMatrix[row, col, ColorIndex, color] = 0;
                }

                double LMtmp = LvMatrix[row, col, ColorIndex, indexGL];
                double Lvtmp = LMtmp * TMtmp;

                CompLv[row, col, color, ColorIndex] = (float)Lvtmp;
            });
            return CompLv;
        }
        public float[,,] ComputeCompLvW(int GL, float[,,,] LvMatrix, float[,,,] TMatrix) {
            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,] CompLv = new float[ROW, COL, 3];
            int total = ROW * COL;

            int indexGL = 0;
            if (GL == 0)
                indexGL = 0;
            else if (GL == 6)
                indexGL = 2;
            else
                indexGL = 1;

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
        //Get Comp GL
        public void FitGammaCurve(ref double a, ref double gamma, double[] GL, double[] Lv) {
            int N = GL.Length;
            List<double> xLog = new List<double>();
            List<double> yLog = new List<double>();

            for (int i = 0; i < N; i++)
            {
                double x = GL[i] / 255.0;
                double y = Lv[i];

                if (x > 0 && y > 0)  // log 限制
                {
                    xLog.Add(Math.Log(x));
                    yLog.Add(Math.Log(y));
                }
            }

            //ln(y) = ln(a) + γ * ln(x)
            double sumX = xLog.Sum();
            double sumY = yLog.Sum();
            double sumXX = xLog.Select(x => x * x).Sum();
            double sumXY = xLog.Zip(yLog, (x, y) => x * y).Sum();
            int count = xLog.Count;

            gamma = (count * sumXY - sumX * sumY) / (count * sumXX - sumX * sumX);
            double ln_a = (sumY - gamma * sumX) / count;
            a = Math.Exp(ln_a);
        }
        private float[,,,] GetCompGL(float[,,,] LvMatrix, float[,,,] CompLv) {
            //dimension 1: row
            //dimension 2: colum
            //dimension 3: 0 = R, 1 = G, 2 = B (row)
            //dimension 4: 0 = R, 1 = G, 2 = B (column)
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] CompGL = new float[ROW, COL, 3, 3];

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    double[] xValue = new double[6];
                    double[] yValue = new double[6];

                    yValue[0] = 0;
                    xValue[0] = 0;

                    for (int colorIndex = 0; colorIndex < colorCode.Length; colorIndex++)
                    {
                        for (int GL = 1; GL < 6; GL++)
                        {
                            xValue[GL] = LvMatrix[row, col, colorIndex, GL - 1];
                            yValue[GL] = Int32.Parse(GL_set[GL - 1]);
                        }

                        IInterpolation interpolation = LinearSpline.Interpolate(xValue, yValue);
                        for (int color = 0; color < colorCode.Length; color++)
                        {
                            double inputValue = CompLv[row, col, color, colorIndex];
                            double interpolatedValue;
                            if (inputValue > xValue[5])
                            {
                                interpolatedValue = 255;
                            }
                            else if (inputValue < xValue[0])
                            {
                                interpolatedValue = 0;
                            }
                            else
                            {
                                interpolatedValue = interpolation.Interpolate(inputValue);
                            }
                            CompGL[row, col, color, colorIndex] = (float)interpolatedValue;
                        }
                    }
                }
            }

            return CompGL;
        }
        private float[,,,] GetCompGLMinus(float[,,,] LvMatrix, float[,,,] CompLv, bool LvLow, int GL) {
            //dimension 1: row
            //dimension 2: colum
            //dimension 3: 0 = R, 1 = G, 2 = B (row)
            //dimension 4: 0 = R, 1 = G, 2 = B (column)
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,,] CompGL = new float[ROW, COL, 3, 3];

            int indexStr = 0;
            if (GL == 0)
                indexStr = 0;
            else if (GL == 6)
                indexStr = 4;
            else
                indexStr = GL - 1;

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
                                if (checkBoxLinear.Checked)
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
                                {
                                    interpolatedValue = 0;
                                }
                                else if (Double.IsInfinity(interpolatedValue))
                                {
                                    interpolatedValue = yValue[2];
                                }
                            }
                            CompGL[row, col, color, colorIndex] = (float)interpolatedValue;
                        }
                    }
                }
            }

            return CompGL;
        }
        private float[,,] GetCompGLWMinus(float[,,,] LvMatrix, float[,,] CompLv, bool LvLow, int GL) {
            //dimension 1: row
            //dimension 2: colum
            //dimension 3: 0 = R, 1 = G, 2 = B
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,] CompGL = new float[ROW, COL, 3];

            int indexStr = 0;
            if (GL == 0)
                indexStr = 0;
            else if (GL == 6)
                indexStr = 4;
            else
                indexStr = GL - 1;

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
                        {
                            interpolatedValue = 0;
                        }
                        else if (Double.IsInfinity(interpolatedValue))
                        {
                            interpolatedValue = yValue[2];
                        }
                        if (LvLow)
                        {
                            CompGL[row, col, colorIndex] = (float)interpolatedValue * 0.8f;
                            //CompGL[row, col, colorIndex] = (float)interpolatedValue * 1.2f;
                        }
                        else
                        {
                            CompGL[row, col, colorIndex] = (float)interpolatedValue;
                        }
                    }               
                }
            }

            return CompGL;
        }
        private void CompGLFix(ref float[,,,] CompGLRGB,float[,,] CompGLW) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,] SumRGB = new float[ROW, COL, 3];

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    for (int colorIndex = 0; colorIndex < colorCode.Length; colorIndex++)
                    {
                        for (int color = 0; color < colorCode.Length; color++)
                        {
                            SumRGB[row, col, colorIndex] = SumRGB[row, col, colorIndex] + CompGLRGB[row, col, color, colorIndex];
                        }
                    }

                    float[] FixK = new float[3];  

                    for (int colorIndex = 0; colorIndex < colorCode.Length; colorIndex++)
                    {
                        FixK[colorIndex] = CompGLW[row, col, colorIndex] / SumRGB[row, col, colorIndex];
                        for (int color = 0; color < colorCode.Length; color++)
                        {
                            CompGLRGB[row, col, color, colorIndex] = CompGLRGB[row, col, color, colorIndex] * FixK[colorIndex];
                        }
                    }
                        
                }
            }
        }
        private float[,,] GetCompGLMix(float[,,,] CmopGLRGB) {
            //dimension 1: row
            //dimension 2: colum
            //dimension 3: 0 = R, 1 = G, 2 = B
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            float[,,] CompGL = new float[ROW, COL, 3];
            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    for (int colorIndex = 0; colorIndex < colorCode.Length; colorIndex++)
                    {
                        for (int color = 0; color < colorCode.Length; color++)
                        {
                            CompGL[row, col, colorIndex] = CompGL[row, col, colorIndex] + CmopGLRGB[row, col, color, colorIndex];
                        }
                    }

                }
            }

            return CompGL;
        }

        //Output GLcsv
        private void OutputGLcsv(int GL, float[,,,] CompGL) {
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
                                if (col != CompGL.GetLength(1) - 1)
                                    file.Write(",");
                            }
                            file.WriteLine("");
                        }
                        file.Flush();
                        file.Close();
                    }

                    catch (Exception ex)
                    {
                        Console.WriteLine(ex.Message);
                    }
                }

            }

        }
        private void OutputGLWcsv(int GL, float[,,] CompGL) {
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
                            if (col != CompGL.GetLength(1) - 1)
                                file.Write(",");
                        }
                        file.WriteLine("");
                    }
                    file.Flush();
                    file.Close();
                }

                catch (Exception ex)
                {
                    Console.WriteLine(ex.Message);
                }
            }
        }
        //Output Std
        private void OutputStd_format() {
            for (int colorIndex = 0; colorIndex < colorCode.GetLength(0); colorIndex++)
            {
                var pathFile = Std_FolderPath + "\\" + colorCode[colorIndex] + "_std.csv";
                try
                {
                    var file = new StreamWriter(pathFile);

                    string[] title = { "GL", "X", "Y", "Z", "x", "y", "z" };
                    file.WriteLine(string.Join(",", title));
                    file.Flush();
                    file.Close();
                }

                catch (Exception ex)
                {
                    Console.WriteLine(ex.Message);
                }
            }
        }
        private void OutputStd(int GL, float[,] CMstd) {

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
                        if (index != CMstd.GetLength(1) - 1)
                            file.Write(",");
                    }
                    file.WriteLine("");
                    file.Flush();
                    file.Close();
                }

                catch (Exception ex)
                {
                    Console.WriteLine(ex.Message);
                }
            }

        }
        //Output Bmp
        public void BmpOutProcess(int GL, float[,,,] CompGL) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            Bitmap bm_out, bm_R, bm_G, bm_B;
            Color pixelColor, pixelColor_R, pixelColor_G, pixelColor_B;
            bm_out = new Bitmap(ResolutionWH[0], ResolutionWH[1], PixelFormat.Format24bppRgb);
            bm_R = new Bitmap(ResolutionWH[0], ResolutionWH[1], PixelFormat.Format24bppRgb);
            bm_G = new Bitmap(ResolutionWH[0], ResolutionWH[1], PixelFormat.Format24bppRgb);
            bm_B = new Bitmap(ResolutionWH[0], ResolutionWH[1], PixelFormat.Format24bppRgb);

            for (int row = 0; row < ROW; row++)
            {
                for (int col = 0; col < COL; col++)
                {
                    for (int pixelW = 0; pixelW < LocalWH[0]; pixelW++)
                    {
                        for (int pixelH = 0; pixelH < LocalWH[1]; pixelH++)
                        {
                            float WR, WG, WB;
                            float RR, RG, RB;
                            float GR, GG, GB;
                            float BR, BG, BB;

                            RR = CompGL[row, col, 0, 0];
                            RG = CompGL[row, col, 0, 1];
                            RB = CompGL[row, col, 0, 2];

                            GR = CompGL[row, col, 1, 0];
                            GG = CompGL[row, col, 1, 1];
                            GB = CompGL[row, col, 1, 2];

                            BR = CompGL[row, col, 2, 0];
                            BG = CompGL[row, col, 2, 1];
                            BB = CompGL[row, col, 2, 2];

                            RR = Math.Min(Math.Max(RR, 0), 255);
                            RG = Math.Min(Math.Max(RG, 0), 255);
                            RB = Math.Min(Math.Max(RB, 0), 255);

                            GR = Math.Min(Math.Max(GR, 0), 255);
                            GG = Math.Min(Math.Max(GG, 0), 255);
                            GB = Math.Min(Math.Max(GB, 0), 255);

                            BR = Math.Min(Math.Max(BR, 0), 255);
                            BG = Math.Min(Math.Max(BG, 0), 255);
                            BB = Math.Min(Math.Max(BB, 0), 255);

                            WR = Math.Min(Math.Max(RR + GR + BR, 0), 255);
                            WG = Math.Min(Math.Max(RG + GG + BG, 0), 255);
                            WB = Math.Min(Math.Max(RB + GB + BB, 0), 255);

                            //RR = Math.Min(Math.Min(Math.Max(RR, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //RG = Math.Min(Math.Min(Math.Max(RG, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //RB = Math.Min(Math.Min(Math.Max(RB, 0), Int32.Parse(GL_set[GL]) + 80), 255);

                            //GR = Math.Min(Math.Min(Math.Max(GR, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //GG = Math.Min(Math.Min(Math.Max(GG, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //GB = Math.Min(Math.Min(Math.Max(GB, 0), Int32.Parse(GL_set[GL]) + 80), 255);

                            //BR = Math.Min(Math.Min(Math.Max(BR, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //BG = Math.Min(Math.Min(Math.Max(BG, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //BB = Math.Min(Math.Min(Math.Max(BB, 0), Int32.Parse(GL_set[GL]) + 80), 255);

                            //WR = Math.Min(Math.Min(Math.Max(RR + GR + BR, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //WG = Math.Min(Math.Min(Math.Max(RG + GG + BG, 0), Int32.Parse(GL_set[GL]) + 80), 255);
                            //WB = Math.Min(Math.Min(Math.Max(RB + GB + BB, 0), Int32.Parse(GL_set[GL]) + 80), 255);

                            pixelColor = Color.FromArgb(Convert.ToInt32(WR), Convert.ToInt32(WG), Convert.ToInt32(WB));
                            pixelColor_R = Color.FromArgb(Convert.ToInt32(RR), Convert.ToInt32(RG), Convert.ToInt32(RB));
                            pixelColor_G = Color.FromArgb(Convert.ToInt32(GR), Convert.ToInt32(GG), Convert.ToInt32(GB));
                            pixelColor_B = Color.FromArgb(Convert.ToInt32(BR), Convert.ToInt32(BG), Convert.ToInt32(BB));

                            bm_out.SetPixel((LocalAddr[0] + col) * LocalWH[0] + pixelW, (LocalAddr[1] + row) * LocalWH[1] + pixelH, pixelColor);
                            bm_R.SetPixel((LocalAddr[0] + col) * LocalWH[0] + pixelW, (LocalAddr[1] + row) * LocalWH[1] + pixelH, pixelColor_R);
                            bm_G.SetPixel((LocalAddr[0] + col) * LocalWH[0] + pixelW, (LocalAddr[1] + row) * LocalWH[1] + pixelH, pixelColor_G);
                            bm_B.SetPixel((LocalAddr[0] + col) * LocalWH[0] + pixelW, (LocalAddr[1] + row) * LocalWH[1] + pixelH, pixelColor_B);
                        }
                    }
                }
            }

            bm_out.Save(BMP_FolderPath + "\\W" + GL_set[GL] + ".bmp");
            bm_R.Save(BMP_FolderPath + "\\R" + GL_set[GL] + ".bmp");
            bm_G.Save(BMP_FolderPath + "\\G" + GL_set[GL] + ".bmp");
            bm_B.Save(BMP_FolderPath + "\\B" + GL_set[GL] + ".bmp");
            bm_out.Dispose();
            bm_R.Dispose();
            bm_G.Dispose();
            bm_B.Dispose();
        }
        public void BmpOutProcess(int GL, float[,,,] CompGL, float[,,] CompGLW) {
            int ROW = ResolutionWH[0], COL = ResolutionWH[1];
            int width = LocalWH[0] * (LocalAddr[0] + COL);
            int height = LocalWH[1] * (LocalAddr[1] + ROW);

            Bitmap[] bitmaps = new Bitmap[4]; // 0=W, 1=R, 2=G, 3=B
            BitmapData[] bitmapData = new BitmapData[4];
            IntPtr[] ptrs = new IntPtr[4];
            byte[][] buffers = new byte[4][];

            for (int i = 0; i < 4; i++)
            {
                bitmaps[i] = new Bitmap(width, height, PixelFormat.Format24bppRgb);
                bitmapData[i] = bitmaps[i].LockBits(
                    new Rectangle(0, 0, width, height),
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

                            buffers[0][offset + 0] = WB;
                            buffers[0][offset + 1] = WG;
                            buffers[0][offset + 2] = WR;

                            buffers[1][offset + 0] = RB;
                            buffers[1][offset + 1] = RG;
                            buffers[1][offset + 2] = RR;

                            buffers[2][offset + 0] = GB;
                            buffers[2][offset + 1] = GG;
                            buffers[2][offset + 2] = GR;

                            buffers[3][offset + 0] = BB;
                            buffers[3][offset + 1] = BG;
                            buffers[3][offset + 2] = BR;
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

        //Main
        private void Output_Process_Click(object sender, EventArgs e) {
            EnabledSW(false);
            this.Invoke(new FormEnabled(GroupBoxEnabled), new Object[] { Enabled });

            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B
            //dimension 4: GL
            float[,,,] LvMatrix;

            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B
            //dimension 4: 0 = X, 1 = Y, 2 = Z, 3 = x, 4 = y, 5 = z 
            float[,,,] CM;

            //dimension 1: 0 = R, 1 = G, 2 = B
            //dimension 2: 0 = X, 1 = Y, 2 = Z, 3 = x, 4 = y, 5 = z 
            float[,] CMstd;

            //dimension 1: row
            //dimension 2: column
            //dimension 3: 0 = R, 1 = G, 2 = B (row)
            //dimension 4: 0 = R, 1 = G, 2 = B (column)
            float[,,,] TM;

            //dimension 1: row
            //dimension 2: colum
            //dimension 3: 0 = R, 1 = G, 2 = B (row)
            //dimension 4: 0 = R, 1 = G, 2 = B (column)
            float[,,,] CompLv;
            float[,,,] CompGL;

            //dimension 1: row
            //dimension 2: colum
            //dimension 3: 0 = R, 1 = G, 2 = B 
            float[,,] CompLvW;
            float[,,] CompGLW;

            //Set_Output GL
            int[] GL_output = { 32, 64, 96, 128, 192 };

            bool LvLow = false;

            int ROW = ResolutionWH[0], COL = ResolutionWH[1];

            try
            {
                if(checkBoxGL.Checked)
                {
                    CSV_FolderPath = FolderPath + "\\GLcsv";
                    Directory.CreateDirectory(CSV_FolderPath);
                }
                if(checkBoxSTD.Checked)
                {
                    Std_FolderPath = FolderPath + "\\Std";
                    Directory.CreateDirectory(Std_FolderPath);
                    OutputStd_format();
                }

                BMP_FolderPath = FolderPath + "\\BMPout";
                Directory.CreateDirectory(BMP_FolderPath);

                bool Useft = radioBtnLIC.Checked;

                for (int GL = 0; GL < GL_set.Length; GL++)
                {
                    LvMatrix = GetLvProcess(fileList, GL, Useft);
                    CM = new float[ResolutionWH[0], ResolutionWH[1], 3, 6];
                    CMstd = new float[3, 6];
                    GetCMProcess(fileList, fileListSTD, GL, ref CM, ref CMstd, ref LvLow, Useft);
                    TM = ComputeT(CM, CMstd, ROW, COL);
                    CompLv = ComputeCompLv(GL, LvMatrix, TM);
                    CompLvW = ComputeCompLvW(GL, LvMatrix, TM);
                    CompGL = GetCompGLMinus(LvMatrix, CompLv, LvLow, GL);
                    CompGLW = GetCompGLWMinus(LvMatrix, CompLvW, LvLow, GL);
                    //CompGLW = GetCompGLMix(CompGL);
                    if (checkBoxGL.Checked)
                    {
                        OutputGLcsv(GL, CompGL);
                        OutputGLWcsv(GL, CompGLW);
                    }
                    if (checkBoxSTD.Checked)
                        OutputStd(GL, CMstd);
                    BmpOutProcess(GL, CompGL, CompGLW);
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }


    EnabledSW(true);
            this.Invoke(new FormEnabled(GroupBoxEnabled), new Object[] { Enabled });
        }
    }
}

