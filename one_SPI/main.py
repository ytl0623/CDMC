import tkinter as tk
import sys
import os
import struct
import socket
import threading
import re

DEFAULT_PORT = 18888
SPECIAL_GRAYS = [24, 32, 64, 96, 128, 192, 224]
PRESET_GRAYS = [0, 24, 32, 64, 96, 128, 192, 224, 255]

# ==============================================================================
# 規格常數與路徑設定
# 1. 唯一路徑: "/home/auo/Desktop/CDMC/one_SPI/main.py"
# 2. 測試圖片目錄: "/home/auo/Desktop/CDMC/one_SPI/test"
# 3. FD Mode 圖檔目錄: "/home/auo/Desktop/CDMC/one_SPI/fd" (參考 gpio.py)
# ==============================================================================
MAIN_PATH = "/home/auo/Desktop/CDMC/one_SPI/main.py"
TEST_DIR = "/home/auo/Desktop/CDMC/one_SPI/test"
FD_DIR = "/home/auo/Desktop/CDMC/one_SPI/fd"

# ---------- FD Pattern 定義 (參考 gpio.py) ----------
FD_BRIGHTNESS = [2, 10, 100, 800, 2000]
FD_GRAY_COMMON = ["W255", "W63", "W31", "W10", "W0"]
FD_GRAY_100NIT = ["W255", "R255", "G255", "B255",
                  "W63", "W31", "W10", "W0", "GrayRamp"]
ALL_FD_PATTERNS = ["W255", "R255", "G255", "B255",
                   "W63", "W31", "W10", "W0", "GrayRamp"]

# FD Pattern 代號與實體檔案對應表 (相容 gpio.py 代號與 fd/ 檔案名)
FD_PATTERN_MAP = {
    "W255": "W255.bmp",
    "W63": "W063.bmp",
    "W063": "W063.bmp",
    "W31": "W031.bmp",
    "W031": "W031.bmp",
    "W10": "W010.bmp",
    "W010": "W010.bmp",
    "W0": "W000.bmp",
    "W000": "W000.bmp",
    "R255": "R255.bmp",
    "G255": "G255.bmp",
    "B255": "B255.bmp",
    "GRAYRAMP": "GrayRamp_B0_T255.bmp",
    "GRAYRAMP_B0_T255": "GrayRamp_B0_T255.bmp",
}


def get_test_files():
    """
    動態掃描 test 目錄下的所有 BMP 圖片。
    若目錄中沒有任何 BMP 檔案，預設回傳 1.bmp ~ 4.bmp 供介面與測試使用。
    """
    script_dir = os.path.dirname(os.path.abspath(__file__))
    candidate_dirs = [
        TEST_DIR,
        os.path.join(script_dir, "test"),
    ]
    seen = set()
    files = []
    for d in candidate_dirs:
        if os.path.isdir(d):
            try:
                for f in os.listdir(d):
                    if f.lower().endswith(".bmp") and f not in seen:
                        seen.add(f)
                        files.append(f)
            except Exception:
                pass

    if files:
        def natural_sort_key(s):
            return [int(t) if t.isdigit() else t.lower() for t in re.split(r'(\d+)', s)]
        files.sort(key=natural_sort_key)
        return files

    # 若目錄中無圖檔，預設回傳 1.bmp ~ 4.bmp
    return [f"{i}.bmp" for i in range(1, 5)]


# 測試圖片集合 (對齊 cdmc_daemon UART 1-byte val 協定規格: 1~255)
VALID_TEST_NUMBERS = {i for i in range(1, 256)}
VALID_TEST_NAMES = {f"{i}.bmp" for i in range(1, 256)}


