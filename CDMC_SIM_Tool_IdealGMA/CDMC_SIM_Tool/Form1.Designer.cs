namespace CDMC_SIM_Tool {
    partial class Form1 {
        /// <summary>
        /// 設計工具所需的變數。
        /// </summary>
        private System.ComponentModel.IContainer components = null;

        /// <summary>
        /// 清除任何使用中的資源。
        /// </summary>
        /// <param name="disposing">如果應該處置受控資源則為 true，否則為 false。</param>
        protected override void Dispose(bool disposing) {
            if (disposing && (components != null))
            {
                components.Dispose();
            }
            base.Dispose(disposing);
        }

        #region Windows Form 設計工具產生的程式碼

        /// <summary>
        /// 此為設計工具支援所需的方法 - 請勿使用程式碼編輯器修改
        /// 這個方法的內容。
        /// </summary>
        private void InitializeComponent() {
            this.textBoxCol = new System.Windows.Forms.TextBox();
            this.textBoxRow = new System.Windows.Forms.TextBox();
            this.label_W_coord = new System.Windows.Forms.Label();
            this.groupBox1 = new System.Windows.Forms.GroupBox();
            this.Resolution_Set = new System.Windows.Forms.Button();
            this.label_resolution = new System.Windows.Forms.Label();
            this.label0 = new System.Windows.Forms.Label();
            this.groupBox2 = new System.Windows.Forms.GroupBox();
            this.GL0 = new System.Windows.Forms.TextBox();
            this.GL1 = new System.Windows.Forms.TextBox();
            this.GL2 = new System.Windows.Forms.TextBox();
            this.Set_GL = new System.Windows.Forms.Button();
            this.GL3 = new System.Windows.Forms.TextBox();
            this.GL6 = new System.Windows.Forms.TextBox();
            this.GL5 = new System.Windows.Forms.TextBox();
            this.GL4 = new System.Windows.Forms.TextBox();
            this.groupBox3 = new System.Windows.Forms.GroupBox();
            this.radioBtnLIC = new System.Windows.Forms.RadioButton();
            this.radioBtnRVS = new System.Windows.Forms.RadioButton();
            this.checkBox_Expand = new System.Windows.Forms.CheckBox();
            this.label2 = new System.Windows.Forms.Label();
            this.label1 = new System.Windows.Forms.Label();
            this.textBox_FolderPath = new System.Windows.Forms.TextBox();
            this.buttonGetFolder = new System.Windows.Forms.Button();
            this.Output_Process = new System.Windows.Forms.Button();
            this.groupBox4 = new System.Windows.Forms.GroupBox();
            this.checkBoxLUM = new System.Windows.Forms.CheckBox();
            this.checkBoxRGB = new System.Windows.Forms.CheckBox();
            this.textBoxBy = new System.Windows.Forms.TextBox();
            this.textBoxGy = new System.Windows.Forms.TextBox();
            this.textBoxRy = new System.Windows.Forms.TextBox();
            this.checkBoxLinear = new System.Windows.Forms.CheckBox();
            this.checkBoxSTD = new System.Windows.Forms.CheckBox();
            this.checkBoxGL = new System.Windows.Forms.CheckBox();
            this.checkBoxW = new System.Windows.Forms.CheckBox();
            this.textBoxBx = new System.Windows.Forms.TextBox();
            this.textBoxGx = new System.Windows.Forms.TextBox();
            this.textBoxRx = new System.Windows.Forms.TextBox();
            this.textBoxWy = new System.Windows.Forms.TextBox();
            this.label_B_coord = new System.Windows.Forms.Label();
            this.label_G_coord = new System.Windows.Forms.Label();
            this.label_R_coord = new System.Windows.Forms.Label();
            this.textBoxLUM = new System.Windows.Forms.TextBox();
            this.textBoxWx = new System.Windows.Forms.TextBox();
            this.labelOutput = new System.Windows.Forms.Label();
            this.labelMaxLUM = new System.Windows.Forms.Label();
            this.groupBox1.SuspendLayout();
            this.groupBox2.SuspendLayout();
            this.groupBox3.SuspendLayout();
            this.groupBox4.SuspendLayout();
            this.SuspendLayout();
            // 
            // textBoxCol
            // 
            this.textBoxCol.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxCol.Location = new System.Drawing.Point(126, 27);
            this.textBoxCol.Name = "textBoxCol";
            this.textBoxCol.Size = new System.Drawing.Size(100, 32);
            this.textBoxCol.TabIndex = 0;
            // 
            // textBoxRow
            // 
            this.textBoxRow.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxRow.Location = new System.Drawing.Point(255, 27);
            this.textBoxRow.Name = "textBoxRow";
            this.textBoxRow.Size = new System.Drawing.Size(100, 32);
            this.textBoxRow.TabIndex = 1;
            // 
            // label_W_coord
            // 
            this.label_W_coord.AutoSize = true;
            this.label_W_coord.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label_W_coord.Location = new System.Drawing.Point(15, 53);
            this.label_W_coord.Name = "label_W_coord";
            this.label_W_coord.Size = new System.Drawing.Size(282, 24);
            this.label_W_coord.TabIndex = 8;
            this.label_W_coord.Text = "Coord. W    x :                         y :";
            // 
            // groupBox1
            // 
            this.groupBox1.Controls.Add(this.textBoxCol);
            this.groupBox1.Controls.Add(this.textBoxRow);
            this.groupBox1.Controls.Add(this.Resolution_Set);
            this.groupBox1.Controls.Add(this.label_resolution);
            this.groupBox1.Font = new System.Drawing.Font("微軟正黑體", 9F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(136)));
            this.groupBox1.Location = new System.Drawing.Point(19, 16);
            this.groupBox1.Name = "groupBox1";
            this.groupBox1.Size = new System.Drawing.Size(650, 80);
            this.groupBox1.TabIndex = 38;
            this.groupBox1.TabStop = false;
            this.groupBox1.Text = "Set Resolution";
            // 
            // Resolution_Set
            // 
            this.Resolution_Set.Font = new System.Drawing.Font("微軟正黑體", 10F, System.Drawing.FontStyle.Bold);
            this.Resolution_Set.Location = new System.Drawing.Point(385, 27);
            this.Resolution_Set.Name = "Resolution_Set";
            this.Resolution_Set.Size = new System.Drawing.Size(115, 32);
            this.Resolution_Set.TabIndex = 2;
            this.Resolution_Set.Text = "Resolution Set";
            this.Resolution_Set.UseVisualStyleBackColor = true;
            this.Resolution_Set.Click += new System.EventHandler(this.Resolution_Set_Click);
            // 
            // label_resolution
            // 
            this.label_resolution.AutoSize = true;
            this.label_resolution.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label_resolution.Location = new System.Drawing.Point(16, 29);
            this.label_resolution.Name = "label_resolution";
            this.label_resolution.Size = new System.Drawing.Size(233, 24);
            this.label_resolution.TabIndex = 9;
            this.label_resolution.Text = "Resolution                       x";
            // 
            // label0
            // 
            this.label0.AutoSize = true;
            this.label0.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label0.Location = new System.Drawing.Point(15, 20);
            this.label0.Name = "label0";
            this.label0.Size = new System.Drawing.Size(100, 24);
            this.label0.TabIndex = 14;
            this.label0.Text = "GrayLevel";
            // 
            // groupBox2
            // 
            this.groupBox2.Controls.Add(this.label0);
            this.groupBox2.Controls.Add(this.GL0);
            this.groupBox2.Controls.Add(this.GL1);
            this.groupBox2.Controls.Add(this.GL2);
            this.groupBox2.Controls.Add(this.Set_GL);
            this.groupBox2.Controls.Add(this.GL3);
            this.groupBox2.Controls.Add(this.GL6);
            this.groupBox2.Controls.Add(this.GL5);
            this.groupBox2.Controls.Add(this.GL4);
            this.groupBox2.Enabled = false;
            this.groupBox2.Font = new System.Drawing.Font("微軟正黑體", 9F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(136)));
            this.groupBox2.Location = new System.Drawing.Point(19, 98);
            this.groupBox2.Name = "groupBox2";
            this.groupBox2.Size = new System.Drawing.Size(650, 130);
            this.groupBox2.TabIndex = 37;
            this.groupBox2.TabStop = false;
            this.groupBox2.Text = "Set GrayLevel";
            // 
            // GL0
            // 
            this.GL0.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL0.Location = new System.Drawing.Point(10, 51);
            this.GL0.Name = "GL0";
            this.GL0.Size = new System.Drawing.Size(70, 32);
            this.GL0.TabIndex = 0;
            this.GL0.Text = "24";
            this.GL0.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // GL1
            // 
            this.GL1.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL1.Location = new System.Drawing.Point(103, 51);
            this.GL1.Name = "GL1";
            this.GL1.Size = new System.Drawing.Size(70, 32);
            this.GL1.TabIndex = 1;
            this.GL1.Text = "32";
            this.GL1.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // GL2
            // 
            this.GL2.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL2.Location = new System.Drawing.Point(196, 51);
            this.GL2.Name = "GL2";
            this.GL2.Size = new System.Drawing.Size(70, 32);
            this.GL2.TabIndex = 2;
            this.GL2.Text = "64";
            this.GL2.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // Set_GL
            // 
            this.Set_GL.Font = new System.Drawing.Font("微軟正黑體", 10F, System.Drawing.FontStyle.Bold);
            this.Set_GL.Location = new System.Drawing.Point(525, 90);
            this.Set_GL.Name = "Set_GL";
            this.Set_GL.Size = new System.Drawing.Size(115, 32);
            this.Set_GL.TabIndex = 7;
            this.Set_GL.Text = "GrayLevel Set";
            this.Set_GL.UseVisualStyleBackColor = true;
            this.Set_GL.Click += new System.EventHandler(this.Set_GL_Click);
            // 
            // GL3
            // 
            this.GL3.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL3.Location = new System.Drawing.Point(289, 51);
            this.GL3.Name = "GL3";
            this.GL3.Size = new System.Drawing.Size(70, 32);
            this.GL3.TabIndex = 3;
            this.GL3.Text = "96";
            this.GL3.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // GL6
            // 
            this.GL6.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL6.Location = new System.Drawing.Point(568, 51);
            this.GL6.Name = "GL6";
            this.GL6.Size = new System.Drawing.Size(70, 32);
            this.GL6.TabIndex = 6;
            this.GL6.Text = "224";
            this.GL6.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // GL5
            // 
            this.GL5.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL5.Location = new System.Drawing.Point(475, 51);
            this.GL5.Name = "GL5";
            this.GL5.Size = new System.Drawing.Size(70, 32);
            this.GL5.TabIndex = 5;
            this.GL5.Text = "192";
            this.GL5.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // GL4
            // 
            this.GL4.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.GL4.Location = new System.Drawing.Point(382, 51);
            this.GL4.Name = "GL4";
            this.GL4.Size = new System.Drawing.Size(70, 32);
            this.GL4.TabIndex = 4;
            this.GL4.Text = "128";
            this.GL4.TextAlign = System.Windows.Forms.HorizontalAlignment.Center;
            // 
            // groupBox3
            // 
            this.groupBox3.Controls.Add(this.radioBtnLIC);
            this.groupBox3.Controls.Add(this.radioBtnRVS);
            this.groupBox3.Controls.Add(this.checkBox_Expand);
            this.groupBox3.Controls.Add(this.label2);
            this.groupBox3.Controls.Add(this.label1);
            this.groupBox3.Controls.Add(this.textBox_FolderPath);
            this.groupBox3.Controls.Add(this.buttonGetFolder);
            this.groupBox3.Enabled = false;
            this.groupBox3.Font = new System.Drawing.Font("微軟正黑體", 9F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(136)));
            this.groupBox3.Location = new System.Drawing.Point(19, 230);
            this.groupBox3.Name = "groupBox3";
            this.groupBox3.Size = new System.Drawing.Size(650, 102);
            this.groupBox3.TabIndex = 36;
            this.groupBox3.TabStop = false;
            this.groupBox3.Text = "Set Input Folder";
            // 
            // radioBtnLIC
            // 
            this.radioBtnLIC.AutoSize = true;
            this.radioBtnLIC.Location = new System.Drawing.Point(187, 24);
            this.radioBtnLIC.Name = "radioBtnLIC";
            this.radioBtnLIC.Size = new System.Drawing.Size(43, 20);
            this.radioBtnLIC.TabIndex = 11;
            this.radioBtnLIC.Text = "LIC";
            this.radioBtnLIC.UseVisualStyleBackColor = true;
            // 
            // radioBtnRVS
            // 
            this.radioBtnRVS.AutoSize = true;
            this.radioBtnRVS.Checked = true;
            this.radioBtnRVS.Location = new System.Drawing.Point(132, 24);
            this.radioBtnRVS.Name = "radioBtnRVS";
            this.radioBtnRVS.Size = new System.Drawing.Size(49, 20);
            this.radioBtnRVS.TabIndex = 10;
            this.radioBtnRVS.TabStop = true;
            this.radioBtnRVS.Text = "RVS";
            this.radioBtnRVS.UseVisualStyleBackColor = true;
            // 
            // checkBox_Expand
            // 
            this.checkBox_Expand.AutoSize = true;
            this.checkBox_Expand.Location = new System.Drawing.Point(538, 34);
            this.checkBox_Expand.Name = "checkBox_Expand";
            this.checkBox_Expand.Size = new System.Drawing.Size(106, 20);
            this.checkBox_Expand.TabIndex = 1;
            this.checkBox_Expand.Text = "UseExpanded";
            this.checkBox_Expand.UseVisualStyleBackColor = true;
            this.checkBox_Expand.Visible = false;
            // 
            // label2
            // 
            this.label2.AutoSize = true;
            this.label2.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label2.Location = new System.Drawing.Point(5, 60);
            this.label2.Name = "label2";
            this.label2.Size = new System.Drawing.Size(51, 24);
            this.label2.TabIndex = 9;
            this.label2.Text = "Mea";
            // 
            // label1
            // 
            this.label1.AutoSize = true;
            this.label1.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label1.Location = new System.Drawing.Point(15, 20);
            this.label1.Name = "label1";
            this.label1.Size = new System.Drawing.Size(110, 24);
            this.label1.TabIndex = 9;
            this.label1.Text = "FolderPath";
            // 
            // textBox_FolderPath
            // 
            this.textBox_FolderPath.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBox_FolderPath.Location = new System.Drawing.Point(70, 60);
            this.textBox_FolderPath.Name = "textBox_FolderPath";
            this.textBox_FolderPath.ReadOnly = true;
            this.textBox_FolderPath.Size = new System.Drawing.Size(464, 32);
            this.textBox_FolderPath.TabIndex = 0;
            // 
            // buttonGetFolder
            // 
            this.buttonGetFolder.Font = new System.Drawing.Font("微軟正黑體", 10F, System.Drawing.FontStyle.Bold);
            this.buttonGetFolder.Location = new System.Drawing.Point(540, 60);
            this.buttonGetFolder.Name = "buttonGetFolder";
            this.buttonGetFolder.Size = new System.Drawing.Size(100, 32);
            this.buttonGetFolder.TabIndex = 2;
            this.buttonGetFolder.Text = "..browse";
            this.buttonGetFolder.UseVisualStyleBackColor = true;
            this.buttonGetFolder.Click += new System.EventHandler(this.ButtonGetFolder_Click);
            // 
            // Output_Process
            // 
            this.Output_Process.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.Output_Process.Location = new System.Drawing.Point(485, 209);
            this.Output_Process.Name = "Output_Process";
            this.Output_Process.Size = new System.Drawing.Size(155, 72);
            this.Output_Process.TabIndex = 12;
            this.Output_Process.Text = "Process";
            this.Output_Process.UseVisualStyleBackColor = true;
            this.Output_Process.Click += new System.EventHandler(this.Output_Process_Click);
            // 
            // groupBox4
            // 
            this.groupBox4.Controls.Add(this.checkBoxLUM);
            this.groupBox4.Controls.Add(this.checkBoxRGB);
            this.groupBox4.Controls.Add(this.textBoxBy);
            this.groupBox4.Controls.Add(this.textBoxGy);
            this.groupBox4.Controls.Add(this.textBoxRy);
            this.groupBox4.Controls.Add(this.checkBoxLinear);
            this.groupBox4.Controls.Add(this.checkBoxSTD);
            this.groupBox4.Controls.Add(this.checkBoxGL);
            this.groupBox4.Controls.Add(this.checkBoxW);
            this.groupBox4.Controls.Add(this.textBoxBx);
            this.groupBox4.Controls.Add(this.textBoxGx);
            this.groupBox4.Controls.Add(this.textBoxRx);
            this.groupBox4.Controls.Add(this.textBoxWy);
            this.groupBox4.Controls.Add(this.label_B_coord);
            this.groupBox4.Controls.Add(this.label_G_coord);
            this.groupBox4.Controls.Add(this.label_R_coord);
            this.groupBox4.Controls.Add(this.textBoxLUM);
            this.groupBox4.Controls.Add(this.textBoxWx);
            this.groupBox4.Controls.Add(this.labelOutput);
            this.groupBox4.Controls.Add(this.labelMaxLUM);
            this.groupBox4.Controls.Add(this.label_W_coord);
            this.groupBox4.Controls.Add(this.Output_Process);
            this.groupBox4.Enabled = false;
            this.groupBox4.Font = new System.Drawing.Font("微軟正黑體", 9F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(136)));
            this.groupBox4.Location = new System.Drawing.Point(19, 334);
            this.groupBox4.Name = "groupBox4";
            this.groupBox4.Size = new System.Drawing.Size(650, 293);
            this.groupBox4.TabIndex = 39;
            this.groupBox4.TabStop = false;
            this.groupBox4.Text = "Comp FUN.";
            // 
            // checkBoxLUM
            // 
            this.checkBoxLUM.AutoSize = true;
            this.checkBoxLUM.Checked = true;
            this.checkBoxLUM.CheckState = System.Windows.Forms.CheckState.Checked;
            this.checkBoxLUM.Location = new System.Drawing.Point(9, 219);
            this.checkBoxLUM.Name = "checkBoxLUM";
            this.checkBoxLUM.Size = new System.Drawing.Size(105, 20);
            this.checkBoxLUM.TabIndex = 3;
            this.checkBoxLUM.Text = "Set Max_LUM";
            this.checkBoxLUM.UseVisualStyleBackColor = true;
            this.checkBoxLUM.CheckedChanged += new System.EventHandler(this.FUN_CheckedChanged);
            // 
            // checkBoxRGB
            // 
            this.checkBoxRGB.AutoSize = true;
            this.checkBoxRGB.Location = new System.Drawing.Point(10, 88);
            this.checkBoxRGB.Name = "checkBoxRGB";
            this.checkBoxRGB.Size = new System.Drawing.Size(94, 20);
            this.checkBoxRGB.TabIndex = 3;
            this.checkBoxRGB.Text = "Set RGB_std";
            this.checkBoxRGB.UseVisualStyleBackColor = true;
            this.checkBoxRGB.CheckedChanged += new System.EventHandler(this.FUN_CheckedChanged);
            // 
            // textBoxBy
            // 
            this.textBoxBy.Enabled = false;
            this.textBoxBy.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxBy.Location = new System.Drawing.Point(300, 185);
            this.textBoxBy.Name = "textBoxBy";
            this.textBoxBy.Size = new System.Drawing.Size(100, 32);
            this.textBoxBy.TabIndex = 9;
            this.textBoxBy.Text = "0.047";
            // 
            // textBoxGy
            // 
            this.textBoxGy.Enabled = false;
            this.textBoxGy.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxGy.Location = new System.Drawing.Point(300, 150);
            this.textBoxGy.Name = "textBoxGy";
            this.textBoxGy.Size = new System.Drawing.Size(100, 32);
            this.textBoxGy.TabIndex = 7;
            this.textBoxGy.Text = "0.711";
            // 
            // textBoxRy
            // 
            this.textBoxRy.Enabled = false;
            this.textBoxRy.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxRy.Location = new System.Drawing.Point(300, 115);
            this.textBoxRy.Name = "textBoxRy";
            this.textBoxRy.Size = new System.Drawing.Size(100, 32);
            this.textBoxRy.TabIndex = 5;
            this.textBoxRy.Text = "0.315";
            // 
            // checkBoxLinear
            // 
            this.checkBoxLinear.AutoSize = true;
            this.checkBoxLinear.Location = new System.Drawing.Point(480, 114);
            this.checkBoxLinear.Name = "checkBoxLinear";
            this.checkBoxLinear.Size = new System.Drawing.Size(61, 20);
            this.checkBoxLinear.TabIndex = 11;
            this.checkBoxLinear.Text = "Linear";
            this.checkBoxLinear.UseVisualStyleBackColor = true;
            // 
            // checkBoxSTD
            // 
            this.checkBoxSTD.AutoSize = true;
            this.checkBoxSTD.Location = new System.Drawing.Point(480, 88);
            this.checkBoxSTD.Name = "checkBoxSTD";
            this.checkBoxSTD.Size = new System.Drawing.Size(81, 20);
            this.checkBoxSTD.TabIndex = 11;
            this.checkBoxSTD.Text = "CompStd";
            this.checkBoxSTD.UseVisualStyleBackColor = true;
            // 
            // checkBoxGL
            // 
            this.checkBoxGL.AutoSize = true;
            this.checkBoxGL.Location = new System.Drawing.Point(480, 62);
            this.checkBoxGL.Name = "checkBoxGL";
            this.checkBoxGL.Size = new System.Drawing.Size(77, 20);
            this.checkBoxGL.TabIndex = 10;
            this.checkBoxGL.Text = "CompGL";
            this.checkBoxGL.UseVisualStyleBackColor = true;
            // 
            // checkBoxW
            // 
            this.checkBoxW.AutoSize = true;
            this.checkBoxW.Location = new System.Drawing.Point(10, 22);
            this.checkBoxW.Name = "checkBoxW";
            this.checkBoxW.Size = new System.Drawing.Size(82, 20);
            this.checkBoxW.TabIndex = 0;
            this.checkBoxW.Text = "Set W_std";
            this.checkBoxW.UseVisualStyleBackColor = true;
            this.checkBoxW.CheckedChanged += new System.EventHandler(this.FUN_CheckedChanged);
            // 
            // textBoxBx
            // 
            this.textBoxBx.Enabled = false;
            this.textBoxBx.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxBx.Location = new System.Drawing.Point(160, 185);
            this.textBoxBx.Name = "textBoxBx";
            this.textBoxBx.Size = new System.Drawing.Size(100, 32);
            this.textBoxBx.TabIndex = 8;
            this.textBoxBx.Text = "0.138";
            // 
            // textBoxGx
            // 
            this.textBoxGx.Enabled = false;
            this.textBoxGx.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxGx.Location = new System.Drawing.Point(160, 150);
            this.textBoxGx.Name = "textBoxGx";
            this.textBoxGx.Size = new System.Drawing.Size(100, 32);
            this.textBoxGx.TabIndex = 6;
            this.textBoxGx.Text = "0.256";
            // 
            // textBoxRx
            // 
            this.textBoxRx.Enabled = false;
            this.textBoxRx.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxRx.Location = new System.Drawing.Point(160, 115);
            this.textBoxRx.Name = "textBoxRx";
            this.textBoxRx.Size = new System.Drawing.Size(100, 32);
            this.textBoxRx.TabIndex = 4;
            this.textBoxRx.Text = "0.684";
            // 
            // textBoxWy
            // 
            this.textBoxWy.Enabled = false;
            this.textBoxWy.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxWy.Location = new System.Drawing.Point(300, 49);
            this.textBoxWy.Name = "textBoxWy";
            this.textBoxWy.Size = new System.Drawing.Size(100, 32);
            this.textBoxWy.TabIndex = 2;
            this.textBoxWy.Text = "0.33";
            // 
            // label_B_coord
            // 
            this.label_B_coord.AutoSize = true;
            this.label_B_coord.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label_B_coord.Location = new System.Drawing.Point(88, 189);
            this.label_B_coord.Name = "label_B_coord";
            this.label_B_coord.Size = new System.Drawing.Size(207, 24);
            this.label_B_coord.TabIndex = 8;
            this.label_B_coord.Text = "B    x :                         y :";
            // 
            // label_G_coord
            // 
            this.label_G_coord.AutoSize = true;
            this.label_G_coord.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label_G_coord.Location = new System.Drawing.Point(88, 154);
            this.label_G_coord.Name = "label_G_coord";
            this.label_G_coord.Size = new System.Drawing.Size(209, 24);
            this.label_G_coord.TabIndex = 8;
            this.label_G_coord.Text = "G    x :                         y :";
            // 
            // label_R_coord
            // 
            this.label_R_coord.AutoSize = true;
            this.label_R_coord.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.label_R_coord.Location = new System.Drawing.Point(88, 119);
            this.label_R_coord.Name = "label_R_coord";
            this.label_R_coord.Size = new System.Drawing.Size(208, 24);
            this.label_R_coord.TabIndex = 8;
            this.label_R_coord.Text = "R    x :                         y :";
            // 
            // textBoxLUM
            // 
            this.textBoxLUM.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxLUM.Location = new System.Drawing.Point(160, 249);
            this.textBoxLUM.Name = "textBoxLUM";
            this.textBoxLUM.Size = new System.Drawing.Size(100, 32);
            this.textBoxLUM.TabIndex = 1;
            this.textBoxLUM.Text = "2000";
            // 
            // textBoxWx
            // 
            this.textBoxWx.Enabled = false;
            this.textBoxWx.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point, ((byte)(136)), true);
            this.textBoxWx.Location = new System.Drawing.Point(160, 49);
            this.textBoxWx.Name = "textBoxWx";
            this.textBoxWx.Size = new System.Drawing.Size(100, 32);
            this.textBoxWx.TabIndex = 1;
            this.textBoxWx.Text = "0.33";
            // 
            // labelOutput
            // 
            this.labelOutput.AutoSize = true;
            this.labelOutput.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.labelOutput.Location = new System.Drawing.Point(476, 22);
            this.labelOutput.Name = "labelOutput";
            this.labelOutput.Size = new System.Drawing.Size(113, 24);
            this.labelOutput.TabIndex = 8;
            this.labelOutput.Text = "Output Sel.";
            // 
            // labelMaxLUM
            // 
            this.labelMaxLUM.AutoSize = true;
            this.labelMaxLUM.Font = new System.Drawing.Font("微軟正黑體", 14F, System.Drawing.FontStyle.Bold);
            this.labelMaxLUM.Location = new System.Drawing.Point(42, 252);
            this.labelMaxLUM.Name = "labelMaxLUM";
            this.labelMaxLUM.Size = new System.Drawing.Size(108, 24);
            this.labelMaxLUM.TabIndex = 8;
            this.labelMaxLUM.Text = "Max LUM :";
            // 
            // Form1
            // 
            this.AutoScaleDimensions = new System.Drawing.SizeF(6F, 12F);
            this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Font;
            this.ClientSize = new System.Drawing.Size(689, 639);
            this.Controls.Add(this.groupBox4);
            this.Controls.Add(this.groupBox1);
            this.Controls.Add(this.groupBox2);
            this.Controls.Add(this.groupBox3);
            this.MaximizeBox = false;
            this.Name = "Form1";
            this.Text = "CDMC_SIM_Tool";
            this.groupBox1.ResumeLayout(false);
            this.groupBox1.PerformLayout();
            this.groupBox2.ResumeLayout(false);
            this.groupBox2.PerformLayout();
            this.groupBox3.ResumeLayout(false);
            this.groupBox3.PerformLayout();
            this.groupBox4.ResumeLayout(false);
            this.groupBox4.PerformLayout();
            this.ResumeLayout(false);

        }

        #endregion

        private System.Windows.Forms.TextBox textBoxCol;
        private System.Windows.Forms.TextBox textBoxRow;
        private System.Windows.Forms.Label label_W_coord;
        private System.Windows.Forms.GroupBox groupBox1;
        private System.Windows.Forms.Button Resolution_Set;
        private System.Windows.Forms.Label label0;
        private System.Windows.Forms.GroupBox groupBox2;
        private System.Windows.Forms.TextBox GL0;
        private System.Windows.Forms.TextBox GL1;
        private System.Windows.Forms.TextBox GL2;
        private System.Windows.Forms.Button Set_GL;
        private System.Windows.Forms.TextBox GL3;
        private System.Windows.Forms.TextBox GL6;
        private System.Windows.Forms.TextBox GL5;
        private System.Windows.Forms.TextBox GL4;
        private System.Windows.Forms.GroupBox groupBox3;
        private System.Windows.Forms.Label label2;
        private System.Windows.Forms.Label label1;
        private System.Windows.Forms.TextBox textBox_FolderPath;
        private System.Windows.Forms.Button Output_Process;
        private System.Windows.Forms.Button buttonGetFolder;
        private System.Windows.Forms.Label label_resolution;
        private System.Windows.Forms.GroupBox groupBox4;
        private System.Windows.Forms.CheckBox checkBoxRGB;
        private System.Windows.Forms.TextBox textBoxBy;
        private System.Windows.Forms.TextBox textBoxGy;
        private System.Windows.Forms.TextBox textBoxRy;
        private System.Windows.Forms.CheckBox checkBoxW;
        private System.Windows.Forms.TextBox textBoxBx;
        private System.Windows.Forms.TextBox textBoxGx;
        private System.Windows.Forms.TextBox textBoxRx;
        private System.Windows.Forms.TextBox textBoxWy;
        private System.Windows.Forms.Label label_B_coord;
        private System.Windows.Forms.Label label_G_coord;
        private System.Windows.Forms.Label label_R_coord;
        private System.Windows.Forms.TextBox textBoxWx;
        private System.Windows.Forms.CheckBox checkBoxSTD;
        private System.Windows.Forms.CheckBox checkBoxGL;
        private System.Windows.Forms.Label labelOutput;
        private System.Windows.Forms.CheckBox checkBox_Expand;
        private System.Windows.Forms.CheckBox checkBoxLinear;
        private System.Windows.Forms.CheckBox checkBoxLUM;
        private System.Windows.Forms.TextBox textBoxLUM;
        private System.Windows.Forms.Label labelMaxLUM;
        private System.Windows.Forms.RadioButton radioBtnLIC;
        private System.Windows.Forms.RadioButton radioBtnRVS;
    }
}

