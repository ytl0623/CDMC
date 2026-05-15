using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Data;
using System.Diagnostics;
using System.Drawing;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;
using DMC_Lib;

namespace _17p3_DMC
{
    public partial class Form1 : Form
    {
        string[] bm_path = new string[5];
        string bin_output_path;
        DMC_function dmc = new DMC_function();
        public Form1()
        {
            InitializeComponent();
        }

        private void Size_17p3_Click(object sender, EventArgs e)
        {
            size_17p3.Checked = true;
            size_10p2.Checked = false;

        }

        private void Size_10p2_Click(object sender, EventArgs e)
        {
            size_17p3.Checked = false;
            size_10p2.Checked = true;
        }

        private void Dmc_path_Click(object sender, EventArgs e)
        {
            try
            {
                OpenFileDialog dialog = new OpenFileDialog
                {
                    Title = "Select 5 DeMura Image files",
                    InitialDirectory = ".\\",
                    Filter = "Image Files(*.BMP;*.TIFF;*.TIF)|*.BMP;*.TIFF;*.TIF",
                    Multiselect = true
                };
                if (dialog.ShowDialog() == DialogResult.OK)
                {
                    if (dialog.FileNames.Length > 5)
                    {
                        MessageBox.Show("Please enter five pictures.");
                        return;
                    }
                    for (int i = 0; i < dialog.FileNames.Length; i++)
                    {
                        bm_path[i] = dialog.FileNames[i];
                    }
                }
                Image_path_show.Text = System.IO.Path.GetDirectoryName(bm_path[0]);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Bin_path_Click(object sender, EventArgs e)
        {
            try
            {
                OpenFileDialog dialog = new OpenFileDialog
                {
                    Title = "Select Export Bin Directory",
                    InitialDirectory = ".\\",
                    Filter = "Directory Files|*"
                };
                if (dialog.ShowDialog() == DialogResult.OK)
                {
                        bin_output_path = dialog.FileName;
                }
                bin_path_show.Text = System.IO.Path.GetDirectoryName(dialog.FileName);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message);
            }
        }

        private void Mtk_run_Click(object sender, EventArgs e)
        {
            var time = new Stopwatch();//time count
            if (panel_name.Text == "")
            {
                MessageBox.Show("Please enter Panel Number");
                return;
            }
            time.Restart();
            //seeting size
            if (dmc_v2.Checked)
            {
                dmc.DMC_v2_Init(size_17p3.Checked);
                //read image
                try
                {
                    Bitmap[] bm = new Bitmap[5];
                    for (int i = 0; i < bm_path.Length; i++)
                    {
                        bm[i] = (Bitmap)Image.FromFile(bm_path[i]);
                    }
                    dmc.DMC_v2_BIN(bm, bin_output_path, panel_name.Text, bin_spilt.Checked);
                    //dmc.DMC_v3_BIN(bm, bin_output_path, panel_name.Text, bin_spilt.Checked);
                }
                catch (Exception ex)
                {
                    Console.WriteLine(ex.Message);
                }
            }
            time_cost.Text= "Time Cost :" + time.ElapsedMilliseconds;
            panel_name.Text = "";
            Properties.Settings.Default.Save();
        }

        private void Tiff_format_Click(object sender, EventArgs e)
        {
            tiff_format.Checked = true;
            bmp_format.Checked = false;
        }

        private void bmp_format_Click(object sender, EventArgs e)
        {
            tiff_format.Checked = false;
            bmp_format.Checked = true;
        }
    }
}