def load_bmp_as_photoimage(filepath):
    """
    載入 BMP 檔案並回傳 (tk.PhotoImage, width, height)。
    優先嘗試使用 PIL，若無 PIL 則使用純 Python 解析 24/32/8-bit BMP 並轉換為 PPM 格式交由 tk.PhotoImage 載入。
    """
    try:
        from PIL import Image, ImageTk
        img = Image.open(filepath)
        return ImageTk.PhotoImage(img), img.width, img.height
    except Exception:
        pass

    with open(filepath, "rb") as f:
        data = f.read()
    if len(data) < 54 or data[:2] != b"BM":
        raise ValueError(f"不是有效的 BMP 檔案: {filepath}")

    offset = struct.unpack("<I", data[10:14])[0]
    w = struct.unpack("<i", data[18:22])[0]
    h = struct.unpack("<i", data[22:26])[0]
    bpp = struct.unpack("<H", data[28:30])[0]
    compression = struct.unpack("<I", data[30:34])[0]

    if compression != 0:
        raise ValueError(f"不支援壓縮格式的 BMP (compression={compression})")

    top_down = (h < 0)
    abs_h = abs(h)
    abs_w = abs(w)

    row_stride = ((abs_w * bpp + 31) // 32) * 4
    pixel_data = data[offset:]

    rgb_rows = []
    if bpp == 24:
        for y in range(abs_h):
            row_idx = y if top_down else (abs_h - 1 - y)
            row = pixel_data[row_idx * row_stride : row_idx * row_stride + abs_w * 3]
            rgb = bytearray(abs_w * 3)
            rgb[0::3] = row[2::3]
            rgb[1::3] = row[1::3]
            rgb[2::3] = row[0::3]
            rgb_rows.append(bytes(rgb))
    elif bpp == 32:
        for y in range(abs_h):
            row_idx = y if top_down else (abs_h - 1 - y)
            row = pixel_data[row_idx * row_stride : row_idx * row_stride + abs_w * 4]
            rgb = bytearray(abs_w * 3)
            rgb[0::3] = row[2::4]
            rgb[1::3] = row[1::4]
            rgb[2::3] = row[0::4]
            rgb_rows.append(bytes(rgb))
    elif bpp == 8:
        palette = data[54:offset]
        for y in range(abs_h):
            row_idx = y if top_down else (abs_h - 1 - y)
            row = pixel_data[row_idx * row_stride : row_idx * row_stride + abs_w]
            rgb = bytearray(abs_w * 3)
            for x, idx in enumerate(row):
                pal_idx = idx * 4
                if pal_idx + 3 <= len(palette):
                    rgb[x * 3] = palette[pal_idx + 2]
                    rgb[x * 3 + 1] = palette[pal_idx + 1]
                    rgb[x * 3 + 2] = palette[pal_idx]
            rgb_rows.append(bytes(rgb))
    else:
        raise ValueError(f"不支援的 BMP 色深: {bpp} bpp")

    header = f"P6\n{abs_w} {abs_h}\n255\n".encode("ascii")
    ppm_data = header + b"".join(rgb_rows)
    photo = tk.PhotoImage(data=ppm_data, format="PPM")
    return photo, abs_w, abs_h


def verify_script_path():
    """
    驗證 main.py 的執行路徑。
    規格要求：唯一路徑為 /home/auo/Desktop/CDMC/one_SPI/main.py
    """
    current_path = os.path.abspath(__file__).replace("\\", "/")
    expected_path = os.path.abspath(MAIN_PATH).replace("\\", "/")

    if os.name != "nt":
        real_curr = os.path.realpath(current_path)
        real_exp = os.path.realpath(expected_path)
        if real_curr != real_exp and current_path != expected_path:
            err_msg = f"[RGB_tool 錯誤] main.py 唯一路徑必須為: '{MAIN_PATH}'，當前執行路徑不符: '{current_path}'"
            print(err_msg, file=sys.stderr)
            raise RuntimeError(err_msg)
    else:
        if not current_path.endswith("one_SPI/main.py"):
            print(f"[RGB_tool 提示] 當前為 Windows 開發路徑: '{current_path}' (目標唯一路徑: '{MAIN_PATH}')")


def resolve_bmp_path(target):
    """
    解析指定 BMP 圖片目標路徑。
    支援：
      1. gpio.py 中的 pattern 代號 (例如 W255, W63, W31, W10, W0, R255, G255, B255, GrayRamp 等)
      2. fd 目錄下的圖檔 (W255.bmp, W063.bmp, W031.bmp, W010.bmp, W000.bmp, GrayRamp_B0_T255.bmp 等)
      3. test 目錄下的測試圖片 (例如 1.bmp, 2.bmp, 5.bmp 或數字 1, 2, 5 等，不再限制 1-4)
      4. 任何自訂相對或絕對 BMP 檔案路徑
    """
    if target is None:
        raise ValueError("未指定 BMP 圖片目標")

    s = str(target).strip().strip('"').strip("'")
    if not s:
        raise ValueError("BMP 目標不能為空")

    # 1. 若直接是已存在的檔案路徑
    if os.path.isfile(s):
        return os.path.abspath(s)
    if not s.lower().endswith(".bmp") and os.path.isfile(s + ".bmp"):
        return os.path.abspath(s + ".bmp")

    # 候選搜尋目錄清單 (依優先順序)
    script_dir = os.path.dirname(os.path.abspath(__file__))
    candidate_dirs = [
        os.getcwd(),                                            # 當前工作目錄 (例如在 one_SPI/fd)
        FD_DIR,                                                 # 目標 fd 目錄
        os.path.join(script_dir, "fd"),                         # 本地 fd 目錄
        TEST_DIR,                                               # 目標 test 目錄
        os.path.join(script_dir, "test"),                       # 本地 test 目錄
        script_dir,                                             # script 所在目錄
    ]

    search_dirs = []
    seen = set()
    for d in candidate_dirs:
        norm = os.path.normpath(d)
        if norm not in seen and os.path.isdir(norm):
            seen.add(norm)
            search_dirs.append(norm)

    # 2. 判斷是否為 pattern 名稱或帶副檔名名稱
    clean_name = s.replace("\\", "/").split("/")[-1]
    name_no_ext = clean_name[:-4] if clean_name.lower().endswith(".bmp") else clean_name
    upper_name = name_no_ext.upper()

    candidates_filenames = []
    # 檢查是否為 gpio.py 定義之 pattern 代號
    if upper_name in FD_PATTERN_MAP:
        candidates_filenames.append(FD_PATTERN_MAP[upper_name])

    # 檢查是否為 test 測試圖編號 (不再限制 1-4，任何整數皆支援)
    if s.isdigit():
        candidates_filenames.append(f"{s}.bmp")
        candidates_filenames.append(f"{s}.BMP")

    if clean_name.lower().endswith(".bmp"):
        candidates_filenames.append(clean_name)
        if clean_name.endswith(".bmp"):
            candidates_filenames.append(clean_name[:-4] + ".BMP")
        elif clean_name.endswith(".BMP"):
            candidates_filenames.append(clean_name[:-4] + ".bmp")
    else:
        candidates_filenames.append(f"{clean_name}.bmp")
        candidates_filenames.append(f"{clean_name}.BMP")
        candidates_filenames.append(clean_name)

    # 3. 在各候選目錄中搜尋
    for d in search_dirs:
        for fname in candidates_filenames:
            p = os.path.join(d, fname)
            if os.path.isfile(p):
                return os.path.abspath(p)

    # 若仍然找不到，拋出詳細例外
    raise FileNotFoundError(
        f"找不到 BMP 檔案: '{s}' (嘗試檔名: {candidates_filenames}，搜尋目錄: {search_dirs})"
    )



class MarkedSlider(tk.Frame):
    """
    整合 tk.Scale 與下方的刻度標籤畫布 (tk.Canvas)，
    支援特殊灰階 (24, 32, 64, 96, 128, 192, 224) 的精確標記、直接點選、
    懸停反饋、當前值高亮、以及滑動磁吸 (Snapping)。
    """
    def __init__(self, parent, from_=0, to=255, special_values=None,
                 command=None, bg="#f0f0f0", accent_color="#1976d2",
                 snap_dist=3, **kwargs):
        super().__init__(parent, bg=bg, **kwargs)
        self.from_ = from_
        self.to = to
        self.special_values = special_values if special_values is not None else SPECIAL_GRAYS
        self.accent_color = accent_color
        self.bg = bg
        self.command = command
        self.snap_dist = snap_dist
        self._val = 0
        self._internal_updating = False

        # 滑桿 Scale
        self.slider = tk.Scale(
            self,
            from_=self.from_,
            to=self.to,
            orient=tk.HORIZONTAL,
            bg=self.bg,
            highlightthickness=0,
            showvalue=False,
            command=self._on_scale_command
        )
        self.slider.pack(fill=tk.X)
        self.slider.bind("<Button-1>", self._on_scale_click)

        # 刻度畫布 Canvas (放置於滑桿正下方，寬度自動同步)
        self.canvas = tk.Canvas(self, height=26, bg=self.bg, highlightthickness=0)
        self.canvas.pack(fill=tk.X)
        self.canvas.bind("<Configure>", lambda e: self.draw_ticks())
        self.canvas.bind("<Button-1>", self._on_canvas_click)
        self.canvas.bind("<Motion>", self._on_canvas_motion)
        self.canvas.bind("<Leave>", self._on_canvas_leave)

    def _on_scale_command(self, val_str):
        if self._internal_updating:
            return
        v = int(float(val_str))
        # 滑桿拖動時的磁吸判定 (接近特殊灰階時自動吸附)
        snapped = v
        for sv in self.special_values:
            if abs(v - sv) <= self.snap_dist:
                snapped = sv
                break
        if snapped != v:
            self._internal_updating = True
            self.slider.set(snapped)
            self._internal_updating = False
            v = snapped

        self._val = v
        self.draw_ticks()
        if self.command:
            self.command(v)

    def _on_scale_click(self, event):
        # 點擊滑桿凹槽時，精確跳轉到點選位置，並對特殊灰階進行吸附
        elem = self.slider.identify(event.x, event.y)
        if elem in ("trough1", "trough2"):
            try:
                v = int(self.slider.tk.call(self.slider._w, "get", event.x, event.y))
                for sv in self.special_values:
                    if abs(v - sv) <= self.snap_dist + 2:
                        v = sv
                        break
                self.set(v)
            except Exception:
                pass

    def _on_canvas_click(self, event):
        # 點擊刻度文字或線條時，精確選中該數值
        w = self.slider.winfo_width()
        if w <= 1:
            return
        clicked_val = None
        min_d = 999
        for sv in self.special_values:
            coords = self.slider.coords(sv)
            if not coords:
                continue
            x = coords[0]
            d = abs(event.x - x)
            if d < min_d and d <= 16:
                min_d = d
                clicked_val = sv

        if clicked_val is not None:
            self.set(clicked_val)
        else:
            try:
                v = int(self.slider.tk.call(self.slider._w, "get", event.x, 0))
                for sv in self.special_values:
                    if abs(v - sv) <= self.snap_dist + 2:
                        v = sv
                        break
                self.set(v)
            except Exception:
                pass

    def _on_canvas_motion(self, event):
        # 滑鼠移至刻度上方時顯示手勢指標
        w = self.slider.winfo_width()
        if w <= 1:
            return
        near_any = False
        for sv in self.special_values:
            coords = self.slider.coords(sv)
            if coords and abs(event.x - coords[0]) <= 14:
                near_any = True
                break
        self.canvas.config(cursor="hand2" if near_any else "")

    def _on_canvas_leave(self, event):
        self.canvas.config(cursor="")

    def draw_ticks(self):
        self.canvas.delete("all")
        w = self.slider.winfo_width()
        if w <= 1:
            return

        coords_0 = self.slider.coords(self.from_)
        coords_end = self.slider.coords(self.to)
        if not coords_0 or not coords_end:
            return
        c0 = coords_0[0]
        cend = coords_end[0]

        # 刻度底線
        self.canvas.create_line(c0, 2, cend, 2, fill="#b0b0b0", width=1)

        cur = self._val
        for i, sv in enumerate(self.special_values):
            coords = self.slider.coords(sv)
            if not coords:
                continue
            x = coords[0]
            is_active = (cur == sv)

            # 雙層錯位防重疊：Tier 1 (偶數項 24, 64, 128, 224)；Tier 2 (奇數項 32, 96, 192)
            if i % 2 == 0:
                y2 = 6
                ty = 13
            else:
                y2 = 14
                ty = 21

            color = self.accent_color if is_active else "#555555"
            font = ("Arial", 8, "bold") if is_active else ("Arial", 8)
            line_w = 2 if is_active else 1

            self.canvas.create_line(x, 2, x, y2, fill=color, width=line_w)
            self.canvas.create_text(x, ty, text=str(sv), fill=color, font=font)

            if is_active:
                # 當前選中特殊灰階時的指示圓點
                self.canvas.create_oval(x - 2, 0, x + 2, 4, fill=color, outline=color)

    def get(self):
        return self._val

    def set(self, val):
        self._val = int(val)
        self._internal_updating = True
        self.slider.set(self._val)
        self._internal_updating = False
        self.draw_ticks()
        if self.command:
            self.command(self._val)


class RGBFullscreenApp:
    def __init__(self, root, initial_r=0, initial_g=0, initial_b=0, hide_panel=False, hide_cursor=True):
        self.root = root
        self.root.title("RGB 全畫面顏色檢視器")
        
        # 設定主視窗全螢幕
        self.root.attributes("-fullscreen", True)
        self.root.configure(bg="#000000")

        # 滑鼠游標設定 (預設隱藏，避免畫面顯示或光學量測時游標干擾)
        self.cursor_visible = not hide_cursor
        cursor_val = "none" if hide_cursor else ""
        self.root.config(cursor=cursor_val)

        # 底層圖片標籤 (用於全螢幕顯示 BMP 圖片)
        self.image_label = tk.Label(self.root, bg="#000000", cursor=cursor_val)
        self.current_bmp_photo = None
        self.current_bmp_path = None
        self.is_showing_bmp = False

        # 綁定按鍵
        self.root.bind("<Escape>", lambda e: self.on_close())
        self.root.bind("<F11>", self.toggle_fullscreen)
        self.root.bind("<Control_L>", self.toggle_panel)
        self.root.bind("<Control_R>", self.toggle_panel)
        self.root.bind("<Prior>", lambda e: self.step_special_gray(-1))  # PageUp 上一個特殊灰階
        self.root.bind("<Next>", lambda e: self.step_special_gray(1))    # PageDown 下一個特殊灰階
        self.root.bind("<bracketleft>", lambda e: self.step_special_gray(-1))  # [ 上一個
        self.root.bind("<bracketright>", lambda e: self.step_special_gray(1))  # ] 下一個
        self.root.bind("<p>", lambda e: self.step_fd_pattern(1))         # p 下一個 FD Pattern
        self.root.bind("<P>", lambda e: self.step_fd_pattern(-1))        # P 上一個 FD Pattern
        self.root.bind("<t>", lambda e: self.step_test_image(1))         # t 下一個 Test 測試圖
        self.root.bind("<T>", lambda e: self.step_test_image(-1))        # T 上一個 Test 測試圖
        self.root.bind("<c>", lambda e: self.show_pure_color())          # c 切回純色
        self.root.bind("<C>", lambda e: self.show_pure_color())          # C 切回純色
        self.root.bind("<m>", self.toggle_cursor)                        # m/M 切換滑鼠游標顯示/隱藏
        self.root.bind("<M>", self.toggle_cursor)
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)

        # 面板狀態與位置記憶 (加寬與加高以容納 FD Pattern 快捷按鈕)
        self.is_panel_visible = True
        self.panel_x = 80
        self.panel_y = 80
        self.panel_w = 540
        self.panel_h = 420
        self.current_fd_idx = 0

        # 防迴圈旗標
        self._updating = True
        self._running = True
        self.server_sock = None

        # 數值變數
        self.r_var = tk.StringVar(value=str(max(0, min(255, int(initial_r)))))
        self.g_var = tk.StringVar(value=str(max(0, min(255, int(initial_g)))))
        self.b_var = tk.StringVar(value=str(max(0, min(255, int(initial_b)))))

        # 建立浮動可拖曳的控制面板 (面板內部維持箭頭游標，方便操作按鈕與滑桿)
        self.control_frame = tk.Frame(self.root, bg="#f0f0f0", bd=2, relief=tk.RAISED, cursor="arrow")
        self.control_frame.place(x=self.panel_x, y=self.panel_y, width=self.panel_w, height=self.panel_h)

        # 頂部把手 (用於拖曳)
        self.drag_handle = tk.Label(
            self.control_frame,
            text="RGB 控制 (按住拖曳 / Ctrl 開關 / [ ] 灰階 / P FD / T 測試圖 / M 滑鼠)",
            bg="#505050",
            fg="white",
            font=("Arial", 10, "bold"),
            cursor="fleur"
        )
        self.drag_handle.pack(fill=tk.X)
        self.drag_handle.bind("<ButtonPress-1>", self.on_drag_start)
        self.drag_handle.bind("<B1-Motion>", self.on_drag_motion)

        # 內容區塊
        self.body_frame = tk.Frame(self.control_frame, bg="#f0f0f0", padx=12, pady=6)
        self.body_frame.pack(fill=tk.BOTH, expand=True)

        self.sliders = {}
        self.entries = {}

        channels = [
            ("R", self.r_var, "#d32f2f"),
            ("G", self.g_var, "#2e7d32"),
            ("B", self.b_var, "#1976d2")
        ]

        for name, var, color in channels:
            row = tk.Frame(self.body_frame, bg="#f0f0f0")
            row.pack(fill=tk.X, pady=(1, 0))

            lbl = tk.Label(
                row,
                text=f"{name}:",
                font=("Arial", 10, "bold"),
                fg=color,
                bg="#f0f0f0",
                width=3,
                anchor="w"
            )
            lbl.pack(side=tk.LEFT)

            slider = MarkedSlider(
                row,
                from_=0,
                to=255,
                special_values=SPECIAL_GRAYS,
                accent_color=color,
                bg="#f0f0f0",
                command=lambda val, ch=name: self.on_slider_change(ch, val)
            )
            slider.pack(side=tk.LEFT, fill=tk.X, expand=True, padx=(4, 8))
            slider.set(int(var.get()))
            self.sliders[name] = slider

            entry = tk.Entry(
                row,
                textvariable=var,
                width=5,
                font=("Arial", 10, "bold"),
                justify="center"
            )
            entry.pack(side=tk.RIGHT)
            self.entries[name] = entry

            entry.bind("<FocusOut>", lambda e, ch=name: self.normalize_entry(ch))
            entry.bind("<Return>", lambda e, ch=name: self.normalize_entry(ch))

        # 監聽鍵盤輸入變更
        self.r_var.trace_add("write", lambda *args: self.on_entry_change("R"))
        self.g_var.trace_add("write", lambda *args: self.on_entry_change("G"))
        self.b_var.trace_add("write", lambda *args: self.on_entry_change("B"))

        # 特殊灰階快捷列 (一鍵將 R=G=B 同步設定為該灰階)
        preset_row = tk.Frame(self.body_frame, bg="#f0f0f0")
        preset_row.pack(fill=tk.X, pady=(4, 2))

        preset_lbl = tk.Label(
            preset_row,
            text="灰階:",
            font=("Arial", 9, "bold"),
            bg="#f0f0f0",
            width=4,
            anchor="w"
        )
        preset_lbl.pack(side=tk.LEFT)

        self.preset_buttons = {}
        btns_container = tk.Frame(preset_row, bg="#f0f0f0")
        btns_container.pack(side=tk.LEFT, fill=tk.X, expand=True)

        for val in PRESET_GRAYS:
            is_special = val in SPECIAL_GRAYS
            fg_color = "#0d47a1" if is_special else "#424242"
            btn = tk.Button(
                btns_container,
                text=str(val),
                font=("Arial", 8, "bold" if is_special else "normal"),
                fg=fg_color,
                bg="#ffffff",
                relief=tk.RAISED,
                bd=1,
                padx=2,
                pady=1,
                cursor="hand2",
                command=lambda v=val: self.set_grayscale(v)
            )
            btn.pack(side=tk.LEFT, padx=1, expand=True, fill=tk.X)
            self.preset_buttons[val] = btn

        # 色碼資訊列
        self.info_label = tk.Label(
            self.body_frame,
            text="HEX: #000000 | RGB: (0, 0, 0)",
            font=("Consolas", 9, "bold"),
            bg="#f0f0f0",
            fg="#333333"
        )
        self.info_label.pack(pady=(4, 0))

        # FD Pattern 快捷列 (參考 gpio.py 定義)
        fd_row = tk.Frame(self.body_frame, bg="#f0f0f0")
        fd_row.pack(fill=tk.X, pady=(3, 1))

        fd_lbl = tk.Label(
            fd_row,
            text="FD:",
            font=("Arial", 9, "bold"),
            bg="#f0f0f0",
            width=4,
            anchor="w"
        )
        fd_lbl.pack(side=tk.LEFT)

        fd_container = tk.Frame(fd_row, bg="#f0f0f0")
        fd_container.pack(side=tk.LEFT, fill=tk.X, expand=True)

        self.fd_buttons = {}
        for p_name in ALL_FD_PATTERNS:
            disp_text = "Ramp" if p_name == "GrayRamp" else p_name
            fg_col = "#004d40" if p_name.startswith("W") else ("#b71c1c" if p_name == "R255" else ("#1b5e20" if p_name == "G255" else ("#0d47a1" if p_name == "B255" else "#333333")))
            btn = tk.Button(
                fd_container,
                text=disp_text,
                font=("Arial", 8, "bold" if "255" in p_name else "normal"),
                fg=fg_col,
                bg="#ffffff",
                relief=tk.RAISED,
                bd=1,
                padx=2,
                pady=1,
                cursor="hand2",
                command=lambda pat=p_name: self.show_bmp(pat)
            )
            btn.pack(side=tk.LEFT, padx=1, expand=True, fill=tk.X)
            self.fd_buttons[p_name] = btn

        # 測試圖檔快捷列 (支援 test 目錄下所有 BMP 圖片與純色切回)
        self.bmp_row = tk.Frame(self.body_frame, bg="#f0f0f0")
        self.bmp_row.pack(fill=tk.X, pady=(2, 1))

        self.bmp_lbl = tk.Label(
            self.bmp_row,
            text="Test:",
            font=("Arial", 9, "bold"),
            bg="#f0f0f0",
            width=4,
            anchor="w"
        )
        self.bmp_lbl.pack(side=tk.LEFT)

        self.bmp_container = tk.Frame(self.bmp_row, bg="#f0f0f0")
        self.bmp_container.pack(side=tk.LEFT, fill=tk.X, expand=True)

        self.test_buttons = {}
        self.pure_button = None
        self.build_test_buttons()

        # 若指定隱藏面板
        if hide_panel:
            self.toggle_panel()

        # 初始化完成
        self._updating = False
        self.update_color()

    def build_test_buttons(self):
        """依據 test 目錄中的圖檔動態建立測試圖快捷按鈕"""
        for w in self.bmp_container.winfo_children():
            w.destroy()
        self.test_buttons.clear()

        test_files = get_test_files()
        self.current_test_files = test_files

        max_per_row = 8
        total_items = len(test_files) + 1  # 包含純色按鈕

        if total_items <= max_per_row:
            for fname in test_files:
                btn = tk.Button(
                    self.bmp_container,
                    text=fname,
                    font=("Arial", 8),
                    fg="#1a237e",
                    bg="#ffffff",
                    relief=tk.RAISED,
                    bd=1,
                    padx=2,
                    pady=1,
                    cursor="hand2",
                    command=lambda f=fname: self.show_bmp(f)
                )
                btn.pack(side=tk.LEFT, padx=1, expand=True, fill=tk.X)
                self.test_buttons[fname] = btn

            pure_btn = tk.Button(
                self.bmp_container,
                text="純色",
                font=("Arial", 8, "bold"),
                fg="#c2185b",
                bg="#ffffff",
                relief=tk.RAISED,
                bd=1,
                padx=2,
                pady=1,
                cursor="hand2",
                command=self.show_pure_color
            )
            pure_btn.pack(side=tk.LEFT, padx=1, expand=True, fill=tk.X)
            self.pure_button = pure_btn
        else:
            for i, fname in enumerate(test_files):
                r = i // max_per_row
                c = i % max_per_row
                btn = tk.Button(
                    self.bmp_container,
                    text=fname,
                    font=("Arial", 8),
                    fg="#1a237e",
                    bg="#ffffff",
                    relief=tk.RAISED,
                    bd=1,
                    padx=2,
                    pady=1,
                    cursor="hand2",
                    command=lambda f=fname: self.show_bmp(f)
                )
                btn.grid(row=r, column=c, padx=1, pady=1, sticky="nsew")
                self.bmp_container.columnconfigure(c, weight=1)
                self.test_buttons[fname] = btn

            pure_idx = len(test_files)
            pr = pure_idx // max_per_row
            pc = pure_idx % max_per_row
            pure_btn = tk.Button(
                self.bmp_container,
                text="純色",
                font=("Arial", 8, "bold"),
                fg="#c2185b",
                bg="#ffffff",
                relief=tk.RAISED,
                bd=1,
                padx=2,
                pady=1,
                cursor="hand2",
                command=self.show_pure_color
            )
            pure_btn.grid(row=pr, column=pc, padx=1, pady=1, sticky="nsew")
            self.bmp_container.columnconfigure(pc, weight=1)
            self.pure_button = pure_btn

            extra_h = pr * 26
            new_h = max(420, 420 + extra_h)
            if new_h != self.panel_h:
                self.panel_h = new_h
                if self.is_panel_visible:
                    self.control_frame.place(x=self.panel_x, y=self.panel_y, width=self.panel_w, height=self.panel_h)

    def on_drag_start(self, event):
        self.drag_start_x = event.x
        self.drag_start_y = event.y

    def on_drag_motion(self, event):
        x = self.control_frame.winfo_x() - self.drag_start_x + event.x
        y = self.control_frame.winfo_y() - self.drag_start_y + event.y
        self.panel_x = x
        self.panel_y = y
        self.control_frame.place(x=x, y=y)

    def toggle_panel(self, event=None):
        if self.is_panel_visible:
            self.panel_x = self.control_frame.winfo_x()
            self.panel_y = self.control_frame.winfo_y()
            self.control_frame.place_forget()
        else:
            self.control_frame.place(x=self.panel_x, y=self.panel_y, width=self.panel_w, height=self.panel_h)
            self.control_frame.lift()
        self.is_panel_visible = not self.is_panel_visible

    def show_panel(self):
        if not self.is_panel_visible:
            self.toggle_panel()
        self.control_frame.lift()

    def hide_panel(self):
        if self.is_panel_visible:
            self.toggle_panel()

    def toggle_fullscreen(self, event=None):
        is_fs = self.root.attributes("-fullscreen")
        self.root.attributes("-fullscreen", not is_fs)

    def show_cursor(self):
        """顯示滑鼠游標"""
        self.cursor_visible = True
        self.root.config(cursor="")
        self.image_label.config(cursor="")
        if hasattr(self, "info_label") and self.is_panel_visible:
            self.info_label.config(text="滑鼠游標: 已顯示")
        print("[RGB_tool] 滑鼠游標: 已顯示")

    def hide_cursor(self):
        """隱藏滑鼠游標"""
        self.cursor_visible = False
        self.root.config(cursor="none")
        self.image_label.config(cursor="none")
        if hasattr(self, "info_label") and self.is_panel_visible:
            self.info_label.config(text="滑鼠游標: 已隱藏")
        print("[RGB_tool] 滑鼠游標: 已隱藏")

    def toggle_cursor(self, event=None):
        """切換滑鼠游標顯示/隱藏 (快捷鍵 M)"""
        if self.cursor_visible:
            self.hide_cursor()
        else:
            self.show_cursor()

    def on_slider_change(self, ch, val):
        if self._updating:
            return
        if self.is_showing_bmp:
            self.is_showing_bmp = False
            self.image_label.place_forget()
        self._updating = True
        v = int(val)
        var = getattr(self, f"{ch.lower()}_var")
        if var.get() != str(v):
            var.set(str(v))
        self.update_color()
        self._updating = False

    def on_entry_change(self, ch):
        if self._updating:
            return
        if self.is_showing_bmp:
            self.is_showing_bmp = False
            self.image_label.place_forget()
        var = getattr(self, f"{ch.lower()}_var")
        val_str = var.get().strip()
        if not val_str:
            return
        try:
            v = int(val_str)
            v = max(0, min(255, v))
            self._updating = True
            self.sliders[ch].set(v)
            self.update_color()
            self._updating = False
        except ValueError:
            pass

    def normalize_entry(self, ch):
        var = getattr(self, f"{ch.lower()}_var")
        v = self.sliders[ch].get()
        var.set(str(v))

    def set_rgb(self, r, g, b):
        if self.is_showing_bmp:
            self.is_showing_bmp = False
            self.image_label.place_forget()
        try:
            r = max(0, min(255, int(r)))
            g = max(0, min(255, int(g)))
            b = max(0, min(255, int(b)))
        except (ValueError, TypeError):
            return
        self._updating = True
        self.r_var.set(str(r))
        self.g_var.set(str(g))
        self.b_var.set(str(b))
        if "R" in self.sliders:
            self.sliders["R"].set(r)
        if "G" in self.sliders:
            self.sliders["G"].set(g)
        if "B" in self.sliders:
            self.sliders["B"].set(b)
        self._updating = False
        self.update_color()
        self.highlight_bmp_buttons(None, None)

    def show_bmp(self, bmp_target):
        """全螢幕顯示指定 BMP 圖檔 (支援 FD Pattern、test 測試圖或任意 BMP 檔案)"""
        try:
            path = resolve_bmp_path(bmp_target)
        except Exception as e:
            err_msg = f"[RGB_tool 錯誤] {e}"
            print(err_msg, file=sys.stderr)
            if hasattr(self, "info_label"):
                self.info_label.config(text=f"錯誤: {e}")
            return False

        try:
            photo, w, h = load_bmp_as_photoimage(path)
            self.current_bmp_photo = photo
            self.current_bmp_path = path
            self.is_showing_bmp = True

            self.image_label.configure(image=photo, bg="#000000")
            self.image_label.place(x=0, y=0, relwidth=1.0, relheight=1.0)
            self.image_label.lift()

            if self.is_panel_visible:
                self.control_frame.lift()

            fname = os.path.basename(path)
            if hasattr(self, "info_label"):
                self.info_label.config(text=f"BMP: {fname} ({w}x{h})")
            print(f"[RGB_tool] 顯示 BMP 圖片: {path} ({w}x{h})")

            # 若為 test 資料夾中的圖檔且尚未建立按鈕，動態重建按鈕
            if hasattr(self, "test_buttons"):
                test_keys_lower = {str(k).lower() for k in self.test_buttons.keys()}
                if fname.lower() not in test_keys_lower:
                    test_files = get_test_files()
                    if any(f.lower() == fname.lower() for f in test_files):
                        self.build_test_buttons()

            self.highlight_bmp_buttons(path, bmp_target)
            return True
        except Exception as e:
            err_msg = f"[RGB_tool 錯誤] 載入 BMP 失敗 {path}: {e}"
            print(err_msg, file=sys.stderr)
            if hasattr(self, "info_label"):
                self.info_label.config(text=f"載入失敗: {e}")
            return False

    def show_pure_color(self):
        """切換回純色模式 (隱藏 BMP 圖片)"""
        if self.is_showing_bmp:
            self.is_showing_bmp = False
            self.image_label.place_forget()
            self.update_color()
            self.highlight_bmp_buttons(None, None)

    def step_fd_pattern(self, direction):
        """切換至上一個或下一個 FD Pattern (參考 gpio.py 定義)"""
        self.current_fd_idx = (self.current_fd_idx + direction) % len(ALL_FD_PATTERNS)
        self.show_bmp(ALL_FD_PATTERNS[self.current_fd_idx])

    def step_test_image(self, direction):
        """切換至上一個或下一個 test 測試圖片"""
        test_files = get_test_files()
        if not test_files:
            return
        cur_idx = -1
        if self.is_showing_bmp and self.current_bmp_path:
            cur_base = os.path.basename(self.current_bmp_path).lower()
            for i, f in enumerate(test_files):
                if f.lower() == cur_base:
                    cur_idx = i
                    break
        if cur_idx == -1:
            next_idx = 0 if direction > 0 else len(test_files) - 1
        else:
            next_idx = (cur_idx + direction) % len(test_files)
        self.show_bmp(test_files[next_idx])

    def highlight_bmp_buttons(self, path=None, bmp_target=None):
        """高亮目前顯示的 BMP 按鈕或純色按鈕"""
        if not hasattr(self, "fd_buttons") or not hasattr(self, "test_buttons"):
            return
        
        target_str = str(bmp_target or "").upper()
        base_name = os.path.basename(path).lower() if path else ""

        # 重設純色按鈕樣式
        if hasattr(self, "pure_button"):
            if not self.is_showing_bmp:
                self.pure_button.config(bg="#c2185b", fg="#ffffff", relief=tk.SUNKEN)
            else:
                self.pure_button.config(bg="#ffffff", fg="#c2185b", relief=tk.RAISED)

        # FD Pattern 按鈕
        for pat_name, btn in self.fd_buttons.items():
            matched = False
            if self.is_showing_bmp:
                mapped_file = FD_PATTERN_MAP.get(pat_name.upper(), "").lower()
                if target_str == pat_name.upper() or base_name == mapped_file or base_name == f"{pat_name.lower()}.bmp":
                    matched = True
            
            fg_col = "#004d40" if pat_name.startswith("W") else ("#b71c1c" if pat_name == "R255" else ("#1b5e20" if pat_name == "G255" else ("#0d47a1" if pat_name == "B255" else "#333333")))
            if matched:
                btn.config(bg="#00796b" if pat_name.startswith("W") else ("#d32f2f" if pat_name == "R255" else ("#388e3c" if pat_name == "G255" else ("#1976d2" if pat_name == "B255" else "#555555"))),
                           fg="#ffffff", relief=tk.SUNKEN)
            else:
                btn.config(bg="#ffffff", fg=fg_col, relief=tk.RAISED)

        # 測試圖片按鈕 (支援 test 目錄下所有圖檔)
        for fname, btn in self.test_buttons.items():
            matched = False
            if self.is_showing_bmp:
                fname_lower = str(fname).lower()
                fname_no_ext = fname_lower[:-4] if fname_lower.endswith(".bmp") else fname_lower
                if base_name == fname_lower or target_str == str(fname).upper() or target_str == fname_no_ext.upper():
                    matched = True
            if matched:
                btn.config(bg="#1a237e", fg="#ffffff", relief=tk.SUNKEN)
            else:
                btn.config(bg="#ffffff", fg="#1a237e", relief=tk.RAISED)

    def set_grayscale(self, val):
        """一鍵同步設定 R, G, B 為同一個特殊灰階"""
        self.set_rgb(val, val, val)

    def step_special_gray(self, direction):
        """切換至上一個或下一個特殊灰階"""
        cur = self.sliders["R"].get()
        if direction > 0:
            candidates = [v for v in PRESET_GRAYS if v > cur]
            target = candidates[0] if candidates else PRESET_GRAYS[0]
        else:
            candidates = [v for v in PRESET_GRAYS if v < cur]
            target = candidates[-1] if candidates else PRESET_GRAYS[-1]
        self.set_grayscale(target)

    def highlight_presets(self, r, g, b):
        """若目前 R==G==B 為特殊灰階之一，高亮顯示該快捷按鈕"""
        if not hasattr(self, "preset_buttons"):
            return
        is_gray = (r == g == b)
        for val, btn in self.preset_buttons.items():
            if is_gray and val == r:
                btn.config(bg="#1976d2", fg="#ffffff", relief=tk.SUNKEN)
            else:
                is_special = val in SPECIAL_GRAYS
                fg_color = "#0d47a1" if is_special else "#424242"
                btn.config(bg="#ffffff", fg=fg_color, relief=tk.RAISED)

    def update_color(self):
        if not hasattr(self, "info_label"):
            return
        try:
            r = int(self.r_var.get() or self.sliders["R"].get())
            g = int(self.g_var.get() or self.sliders["G"].get())
            b = int(self.b_var.get() or self.sliders["B"].get())
        except ValueError:
            r = self.sliders["R"].get()
            g = self.sliders["G"].get()
            b = self.sliders["B"].get()

        r = max(0, min(255, r))
        g = max(0, min(255, g))
        b = max(0, min(255, b))

        hex_color = f"#{r:02x}{g:02x}{b:02x}"
        self.root.configure(bg=hex_color)
        tag = ""
        if r == g == b and r in SPECIAL_GRAYS:
            tag = f" [特殊灰階 {r}]"
        self.info_label.config(text=f"HEX: {hex_color.upper()} | RGB: ({r}, {g}, {b}){tag}")
        self.highlight_presets(r, g, b)

    def on_close(self):
        self._running = False
        if self.server_sock:
            try:
                self.server_sock.close()
            except Exception:
                pass
        self.root.quit()
        self.root.destroy()

    def start_ipc_server(self, host="127.0.0.1", port=DEFAULT_PORT):
        self.server_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            self.server_sock.bind((host, port))
            self.server_sock.listen(5)
            self.server_sock.settimeout(0.5)
        except Exception as e:
            print(f"[RGB_tool] IPC server bind error on {host}:{port} ({e})")
            return

        def server_worker():
            while self._running:
                try:
                    conn, _ = self.server_sock.accept()
                except socket.timeout:
                    continue
                except Exception:
                    break
                try:
                    conn.settimeout(1.0)
                    raw = conn.recv(1024)
                    if not raw:
                        continue
                    data = raw.decode("utf-8", errors="ignore").strip()
                    parts = data.split()
                    if not parts:
                        continue
                    if len(parts) >= 2 and parts[0].upper() in ("BMP", "SHOW_BMP"):
                        bmp_t = data.split(maxsplit=1)[1].strip()
                        try:
                            resolve_bmp_path(bmp_t)
                            self.root.after(0, self.show_bmp, bmp_t)
                            conn.sendall(b"OK\n")
                        except Exception as e:
                            print(f"[RGB_tool 錯誤] IPC 收到無效 BMP 請求: '{bmp_t}' ({e})", file=sys.stderr)
                            if hasattr(self, "info_label"):
                                self.root.after(0, lambda err=str(e): self.info_label.config(text=f"錯誤: {err}"))
                            conn.sendall(f"ERR: {e}\n".encode("utf-8"))
                    elif parts[0].upper() in ("COLOR", "PURE"):
                        try:
                            self.root.after(0, self.show_pure_color)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif len(parts) >= 3 and parts[0].lstrip("-").isdigit():
                        r, g, b = int(parts[0]), int(parts[1]), int(parts[2])
                        try:
                            self.root.after(0, self.set_rgb, r, g, b)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif len(parts) == 2 and parts[0].upper() == "GRAY":
                        gray_val = int(parts[1])
                        try:
                            self.root.after(0, self.set_grayscale, gray_val)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif len(parts) == 1 and parts[0].isdigit():
                        gray_val = int(parts[0])
                        try:
                            self.root.after(0, self.set_grayscale, gray_val)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif data.upper() == "PANEL_ON":
                        try:
                            self.root.after(0, self.show_panel)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif data.upper() == "PANEL_OFF":
                        try:
                            self.root.after(0, self.hide_panel)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif data.upper() in ("CURSOR_ON", "SHOW_CURSOR"):
                        try:
                            self.root.after(0, self.show_cursor)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif data.upper() in ("CURSOR_OFF", "HIDE_CURSOR"):
                        try:
                            self.root.after(0, self.hide_cursor)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif data.upper() in ("CURSOR_TOGGLE", "TOGGLE_CURSOR"):
                        try:
                            self.root.after(0, self.toggle_cursor)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    elif data.upper() == "QUIT":
                        try:
                            self.root.after(0, self.on_close)
                        except Exception:
                            pass
                        conn.sendall(b"OK\n")
                    else:
                        conn.sendall(b"ERR\n")
                except Exception:
                    pass
                finally:
                    conn.close()

        self.server_thread = threading.Thread(target=server_worker, daemon=True)
        self.server_thread.start()


