#
#   python viewer.py                  從 S06 第一張開始自動輪播
#   python viewer.py --interval 5     每 5 秒換一張
#   python viewer.py --no-auto        不自動輪播，停在第一張
#   python viewer.py 11               直接顯示 11.bmp 並暫停輪播
#   python viewer.py --show-panel     啟動時顯示控制面板
#

import tkinter as tk
import sys
import os
import re
import struct
import socket
import threading

DEFAULT_PORT = 18888

# 控制面板配色
PANEL = "#1b1f27"
CARD = "#242933"
TEXT = "#f4f6f8"
MUTED = "#9ca5b1"
BORDER = "#343b47"
WHITE = "#ffffff"
ACCENT = "#4d9cff"

# 輪播圖片來源資料夾（位於 fd 資料夾底下）
PATTERN_SUBDIR = "S06"
# 面板上每列顯示的按鈕數
BUTTON_COLS = 8
# 自動輪播：預設開啟，每張停留秒數（可用 --interval 秒數 覆寫）
AUTO_PLAY_DEFAULT = True
AUTO_PLAY_INTERVAL_SEC = 1.0


def get_fd_dir():
    script_dir = os.path.dirname(os.path.abspath(__file__))
    candidates = [
        script_dir,
        os.path.join(script_dir, "fd"),
        os.path.abspath(os.path.join(script_dir, "..", "..", "..", "CDMC", "one_SPI", "fd")),
        "/home/auo/Desktop/CDMC/one_SPI/fd",
    ]
    for d in candidates:
        if os.path.isdir(d) and (
            os.path.isfile(os.path.join(d, "fd.py"))
            or any(f.lower().endswith(".bmp") for f in os.listdir(d))
        ):
            return os.path.abspath(d)
    return script_dir


def natural_key(name):
    """自然排序：2.bmp < 3.bmp < ... < 9.bmp < 11.bmp < 19.bmp"""
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", name)]


