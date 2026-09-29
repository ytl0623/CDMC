import tkinter as tk
import sys
import os
import struct
import socket
import threading

DEFAULT_PORT = 18888

BG = "#111318"
PANEL = "#1b1f27"
CARD = "#242933"
TEXT = "#f4f6f8"
MUTED = "#9ca5b1"
BORDER = "#343b47"
WHITE = "#ffffff"
ACCENT = "#4d9cff"

# FD 標準圖檔順序與對應顏色預覽
FD_PATTERNS = [
    ("W000", "W000.bmp", "#000000"),
    ("W010", "W010.bmp", "#0a0a0a"),
    ("W031", "W031.bmp", "#1f1f1f"),
    ("W063", "W063.bmp", "#3f3f3f"),
    ("W255", "W255.bmp", "#ffffff"),
    ("R255", "R255.bmp", "#ff0000"),
    ("G255", "G255.bmp", "#00ff00"),
    ("B255", "B255.bmp", "#0000ff"),
    ("GrayRamp", "GrayRamp_B0_T255.bmp", "#7f7f7f"),
]

# 相容 gpio.py 與檔名縮寫對應表
PATTERN_ALIAS_MAP = {
    "W0": "W000.bmp",
    "W000": "W000.bmp",
    "W10": "W010.bmp",
    "W010": "W010.bmp",
    "W31": "W031.bmp",
    "W031": "W031.bmp",
    "W63": "W063.bmp",
    "W063": "W063.bmp",
    "W255": "W255.bmp",
    "R255": "R255.bmp",
    "G255": "G255.bmp",
    "B255": "B255.bmp",
    "GRAYRAMP": "GrayRamp_B0_T255.bmp",
    "GRAYRAMP_B0_T255": "GrayRamp_B0_T255.bmp",
}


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


def ensure_fd_bmps(fd_dir):
    """若 fd 資料夾內缺少標準 BMP 圖檔，自動依據 fd.py 邏輯產生"""
    missing = [fname for _, fname, _ in FD_PATTERNS if not os.path.isfile(os.path.join(fd_dir, fname))]
    if not missing:
        return

    w, h = 1036, 660
    row_bytes = w * 3
    pad = (4 - row_bytes % 4) % 4
    img_size = (row_bytes + pad) * h

    def write_bmp(path, rows):
        with open(path, "wb") as f:
            f.write(b"BM")
            f.write(struct.pack("<IHHI", 14 + 40 + img_size, 0, 0, 54))
            f.write(struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, img_size, 2835, 2835, 0, 0))
            for r in rows:
                f.write(r)
                if pad:
                    f.write(b"\x00" * pad)

    def solid(r, g, b):
        return [bytes((b, g, r)) * w] * h

    gen_map = {
        "W000.bmp": lambda: solid(0, 0, 0),
        "W010.bmp": lambda: solid(10, 10, 10),
        "W031.bmp": lambda: solid(31, 31, 31),
        "W063.bmp": lambda: solid(63, 63, 63),
        "W255.bmp": lambda: solid(255, 255, 255),
        "R255.bmp": lambda: solid(255, 0, 0),
        "G255.bmp": lambda: solid(0, 255, 0),
        "B255.bmp": lambda: solid(0, 0, 255),
        "GrayRamp_B0_T255.bmp": lambda: [
            bytes((round(y * 255 / (h - 1)),) * 3) * w for y in range(h)
        ],
    }

    os.makedirs(fd_dir, exist_ok=True)
    for fname in missing:
        if fname in gen_map:
            try:
                write_bmp(os.path.join(fd_dir, fname), gen_map[fname]())
            except Exception:
                pass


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