def try_send_to_existing(r, g, b, host="127.0.0.1", port=DEFAULT_PORT):
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(0.5)
        s.connect((host, port))
        msg = f"{r} {g} {b}\n".encode("utf-8")
        s.sendall(msg)
        res = s.recv(1024)
        s.close()
        return True
    except Exception:
        return False


def try_send_bmp_to_existing(target, host="127.0.0.1", port=DEFAULT_PORT):
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(0.5)
        s.connect((host, port))
        msg = f"BMP {target}\n".encode("utf-8")
        s.sendall(msg)
        res = s.recv(1024)
        s.close()
        return b"OK" in res
    except Exception:
        return False


if __name__ == "__main__":
    try:
        verify_script_path()
    except RuntimeError as e:
        sys.exit(1)

    init_r, init_g, init_b = 0, 0, 0
    has_args = False
    hide_panel = False
    bmp_target = None
    hide_cursor = True  # 預設不顯示滑鼠游標

    # 檢查是否有指定顯示/隱藏滑鼠參數
    if "--show-cursor" in sys.argv:
        hide_cursor = False
        sys.argv.remove("--show-cursor")
    elif "--hide-cursor" in sys.argv:
        hide_cursor = True
        sys.argv.remove("--hide-cursor")

    # 檢查是否有 BMP 相關參數
    for idx, arg in enumerate(sys.argv[1:], 1):
        if arg in ("--bmp", "-bmp", "-B") and idx < len(sys.argv) - 1:
            bmp_target = sys.argv[idx + 1]
            has_args = True
            break
        elif arg.lower().endswith(".bmp") and not arg.startswith("-"):
            bmp_target = arg
            has_args = True
            break
        elif not arg.startswith("-") and (arg.upper() in FD_PATTERN_MAP or arg in ALL_FD_PATTERNS):
            bmp_target = arg
            has_args = True
            break

    if bmp_target:
        try:
            resolve_bmp_path(bmp_target)
        except Exception as e:
            print(f"[RGB_tool 錯誤] {e}", file=sys.stderr)
            sys.exit(1)

        # 若已有實例運行中，發送 BMP 指令後退出
        if try_send_bmp_to_existing(bmp_target):
            sys.exit(0)
    elif len(sys.argv) >= 4 and not sys.argv[1].startswith("-"):
        try:
            init_r = int(sys.argv[1])
            init_g = int(sys.argv[2])
            init_b = int(sys.argv[3])
            has_args = True
        except ValueError:
            pass
    elif len(sys.argv) == 2 and not sys.argv[1].startswith("-"):
        arg_val = sys.argv[1]
        try:
            # 單一參數灰階模式，如 python main.py 96
            gray = int(arg_val)
            init_r = init_g = init_b = gray
            has_args = True
        except ValueError:
            # 非純數字，作為 BMP 代號或路徑 (例如 python main.py W255)
            bmp_target = arg_val
            has_args = True
            try:
                resolve_bmp_path(bmp_target)
            except Exception as e:
                print(f"[RGB_tool 錯誤] {e}", file=sys.stderr)
                sys.exit(1)
            if try_send_bmp_to_existing(bmp_target):
                sys.exit(0)
    elif len(sys.argv) > 1:
        import argparse
        parser = argparse.ArgumentParser(description="RGB Fullscreen Tool")
        parser.add_argument("rgb", nargs="*", type=str, help="R G B values (0-255), single gray value, or BMP file")
        parser.add_argument("-r", type=int, default=None)
        parser.add_argument("-g", type=int, default=None)
        parser.add_argument("-b", type=int, default=None)
        parser.add_argument("--bmp", "-B", type=str, default=None)
        parser.add_argument("--hide-panel", action="store_true")
        parser.add_argument("--show-cursor", action="store_true", help="顯示滑鼠游標")
        parser.add_argument("--hide-cursor", action="store_true", help="隱藏滑鼠游標 (預設)")
        args, _ = parser.parse_known_args()
        if args.show_cursor:
            hide_cursor = False
        if args.hide_cursor:
            hide_cursor = True
        if args.bmp:
            bmp_target = args.bmp
            has_args = True
            try:
                resolve_bmp_path(bmp_target)
            except Exception as e:
                print(f"[RGB_tool 錯誤] {e}", file=sys.stderr)
                sys.exit(1)
            if try_send_bmp_to_existing(bmp_target):
                sys.exit(0)
        elif args.rgb:
            if len(args.rgb) >= 3 and args.rgb[0].isdigit():
                init_r, init_g, init_b = int(args.rgb[0]), int(args.rgb[1]), int(args.rgb[2])
                has_args = True
            elif len(args.rgb) == 1:
                if args.rgb[0].isdigit():
                    init_r = init_g = init_b = int(args.rgb[0])
                    has_args = True
                else:
                    bmp_target = args.rgb[0]
                    has_args = True
                    try:
                        resolve_bmp_path(bmp_target)
                    except Exception as e:
                        print(f"[RGB_tool 錯誤] {e}", file=sys.stderr)
                        sys.exit(1)
                    if try_send_bmp_to_existing(bmp_target):
                        sys.exit(0)
        else:
            if args.r is not None:
                init_r = args.r
                has_args = True
            if args.g is not None:
                init_g = args.g
                has_args = True
            if args.b is not None:
                init_b = args.b
                has_args = True
        if args.hide_panel:
            hide_panel = True

    # 若帶參數啟動且未明確指定，預設隱藏面板以保持全螢幕純色/圖片
    if has_args and not hide_panel:
        hide_panel = True

    # 若已有執行中的實例且是純色模式，傳送顏色後直接結束
    if has_args and not bmp_target:
        if try_send_to_existing(init_r, init_g, init_b):
            sys.exit(0)

    root = tk.Tk()
    app = RGBFullscreenApp(root, initial_r=init_r, initial_g=init_g, initial_b=init_b, hide_panel=hide_panel, hide_cursor=hide_cursor)
    app.start_ipc_server()
    if bmp_target:
        app.root.after(50, lambda: app.show_bmp(bmp_target))
    root.mainloop()