def sample_bmp_color(filepath, default="#2b313c"):
    """讀取 BMP 中心點像素顏色，作為面板預覽色塊"""
    try:
        with open(filepath, "rb") as f:
            header = f.read(54)
            if len(header) < 54 or header[:2] != b"BM":
                return default
            offset = struct.unpack("<I", header[10:14])[0]
            w = abs(struct.unpack("<i", header[18:22])[0])
            h = abs(struct.unpack("<i", header[22:26])[0])
            bpp = struct.unpack("<H", header[28:30])[0]
            compression = struct.unpack("<I", header[30:34])[0]
            if bpp not in (24, 32) or compression != 0 or w == 0 or h == 0:
                return default
            stride = ((w * bpp + 31) // 32) * 4
            f.seek(offset + (h // 2) * stride + (w // 2) * (bpp // 8))
            px = f.read(3)
            if len(px) < 3:
                return default
            b, g, r = px[0], px[1], px[2]
            return f"#{r:02x}{g:02x}{b:02x}"
    except Exception:
        return default


def scan_pattern_bmps(pattern_dir):
    """掃描輪播資料夾內所有 BMP，依檔名自然排序"""
    if not os.path.isdir(pattern_dir):
        return []
    files = [
        f for f in os.listdir(pattern_dir)
        if f.lower().endswith(".bmp") and os.path.isfile(os.path.join(pattern_dir, f))
    ]
    files.sort(key=natural_key)
    return [(f[:-4], f, sample_bmp_color(os.path.join(pattern_dir, f))) for f in files]


def load_bmp_as_photoimage(filepath):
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

    top_down = h < 0
    abs_h, abs_w = abs(h), abs(w)
    row_stride = ((abs_w * bpp + 31) // 32) * 4
    pixel_data = data[offset:]
    rgb_rows = []

    if bpp == 24:
        for y in range(abs_h):
            row_idx = y if top_down else abs_h - 1 - y
            row = pixel_data[row_idx * row_stride:row_idx * row_stride + abs_w * 3]
            rgb = bytearray(abs_w * 3)
            rgb[0::3], rgb[1::3], rgb[2::3] = row[2::3], row[1::3], row[0::3]
            rgb_rows.append(bytes(rgb))
    elif bpp == 32:
        for y in range(abs_h):
            row_idx = y if top_down else abs_h - 1 - y
            row = pixel_data[row_idx * row_stride:row_idx * row_stride + abs_w * 4]
            rgb = bytearray(abs_w * 3)
            rgb[0::3], rgb[1::3], rgb[2::3] = row[2::4], row[1::4], row[0::4]
            rgb_rows.append(bytes(rgb))
    elif bpp == 8:
        palette = data[54:offset]
        for y in range(abs_h):
            row_idx = y if top_down else abs_h - 1 - y
            row = pixel_data[row_idx * row_stride:row_idx * row_stride + abs_w]
            rgb = bytearray(abs_w * 3)
            for x, idx in enumerate(row):
                p = idx * 4
                if p + 3 <= len(palette):
                    rgb[x * 3:x * 3 + 3] = bytes((palette[p + 2], palette[p + 1], palette[p]))
            rgb_rows.append(bytes(rgb))
    else:
        raise ValueError(f"不支援的 BMP 色深: {bpp} bpp")

    ppm = f"P6\n{abs_w} {abs_h}\n255\n".encode("ascii") + b"".join(rgb_rows)
    return tk.PhotoImage(data=ppm, format="PPM"), abs_w, abs_h


def resolve_bmp_path(target, fd_dir=None, extra_dirs=()):
    """
    依序尋找 BMP：
      1. 原始路徑
      2. extra_dirs（S06）→ fd_dir 內的同名檔（可省略 .bmp，例如 "11"）
      3. 目前工作目錄下補上 .bmp
    """
    target = str(target or "").strip().strip('"').strip("'")
    if not target:
        return None

    if fd_dir is None:
        fd_dir = get_fd_dir()

    clean = target.replace("\\", "/").split("/")[-1]
    fname = clean if clean.lower().endswith(".bmp") else f"{clean}.bmp"

    candidates = [target]
    for d in list(extra_dirs or ()) + [fd_dir]:
        if d:
            candidates.append(os.path.join(d, fname))
    if not target.lower().endswith(".bmp"):
        candidates.append(f"{target}.bmp")

    for c in candidates:
        if os.path.isfile(c):
            return os.path.abspath(c)
    return None


class Tooltip:
    def __init__(self, widget, text):
        self.widget = widget
        self.text = text
        self.tip = None
        self.widget.bind("<Enter>", self.enter, add="+")
        self.widget.bind("<Leave>", self.leave, add="+")
        self.widget.bind("<ButtonPress>", self.leave, add="+")

    def enter(self, event=None):
        if self.tip or not self.text:
            return
        x = max(10, self.widget.winfo_rootx() + (self.widget.winfo_width() // 2) - 30)
        y = self.widget.winfo_rooty() + self.widget.winfo_height() + 6
        if y + 30 > self.widget.winfo_screenheight():
            y = self.widget.winfo_rooty() - 30
        self.tip = tw = tk.Toplevel(self.widget)
        tw.wm_overrideredirect(True)
        tw.wm_geometry(f"+{x}+{y}")
        tw.attributes("-topmost", True)
        lbl = tk.Label(tw, text=self.text, bg="#1b1f27", fg="#f4f6f8",
                       font=("TkDefaultFont", 8), relief=tk.SOLID, bd=1,
                       highlightbackground="#343b47", highlightthickness=1,
                       padx=6, pady=3)
        lbl.pack()

    def leave(self, event=None):
        if self.tip:
            try:
                self.tip.destroy()
            except Exception:
                pass
            self.tip = None


class FDFullscreenApp:

    def __init__(self, root, initial_target=None, hide_panel=True,
                 auto_play=AUTO_PLAY_DEFAULT, interval_sec=AUTO_PLAY_INTERVAL_SEC):
        self.root = root
        self.auto_play = bool(auto_play)
        self.interval_ms = max(200, int(float(interval_sec) * 1000))
        self._auto_job = None
        self.root.title("FD 圖片全畫面檢視器")
        self.root.attributes("-fullscreen", True)
        self.root.configure(bg="#000000")

        self.fd_dir = get_fd_dir()
        self.pattern_dir = os.path.join(self.fd_dir, PATTERN_SUBDIR)

        self._running = True
        self.server_sock = None
        self.current_bmp_photo = None
        self.current_filename = None

        # 輪播清單：S06 資料夾內所有 BMP（依檔名自然排序）
        self.patterns = scan_pattern_bmps(self.pattern_dir)

        self.root.bind("<Escape>", lambda e: self.on_close())
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)
        self.root.bind("<F11>", self.toggle_fullscreen)
        self.root.bind("<Control_L>", self.toggle_panel)
        self.root.bind("<Control_R>", self.toggle_panel)
        self.root.bind("<Prior>", lambda e: self.step_pattern(-1))
        self.root.bind("<Next>", lambda e: self.step_pattern(1))
        self.root.bind("<Left>", lambda e: self.step_pattern(-1))
        self.root.bind("<Right>", lambda e: self.step_pattern(1))
        self.root.bind("<bracketleft>", lambda e: self.step_pattern(-1))
        self.root.bind("<bracketright>", lambda e: self.step_pattern(1))
        self.root.bind("<space>", self.toggle_auto_play)

        self.image_label = tk.Label(root, bg="#000000")
        self.image_label.place(x=0, y=0, relwidth=1, relheight=1)
        for target in (self.root, self.image_label):
            target.bind("<Button-1>", self.on_bg_click)
            target.bind("<Double-Button-1>", self.on_bg_click)
            target.bind("<Button-3>", self.on_bg_right_click)

        self.is_panel_visible = True
        self.panel_x, self.panel_y = 54, 54
        rows = max(1, (len(self.patterns) + BUTTON_COLS - 1) // BUTTON_COLS)
        self.panel_w, self.panel_h = 500, 220 + rows * 36

        self._build_panel()
        if hide_panel:
            # 啟動時視窗尚未顯示，直接隱藏，保留預設位置（不讀取 winfo_x/y 以免變成 0,0）
            self.control_frame.place_forget()
            self.is_panel_visible = False

        if not initial_target and self.patterns:
            initial_target = self.patterns[0][1]
        if initial_target:
            self.show_bmp(initial_target)
        else:
            self.info_label.config(text=f"{PATTERN_SUBDIR} 資料夾內沒有 BMP")

    def resolve(self, target):
        return resolve_bmp_path(target, self.fd_dir, extra_dirs=(self.pattern_dir,))

    def _button(self, parent, text, command):
        return tk.Button(parent, text=text, command=command, bg="#2b313c", fg=TEXT,
                         activebackground="#424a57", activeforeground=WHITE,
                         relief=tk.FLAT, bd=0, cursor="hand2", takefocus=0,
                         font=("TkDefaultFont", 9, "bold"), padx=7, pady=6)

    def _build_panel(self):
        self.control_frame = tk.Frame(self.root, bg=PANEL,
                                      highlightbackground=BORDER, highlightthickness=1)
        self.control_frame.place(x=self.panel_x, y=self.panel_y,
                                 width=self.panel_w, height=self.panel_h)

        header = tk.Frame(self.control_frame, bg="#20252e", height=52)
        header.pack(fill=tk.X)
        header.pack_propagate(False)
        title = tk.Label(header, text="FD  PATTERN  CONTROL", bg="#20252e", fg=TEXT,
                         font=("TkDefaultFont", 12, "bold"), anchor="w")
        title.pack(side=tk.LEFT, padx=16)

        btn_close = tk.Button(header, text="✕", command=self.on_close,
                              bg="#20252e", fg=MUTED, activebackground="#e81123",
                              activeforeground=WHITE, relief=tk.FLAT, bd=0,
                              cursor="hand2", font=("Segoe UI", 10, "bold"),
                              width=3, height=1)
        btn_close.pack(side=tk.RIGHT, padx=(2, 10), pady=11)
        btn_close.bind("<Enter>", lambda e: btn_close.config(bg="#e81123", fg=WHITE))
        btn_close.bind("<Leave>", lambda e: btn_close.config(bg="#20252e", fg=MUTED))
        Tooltip(btn_close, "關閉 (Esc)")

        btn_hide = tk.Button(header, text="─", command=self.hide_panel,
                             bg="#20252e", fg=MUTED, activebackground="#353c48",
                             activeforeground=WHITE, relief=tk.FLAT, bd=0,
                             cursor="hand2", font=("Segoe UI", 10, "bold"),
                             width=3, height=1)
        btn_hide.pack(side=tk.RIGHT, padx=(0, 2), pady=11)
        btn_hide.bind("<Enter>", lambda e: btn_hide.config(bg="#353c48", fg=WHITE))
        btn_hide.bind("<Leave>", lambda e: btn_hide.config(bg="#20252e", fg=MUTED))
        Tooltip(btn_hide, "隱藏面板 (點擊螢幕任意處或按 Ctrl 重新顯示)")

        hint = tk.Label(header, text="點擊螢幕/Ctrl：顯示面版", bg="#20252e", fg=MUTED,
                        font=("TkDefaultFont", 8))
        hint.pack(side=tk.RIGHT, padx=(0, 10))
        for w in (header, title, hint):
            w.bind("<ButtonPress-1>", self.on_drag_start)
            w.bind("<B1-Motion>", self.on_drag_motion)

        body = tk.Frame(self.control_frame, bg=PANEL, padx=16, pady=14)
        body.pack(fill=tk.BOTH, expand=True)

        self.preview = tk.Frame(body, bg=CARD, height=48,
                                highlightbackground=BORDER, highlightthickness=1)
        self.preview.pack(fill=tk.X, pady=(0, 12))
        self.preview.pack_propagate(False)
        self.preview_text = tk.Label(self.preview, bg=CARD, fg=WHITE,
                                     font=("Consolas", 13, "bold"))
        self.preview_text.pack(expand=True)

        section_row = tk.Frame(body, bg=PANEL)
        section_row.pack(fill=tk.X, pady=(0, 5))
        tk.Label(section_row, text=f"{PATTERN_SUBDIR} Pattern（{len(self.patterns)} 張）",
                 bg=PANEL, fg=MUTED,
                 font=("TkDefaultFont", 9, "bold")).pack(side=tk.LEFT)
        self.auto_status_label = tk.Label(section_row, text="", bg=PANEL, fg=MUTED,
                                          font=("TkDefaultFont", 9, "bold"))
        self.auto_status_label.pack(side=tk.RIGHT)
        grid = tk.Frame(body, bg=PANEL)
        grid.pack(fill=tk.X, pady=(0, 10))

        self.pattern_buttons = {}
        if not self.patterns:
            tk.Label(grid, text=f"找不到 BMP：{self.pattern_dir}", bg=PANEL, fg="#ff6b6b",
                     font=("TkDefaultFont", 9), anchor="w").pack(fill=tk.X)
        else:
            for c in range(BUTTON_COLS):
                grid.columnconfigure(c, weight=1, uniform="pat")
            for i, (label, fname, _) in enumerate(self.patterns):
                b = self._button(grid, label, lambda f=fname: self.show_bmp(f))
                b.grid(row=i // BUTTON_COLS, column=i % BUTTON_COLS,
                       sticky="ew", padx=2, pady=2)
                self.pattern_buttons[fname.lower()] = b

        bottom_row = tk.Frame(body, bg=PANEL)
        bottom_row.pack(fill=tk.X, pady=(4, 0))

        self.info_label = tk.Label(bottom_row, text="", bg=PANEL, fg=MUTED,
                                   font=("Consolas", 9), anchor="w")
        self.info_label.pack(side=tk.LEFT, fill=tk.X, expand=True)

        nav_frame = tk.Frame(bottom_row, bg=PANEL)
        nav_frame.pack(side=tk.RIGHT)
        btn_prev = tk.Button(nav_frame, text="◀", command=lambda: self.step_pattern(-1),
                             bg="#2b313c", fg=TEXT, activebackground="#424a57",
                             activeforeground=WHITE, relief=tk.FLAT, bd=0, takefocus=0,
                             cursor="hand2", font=("TkDefaultFont", 8, "bold"), padx=8, pady=2)
        btn_prev.pack(side=tk.LEFT, padx=(0, 3))
        Tooltip(btn_prev, "上一張 (← / PageUp / [)")

        self.btn_play = tk.Button(nav_frame, text="", command=self.toggle_auto_play,
                                  bg="#2b313c", fg=TEXT, activebackground="#424a57",
                                  activeforeground=WHITE, relief=tk.FLAT, bd=0, takefocus=0,
                                  cursor="hand2", font=("TkDefaultFont", 8, "bold"),
                                  width=4, padx=4, pady=2)
        self.btn_play.pack(side=tk.LEFT, padx=(0, 3))
        Tooltip(self.btn_play, "自動輪播 播放 / 暫停 (空白鍵)")

        btn_next = tk.Button(nav_frame, text="▶", command=lambda: self.step_pattern(1),
                             bg="#2b313c", fg=TEXT, activebackground="#424a57",
                             activeforeground=WHITE, relief=tk.FLAT, bd=0, takefocus=0,
                             cursor="hand2", font=("TkDefaultFont", 8, "bold"), padx=8, pady=2)
        btn_next.pack(side=tk.LEFT)
        Tooltip(btn_next, "下一張 (→ / PageDown / ])")

        self._update_play_ui()

    # ---------- 自動輪播 ----------
    def _cancel_auto(self):
        if self._auto_job is not None:
            try:
                self.root.after_cancel(self._auto_job)
            except Exception:
                pass
            self._auto_job = None

    def _schedule_next(self):
        """每次換圖後重新計時；手動切換也會從新的這張重新算秒數"""
        self._cancel_auto()
        if self.auto_play and self._running and len(self.patterns) > 1:
            self._auto_job = self.root.after(self.interval_ms, self._auto_step)

    def _auto_step(self):
        self._auto_job = None
        self.step_pattern(1)

    def _update_play_ui(self):
        sec = self.interval_ms / 1000
        sec_txt = f"{sec:g}"
        if self.auto_play:
            self.btn_play.config(text="暫停")
            self.auto_status_label.config(text=f"● 自動輪播  每 {sec_txt} 秒", fg="#5fd38d")
        else:
            self.btn_play.config(text="播放")
            self.auto_status_label.config(text="❚❚ 已暫停", fg=MUTED)

    def set_auto_play(self, on):
        self.auto_play = bool(on)
        self._update_play_ui()
        self._schedule_next()

    def toggle_auto_play(self, event=None):
        self.set_auto_play(not self.auto_play)
        return "break"

    def set_interval(self, sec):
        self.interval_ms = max(200, int(float(sec) * 1000))
        self._update_play_ui()
        self._schedule_next()

    def show_external(self, target):
        """外部（命令列 / IPC）指定特定圖片：暫停輪播，停在該圖"""
        self.set_auto_play(False)
        return self.show_bmp(target)

    def on_drag_start(self, event):
        self.drag_start_x, self.drag_start_y = event.x, event.y

    def on_drag_motion(self, event):
        x = self.control_frame.winfo_x() - self.drag_start_x + event.x
        y = self.control_frame.winfo_y() - self.drag_start_y + event.y
        self.panel_x, self.panel_y = x, y
        self.control_frame.place(x=x, y=y)

    def toggle_panel(self, event=None):
        if self.is_panel_visible:
            self.panel_x, self.panel_y = self.control_frame.winfo_x(), self.control_frame.winfo_y()
            self.control_frame.place_forget()
        else:
            self.control_frame.place(x=self.panel_x, y=self.panel_y,
                                     width=self.panel_w, height=self.panel_h)
            self.control_frame.lift()
        self.is_panel_visible = not self.is_panel_visible

    def show_panel(self):
        if not self.is_panel_visible:
            self.toggle_panel()
        self.control_frame.lift()

    def hide_panel(self):
        if self.is_panel_visible:
            self.toggle_panel()

    def on_bg_click(self, event=None):
        if not self.is_panel_visible:
            self.show_panel()
            return "break"

    def on_bg_right_click(self, event=None):
        if event and str(event.widget).startswith(str(self.control_frame)):
            return
        self.toggle_panel()
        return "break"

    def toggle_fullscreen(self, event=None):
        self.root.attributes("-fullscreen", not self.root.attributes("-fullscreen"))

    def step_pattern(self, direction):
        if not self.patterns:
            return
        cur_idx = None
        if self.current_filename:
            for i, (_, fname, _) in enumerate(self.patterns):
                if fname.lower() == self.current_filename.lower():
                    cur_idx = i
                    break
        if cur_idx is None:
            # 目前顯示的圖不在 S06 輪播清單內：往後從第一張開始，往前從最後一張開始
            next_idx = 0 if direction > 0 else len(self.patterns) - 1
        else:
            next_idx = (cur_idx + direction) % len(self.patterns)
        self.show_bmp(self.patterns[next_idx][1])

    def highlight_buttons(self, active_fname):
        active_lower = (active_fname or "").lower()
        for fname_lower, btn in self.pattern_buttons.items():
            if fname_lower == active_lower:
                btn.config(bg=ACCENT, fg=WHITE, relief=tk.SUNKEN)
            else:
                btn.config(bg="#2b313c", fg=TEXT, relief=tk.FLAT)

    def update_preview_banner(self, fname):
        label_name = fname[:-4] if fname.lower().endswith(".bmp") else fname
        preview_bg = CARD
        for lbl, pat_fname, col in self.patterns:
            if pat_fname.lower() == fname.lower():
                label_name = lbl
                preview_bg = col
                break

        # 計算預覽文字對比色
        try:
            h = preview_bg.lstrip("#")
            r, g, b = int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)
            fg = "#111318" if (r * 0.299 + g * 0.587 + b * 0.114) > 150 else WHITE
        except Exception:
            fg = WHITE

        self.preview.configure(bg=preview_bg)
        self.preview_text.configure(bg=preview_bg, fg=fg, text=f"{label_name}  ({fname})")

    def show_bmp(self, target):
        ok = self._show_bmp_impl(target)
        # 不論成功與否都重新計時，載入失敗的圖會在下一輪被跳過
        self._schedule_next()
        return ok

    def _show_bmp_impl(self, target):
        path = self.resolve(target)
        if not path:
            self.info_label.config(text=f"找不到 BMP：{target}")
            return False
        try:
            photo, w, h = load_bmp_as_photoimage(path)
            self.current_bmp_photo = photo
            fname = os.path.basename(path)
            self.current_filename = fname

            self.image_label.configure(image=photo, bg="#000000")
            self.image_label.lift()
            if self.is_panel_visible:
                self.control_frame.lift()

            idx_str = ""
            for i, (_, pf, _) in enumerate(self.patterns):
                if pf.lower() == fname.lower():
                    idx_str = f"    |    {i + 1} / {len(self.patterns)}"
                    break

            self.update_preview_banner(fname)
            self.highlight_buttons(fname)
            self.info_label.config(text=f"BMP  {fname}    {w} × {h}{idx_str}")
            return True
        except Exception as e:
            self.info_label.config(text=f"BMP 載入失敗：{e}")
            return False

    def on_close(self):
        self._running = False
        self._cancel_auto()
        if self.server_sock:
            try:
                self.server_sock.close()
            except Exception:
                pass
        self.root.destroy()

    def start_ipc_server(self, host="127.0.0.1", port=DEFAULT_PORT):
        self.server_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            self.server_sock.bind((host, port))
            self.server_sock.listen(5)
            self.server_sock.settimeout(0.5)
        except Exception as e:
            print(f"[FD_viewer] IPC server bind error: {e}")
            return

        def worker():
            while self._running:
                try:
                    conn, _ = self.server_sock.accept()
                except socket.timeout:
                    continue
                except Exception:
                    break
                try:
                    conn.settimeout(1)
                    data = conn.recv(1024).decode("utf-8", errors="ignore").strip()
                    parts = data.split()
                    cmd = data.upper()
                    if len(parts) >= 2 and parts[0].upper() in ("BMP", "SHOW_BMP"):
                        self.root.after(0, self.show_external, data.split(maxsplit=1)[1].strip())
                    elif cmd in ("NEXT", "PREV"):
                        self.root.after(0, self.step_pattern, 1 if cmd == "NEXT" else -1)
                    elif cmd in ("PLAY", "AUTO_ON", "START"):
                        self.root.after(0, self.set_auto_play, True)
                    elif cmd in ("PAUSE", "STOP", "AUTO_OFF"):
                        self.root.after(0, self.set_auto_play, False)
                    elif cmd in ("TOGGLE", "AUTO"):
                        self.root.after(0, self.toggle_auto_play)
                    elif len(parts) == 2 and parts[0].upper() == "INTERVAL":
                        sec = float(parts[1])
                        self.root.after(0, self.set_interval, sec)
                    elif len(parts) == 1 and self.resolve(parts[0]):
                        self.root.after(0, self.show_external, parts[0])
                    elif cmd == "PANEL_ON":
                        self.root.after(0, self.show_panel)
                    elif data.upper() == "PANEL_OFF":
                        self.root.after(0, self.hide_panel)
                    elif data.upper() == "QUIT":
                        self.root.after(0, self.on_close)
                    else:
                        conn.sendall(b"ERR\n")
                        continue
                    conn.sendall(b"OK\n")
                except Exception:
                    pass
                finally:
                    try:
                        conn.close()
                    except Exception:
                        pass

        threading.Thread(target=worker, daemon=True).start()


def try_send(msg, host="127.0.0.1", port=DEFAULT_PORT):
    try:
        with socket.create_connection((host, port), timeout=0.5) as s:
            s.sendall((msg + "\n").encode("utf-8"))
            return b"OK" in s.recv(1024)
    except Exception:
        return False


if __name__ == "__main__":
    # 命令列參數說明見檔案開頭註解
    argv = sys.argv[1:]
    show_panel_flag = "--show-panel" in argv
    hide_panel = not show_panel_flag
    no_auto = "--no-auto" in argv
    interval_sec = AUTO_PLAY_INTERVAL_SEC
    bmp_target = None

    rest = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("--interval", "-i") and i + 1 < len(argv):
            try:
                interval_sec = float(argv[i + 1])
            except ValueError:
                print(f"[FD_viewer] --interval 需為秒數，忽略：{argv[i + 1]}")
            i += 2
            continue
        if a in ("--bmp", "-bmp", "-B", "-b") and i + 1 < len(argv):
            bmp_target = argv[i + 1]
            i += 2
            continue
        if a in ("--hide-panel", "--show-panel", "--no-auto"):
            i += 1
            continue
        rest.append(a)
        i += 1
    if bmp_target is None and rest and not rest[0].startswith("-"):
        bmp_target = rest[0]

    if bmp_target and try_send(f"BMP {bmp_target}"):
        sys.exit(0)

    # 未指定圖檔：從 S06 第一張開始自動輪播；有指定圖檔：停在該圖
    auto_play = AUTO_PLAY_DEFAULT and not no_auto and not bmp_target

    root = tk.Tk()
    app = FDFullscreenApp(root, initial_target=bmp_target, hide_panel=hide_panel,
                          auto_play=auto_play, interval_sec=interval_sec)
    app.start_ipc_server()
    root.mainloop()