def resolve_bmp_path(target, fd_dir=None):
    target = str(target).strip().strip('"').strip("'")
    if not target:
        return None

    if fd_dir is None:
        fd_dir = get_fd_dir()

    clean = target.replace("\\", "/").split("/")[-1]
    no_ext = clean[:-4] if clean.lower().endswith(".bmp") else clean
    mapped = PATTERN_ALIAS_MAP.get(no_ext.upper())

    candidates = [target]
    if mapped:
        candidates.append(os.path.join(fd_dir, mapped))
        candidates.append(mapped)
    if not target.lower().endswith(".bmp"):
        candidates.append(f"{target}.bmp")
        candidates.append(os.path.join(fd_dir, f"{clean}.bmp"))
    else:
        candidates.append(os.path.join(fd_dir, clean))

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

    def __init__(self, root, initial_target="W255", hide_panel=False):
        self.root = root
        self.root.title("FD 圖片全畫面檢視器")
        self.root.attributes("-fullscreen", True)
        self.root.configure(bg="#000000")

        self.fd_dir = get_fd_dir()
        ensure_fd_bmps(self.fd_dir)

        self._running = True
        self.server_sock = None
        self.current_bmp_photo = None
        self.current_filename = None

        self.patterns = list(FD_PATTERNS)
        self._scan_extra_bmps()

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

        self.image_label = tk.Label(root, bg="#000000")
        self.image_label.place(x=0, y=0, relwidth=1, relheight=1)
        for target in (self.root, self.image_label):
            target.bind("<Button-1>", self.on_bg_click)
            target.bind("<Double-Button-1>", self.on_bg_click)
            target.bind("<Button-3>", self.on_bg_right_click)

        self.is_panel_visible = True
        self.panel_x, self.panel_y = 54, 54
        self.panel_w, self.panel_h = 500, 325

        self._build_panel()
        if hide_panel:
            self.toggle_panel()

        self.show_bmp(initial_target or "W255")

    def _scan_extra_bmps(self):
        known_files = {fname.lower() for _, fname, _ in self.patterns}
        if os.path.isdir(self.fd_dir):
            for f in sorted(os.listdir(self.fd_dir)):
                if f.lower().endswith(".bmp") and f.lower() not in known_files:
                    label = f[:-4]
                    self.patterns.append((label, f, "#2b313c"))

    def _button(self, parent, text, command):
        return tk.Button(parent, text=text, command=command, bg="#2b313c", fg=TEXT,
                         activebackground="#424a57", activeforeground=WHITE,
                         relief=tk.FLAT, bd=0, cursor="hand2",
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

        tk.Label(body, text="白場 / 灰階 Pattern", bg=PANEL, fg=MUTED,
                 font=("TkDefaultFont", 9, "bold")).pack(anchor="w", pady=(0, 5))
        gray_grid = tk.Frame(body, bg=PANEL)
        gray_grid.pack(fill=tk.X, pady=(0, 10))

        self.pattern_buttons = {}
        gray_items = [p for p in self.patterns if p[0].startswith("W")]
        other_items = [p for p in self.patterns if not p[0].startswith("W")]

        for label, fname, _ in gray_items:
            b = self._button(gray_grid, label, lambda f=fname: self.show_bmp(f))
            b.pack(side=tk.LEFT, expand=True, fill=tk.X, padx=2)
            self.pattern_buttons[fname.lower()] = b

        tk.Label(body, text="色彩 / 漸層 Pattern", bg=PANEL, fg=MUTED,
                 font=("TkDefaultFont", 9, "bold")).pack(anchor="w", pady=(0, 5))
        color_grid = tk.Frame(body, bg=PANEL)
        color_grid.pack(fill=tk.X, pady=(0, 10))

        for label, fname, _ in other_items:
            b = self._button(color_grid, label, lambda f=fname: self.show_bmp(f))
            b.pack(side=tk.LEFT, expand=True, fill=tk.X, padx=2)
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
                             activeforeground=WHITE, relief=tk.FLAT, bd=0,
                             cursor="hand2", font=("TkDefaultFont", 8, "bold"), padx=8, pady=2)
        btn_prev.pack(side=tk.LEFT, padx=(0, 3))
        Tooltip(btn_prev, "上一張 (← / PageUp / [)")

        btn_next = tk.Button(nav_frame, text="▶", command=lambda: self.step_pattern(1),
                             bg="#2b313c", fg=TEXT, activebackground="#424a57",
                             activeforeground=WHITE, relief=tk.FLAT, bd=0,
                             cursor="hand2", font=("TkDefaultFont", 8, "bold"), padx=8, pady=2)
        btn_next.pack(side=tk.LEFT)
        Tooltip(btn_next, "下一張 (→ / PageDown / ])")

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
        cur_idx = 0
        if self.current_filename:
            for i, (_, fname, _) in enumerate(self.patterns):
                if fname.lower() == self.current_filename.lower():
                    cur_idx = i
                    break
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
        path = resolve_bmp_path(target, self.fd_dir)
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
                    if len(parts) >= 2 and parts[0].upper() in ("BMP", "SHOW_BMP"):
                        self.root.after(0, self.show_bmp, data.split(maxsplit=1)[1].strip())
                    elif len(parts) == 1 and resolve_bmp_path(parts[0], self.fd_dir):
                        self.root.after(0, self.show_bmp, parts[0])
                    elif data.upper() == "PANEL_ON":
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
    hide_panel = False
    bmp_target = None

    args = [a for a in sys.argv[1:] if a != "--hide-panel"]
    if "--hide-panel" in sys.argv[1:]:
        hide_panel = True

    if args:
        if args[0] in ("--bmp", "-bmp", "-B", "-b") and len(args) > 1:
            bmp_target = args[1]
        elif not args[0].startswith("-"):
            bmp_target = args[0]

    if bmp_target and try_send(f"BMP {bmp_target}"):
        sys.exit(0)
    if bmp_target and "--show-panel" not in sys.argv[1:]:
        hide_panel = True

    root = tk.Tk()
    app = FDFullscreenApp(root, initial_target=bmp_target or "W255", hide_panel=hide_panel)
    app.start_ipc_server()
    root.mainloop()
