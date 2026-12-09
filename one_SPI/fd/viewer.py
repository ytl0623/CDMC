#!/usr/bin/env python3
# -*- coding: utf-8 -*-
#
#   python viewer.py                  全螢幕檢視圖片（bar 預設關閉，由鍵盤切換；鼠標預設隱藏）
#   python viewer.py --show-cursor    啟動時顯示鼠標 (預設為隱藏)
#   python viewer.py --auto           開啟自動輪播（預設每 1 秒換一張）
#   python viewer.py --interval 5     每 5 秒換一張
#   python viewer.py --level 2        設定啟動亮度為第 2 檔 (1~5)
#   python viewer.py 11               直接顯示 11.bmp
#   python viewer.py --show-panel     啟動時顯示控制面板 (亦支援 --show-bar)
#
#   鍵盤快捷鍵：
#     ← / →          : 切換上一張 / 下一張圖片
#     空白鍵 (Space) : 播放 / 暫停自動輪播
#     Ctrl / Tab / b : 已停用（系統無鍵盤滑鼠，關閉控制面板與 Tab 功能）
#     c              : 切換顯示 / 隱藏鼠標 (預設隱藏)
#     F5             : 換片重啟
#     F11            : 切換全螢幕
#     Esc / q        : 離開
#

import tkinter as tk
import sys
import os
import re
import struct
import socket
import threading
import time
import subprocess
import ctypes

# 確保動態函式庫路徑 (libft4222.so, libftd2xx.so)
_one_spi_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
if _one_spi_dir not in os.environ.get("LD_LIBRARY_PATH", ""):
    os.environ["LD_LIBRARY_PATH"] = f"{_one_spi_dir}:{os.environ.get('LD_LIBRARY_PATH', '')}".rstrip(":")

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
# 自動輪播：bar 預設關閉時由鍵盤左右切換圖片；auto 預設為 False，按空白鍵或 --auto 啟用
AUTO_PLAY_DEFAULT = False
AUTO_PLAY_INTERVAL_SEC = 1.0


# ==============================================================================
# DBV 亮度控制 (每張 Pattern 固定檔位)
#
# 檔位 1~5 設定表：
#   第 1 檔: 0xD6, 0x85 -> 2000 nits (Pattern: 13, 14, 15, 16, 17)
#   第 2 檔: 0xD6, 0x3E -> 800 nits  (Pattern: 1~12, 18, 19, 20, 30)
#   第 3 檔: 0xD6, 0x15 -> 500 nits  (目前無)
#   第 4 檔: 0xD6, 0x09 -> 200 nits  (目前無)
#   第 5 檔: 0xD6, 0x02 -> 100 nits  (Pattern: 21~29)
#
# 寫入方式：
#   write(0xFE, 0x62)
#   write(0x4E, data0)
#   write(0x4F, data1)
#   write(0x28, data0)
#   write(0x29, data1)
# ==============================================================================

DBV_LEVELS = [
    {"level": 1, "data0": 0xD6, "data1": 0x85, "nits": "2000 nits", "desc": "13~17"},
    {"level": 2, "data0": 0xD6, "data1": 0x3E, "nits": "800 nits", "desc": "1~12, 18~20, 30"},
    {"level": 3, "data0": 0xD6, "data1": 0x15, "nits": "500 nits", "desc": ""},
    {"level": 4, "data0": 0xD6, "data1": 0x09, "nits": "200 nits", "desc": ""},
    {"level": 5, "data0": 0xD6, "data1": 0x02, "nits": "100 nits", "desc": "21~29"},
]
LEVEL_COUNT = len(DBV_LEVELS)

# 每一張 Pattern 固定檔位對照表
PATTERN_GEAR_MAP = {
    # 第 1 檔 0xD6, 0x85: 13 14 15 16 17
    13: 1, 14: 1, 15: 1, 16: 1, 17: 1,
    # 第 2 檔 0xD6, 0x3E: 1 2 3 4 5 6 7 8 9 10 11 12 18 19 20 30
    1: 2, 2: 2, 3: 2, 4: 2, 5: 2, 6: 2, 7: 2, 8: 2, 9: 2, 10: 2, 11: 2, 12: 2,
    18: 2, 19: 2, 20: 2, 30: 2,
    # 第 3 檔 0xD6, 0x15: (目前無)
    # 第 4 檔 0xD6, 0x09: (目前無)
    # 第 5 檔 0xD6, 0x02: 21 22 23 24 25 26 27 28 29
    21: 5, 22: 5, 23: 5, 24: 5, 25: 5, 26: 5, 27: 5, 28: 5, 29: 5,
}


def get_pattern_level(target, default=2):
    """依 Pattern 檔名或編號取得其對應的固定檔位 (1~5)"""
    if not target:
        return default
    base = os.path.basename(str(target))
    stem = os.path.splitext(base)[0]
    if stem.isdigit():
        return PATTERN_GEAR_MAP.get(int(stem), default)
    m = re.search(r"(\d+)", stem)
    if m:
        return PATTERN_GEAR_MAP.get(int(m.group(1)), default)
    return default



class FT4222DirectDriver:
    """透過 ctypes 調用 libft4222 與 libftd2xx 直接控制 FT4222 I2C 晶片寫入 DBV 暫存器"""

    def __init__(self, search_dirs=None):
        self.d2xx = None
        self.ft4222 = None
        self.available = False
        self._load_libs(search_dirs or [])

    def _load_libs(self, search_dirs):
        d2xx_names = ["libftd2xx.so", "ftd2xx.dll", "libftd2xx.dylib"]
        ft4222_names = ["libft4222.so", "LibFT4222.dll", "libft4222.dylib"]

        d2xx_lib = None
        ft4222_lib = None

        rtld_mode = getattr(ctypes, "RTLD_GLOBAL", None)
        for d in search_dirs:
            if not d or not os.path.isdir(d):
                continue
            for name in d2xx_names:
                p = os.path.join(d, name)
                if os.path.isfile(p):
                    try:
                        d2xx_lib = ctypes.CDLL(p, mode=rtld_mode) if rtld_mode is not None else ctypes.CDLL(p)
                        break
                    except Exception:
                        pass
            for name in ft4222_names:
                p = os.path.join(d, name)
                if os.path.isfile(p):
                    try:
                        ft4222_lib = ctypes.CDLL(p, mode=rtld_mode) if rtld_mode is not None else ctypes.CDLL(p)
                        break
                    except Exception:
                        pass
            if d2xx_lib and ft4222_lib:
                break

        if not d2xx_lib:
            for name in ["ftd2xx", "libftd2xx.so"]:
                try:
                    d2xx_lib = ctypes.CDLL(name, mode=rtld_mode) if rtld_mode is not None else ctypes.CDLL(name)
                    break
                except Exception:
                    pass

        if not ft4222_lib:
            for name in ["ft4222", "libft4222.so"]:
                try:
                    ft4222_lib = ctypes.CDLL(name, mode=rtld_mode) if rtld_mode is not None else ctypes.CDLL(name)
                    break
                except Exception:
                    pass

        if not d2xx_lib or not ft4222_lib:
            return

        try:
            self.FT_CreateDeviceInfoList = d2xx_lib.FT_CreateDeviceInfoList
            self.FT_CreateDeviceInfoList.argtypes = [ctypes.POINTER(ctypes.c_ulong)]
            self.FT_CreateDeviceInfoList.restype = ctypes.c_ulong

            self.FT_GetDeviceInfoDetail = d2xx_lib.FT_GetDeviceInfoDetail
            self.FT_GetDeviceInfoDetail.argtypes = [
                ctypes.c_ulong, ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_ulong),
                ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_ulong),
                ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)
            ]
            self.FT_GetDeviceInfoDetail.restype = ctypes.c_ulong

            self.FT_OpenEx = d2xx_lib.FT_OpenEx
            self.FT_OpenEx.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_void_p)]
            self.FT_OpenEx.restype = ctypes.c_ulong

            self.FT_Close = d2xx_lib.FT_Close
            self.FT_Close.argtypes = [ctypes.c_void_p]
            self.FT_Close.restype = ctypes.c_ulong

            self.FT4222_I2CMaster_Init = ft4222_lib.FT4222_I2CMaster_Init
            self.FT4222_I2CMaster_Init.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
            self.FT4222_I2CMaster_Init.restype = ctypes.c_int

            self.FT4222_I2CMaster_Reset = ft4222_lib.FT4222_I2CMaster_Reset
            self.FT4222_I2CMaster_Reset.argtypes = [ctypes.c_void_p]
            self.FT4222_I2CMaster_Reset.restype = ctypes.c_int

            self.FT4222_I2CMaster_Write = ft4222_lib.FT4222_I2CMaster_Write
            self.FT4222_I2CMaster_Write.argtypes = [
                ctypes.c_void_p, ctypes.c_uint16, ctypes.POINTER(ctypes.c_uint8),
                ctypes.c_uint16, ctypes.POINTER(ctypes.c_uint16)
            ]
            self.FT4222_I2CMaster_Write.restype = ctypes.c_int

            self.FT4222_UnInitialize = ft4222_lib.FT4222_UnInitialize
            self.FT4222_UnInitialize.argtypes = [ctypes.c_void_p]
            self.FT4222_UnInitialize.restype = ctypes.c_int

            self.available = True
        except Exception as e:
            print(f"[DBV] FT4222 ctypes 綁定異常: {e}", file=sys.stderr)
            self.available = False

    def write_reg(self, handle, reg, val, retries=3):
        buf = (ctypes.c_uint8 * 2)(reg, val)
        xfer = ctypes.c_uint16(0)
        # PANEL_ADDR_7BIT = 0x40
        for _ in range(retries):
            st = self.FT4222_I2CMaster_Write(handle, 0x40, buf, 2, ctypes.byref(xfer))
            if st == 0 and xfer.value == 2:
                return True
            self.FT4222_I2CMaster_Reset(handle)
            time.sleep(0.001)
        return False

    def apply_level(self, data0, data1):
        if not self.available:
            return 0
        num_devs = ctypes.c_ulong(0)
        if self.FT_CreateDeviceInfoList(ctypes.byref(num_devs)) != 0 or num_devs.value == 0:
            return 0

        success_count = 0
        for i in range(num_devs.value):
            flags = ctypes.c_ulong(0)
            dev_type = ctypes.c_ulong(0)
            dev_id = ctypes.c_ulong(0)
            loc_id = ctypes.c_ulong(0)
            serial = ctypes.create_string_buffer(64)
            desc = ctypes.create_string_buffer(64)
            dummy_h = ctypes.c_void_p(0)

            st = self.FT_GetDeviceInfoDetail(
                i, ctypes.byref(flags), ctypes.byref(dev_type),
                ctypes.byref(dev_id), ctypes.byref(loc_id),
                serial, desc, ctypes.byref(dummy_h)
            )
            if st != 0:
                continue

            desc_str = desc.value.decode("utf-8", errors="ignore")
            if "FT4222" not in desc_str:
                continue

            # 只要 Interface A (locId & 0xF == 1 或 desc 包含 "FT4222 A")
            if ("FT4222 A" not in desc_str) and ((loc_id.value & 0xF) != 1):
                continue

            h = ctypes.c_void_p(0)
            if self.FT_OpenEx(ctypes.c_void_p(loc_id.value), 4, ctypes.byref(h)) != 0 or not h:
                continue

            try:
                if self.FT4222_I2CMaster_Init(h, 400) != 0:
                    continue
                self.FT4222_I2CMaster_Reset(h)
                time.sleep(0.01)

                ok = True
                for reg, val in [(0xFE, 0x62), (0x4E, data0), (0x4F, data1), (0x28, data0), (0x29, data1)]:
                    if not self.write_reg(h, reg, val):
                        ok = False
                        break
                    time.sleep(0.0002)

                if ok:
                    success_count += 1
            finally:
                self.FT4222_UnInitialize(h)
                self.FT_Close(h)

        return success_count


class DBVController:
    """亮度控制管理器，整合 Direct Driver 與 dbv 執行檔"""

    def __init__(self, one_spi_dir=None):
        self.one_spi_dir = one_spi_dir or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        search_dirs = [
            self.one_spi_dir,
            "/home/auo/Desktop/CDMC/one_SPI",
            os.path.abspath(os.path.join(os.path.dirname(__file__), "..")),
        ]
        self.driver = FT4222DirectDriver(search_dirs)

    def apply_level(self, level):
        if level < 1:
            level = 1
        elif level > LEVEL_COUNT:
            level = LEVEL_COUNT

        entry = DBV_LEVELS[level - 1]
        data0, data1 = entry["data0"], entry["data1"]
        desc = f"  {entry['desc']}" if entry["desc"] else ""

        # 1. 優先嘗試 ctypes Direct FT4222
        if self.driver.available:
            try:
                cnt = self.driver.apply_level(data0, data1)
                if cnt > 0:
                    print(f"[DBV] Direct FT4222 套用成功: 第 {level} 檔 -> 2862h=0x{data0:02X}, 2962h=0x{data1:02X}{desc} [{cnt} 片]")
                    return True
            except Exception as e:
                print(f"[DBV] Direct FT4222 異常: {e}", file=sys.stderr)

        # 2. 嘗試呼叫 dbv 執行檔 (設定 cwd 與 LD_LIBRARY_PATH)
        sub_env = dict(os.environ)
        sub_env["LD_LIBRARY_PATH"] = f"{self.one_spi_dir}:{sub_env.get('LD_LIBRARY_PATH', '')}".rstrip(":")
        dbv_candidates = [
            os.path.join(self.one_spi_dir, "dbv"),
            "/home/auo/Desktop/CDMC/one_SPI/dbv",
            "dbv",
        ]
        for dbv_path in dbv_candidates:
            if os.path.isfile(dbv_path) and os.access(dbv_path, os.X_OK):
                try:
                    res = subprocess.run([dbv_path, "--set", str(level)],
                                         cwd=self.one_spi_dir, env=sub_env,
                                         capture_output=True, text=True, timeout=3.0)
                    if res.returncode == 0:
                        print(f"[DBV] 執行檔套用成功: {res.stdout.strip()}", flush=True)
                        return True
                    else:
                        err_out = (res.stderr or res.stdout or "").strip()
                        print(f"[DBV] 執行檔返回碼 {res.returncode}: {err_out}", file=sys.stderr, flush=True)
                except Exception as e:
                    print(f"[DBV] 呼叫執行檔異常: {e}", file=sys.stderr, flush=True)

                try:
                    res = subprocess.run(["sudo", "-n", dbv_path, "--set", str(level)],
                                         cwd=self.one_spi_dir, env=sub_env,
                                         capture_output=True, text=True, timeout=3.0)
                    if res.returncode == 0:
                        print(f"[DBV] sudo 執行檔套用成功: {res.stdout.strip()}", flush=True)
                        return True
                except Exception:
                    pass

        # 3. 模擬 / 無硬體連接時記錄輸出
        print(f"[DBV 警告] 硬體無法套用亮度(Direct/dbv 皆失敗)，僅記錄: 第 {level} 檔 -> 2862h=0x{data0:02X}, 2962h=0x{data1:02X}{desc}", file=sys.stderr, flush=True)
        return False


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
                 auto_play=AUTO_PLAY_DEFAULT, interval_sec=AUTO_PLAY_INTERVAL_SEC,
                 initial_level=1, invert_brightness=False, hide_cursor=True):
        self.root = root
        self.hide_cursor = bool(hide_cursor)
        self.cursor_visible = not self.hide_cursor
        self.auto_play = bool(auto_play)
        self.interval_ms = max(200, int(float(interval_sec) * 1000))
        self._auto_job = None
        self.root.title("FD 圖片全畫面檢視器")
        self.root.attributes("-fullscreen", True)
        self.root.configure(bg="#000000")
        self.root.lift()
        self.root.focus_force()
        for delay in (50, 200, 500, 1000, 2000):
            self.root.after(delay, self._ensure_focus)

        self.fd_dir = get_fd_dir()
        self.pattern_dir = os.path.join(self.fd_dir, PATTERN_SUBDIR)
        self.one_spi_dir = os.path.abspath(os.path.join(self.fd_dir, ".."))

        self._running = True
        self._is_reloading = False
        self._reload_reset_job = None
        self.server_sock = None
        self.current_bmp_photo = None
        self.current_filename = None

        # 亮度控制狀態 (依 Pattern 固定 1 ~ 4 檔)
        self.brightness_level = max(1, min(LEVEL_COUNT, int(initial_level)))
        self.invert_brightness = bool(invert_brightness)
        self.dbv = DBVController(one_spi_dir=self.one_spi_dir)

        # 非同步 DBV 寫入背景線程
        self._dbv_lock = threading.Lock()
        self._pending_dbv_level = None
        self._last_hardware_level = None
        self._force_dbv = False
        self._dbv_event = threading.Event()
        self._dbv_thread = threading.Thread(target=self._dbv_worker, daemon=True)
        self._dbv_thread.start()

        # 輪播清單：S06 資料夾內所有 BMP（依檔名自然排序）
        self.patterns = scan_pattern_bmps(self.pattern_dir)

        # 快捷鍵綁定
        self.root.bind("<Escape>", lambda e: self.on_close())
        self.root.bind("<q>", lambda e: self.on_close())
        self.root.bind("<Q>", lambda e: self.on_close())
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)
        self.root.bind("<F11>", self.toggle_fullscreen)
        self.root.bind("<F5>", lambda e: self.trigger_reload_pipeline())
        self.root.bind("<r>", lambda e: self.trigger_reload_pipeline())
        self.root.bind("<R>", lambda e: self.trigger_reload_pipeline())

        # 控制列 (bar / 面板) 與 Tab 功能已停用（系統不接滑鼠與鍵盤）
        self.root.bind("<Control_L>", lambda e: "break")
        self.root.bind("<Control_R>", lambda e: "break")
        self.root.bind("<b>", lambda e: "break")
        self.root.bind("<B>", lambda e: "break")
        self.root.bind("<Tab>", lambda e: "break")
        self.root.bind("<ISO_Left_Tab>", lambda e: "break")

        # 鍵盤切換鼠標顯示 / 隱藏 (c / C)
        self.root.bind("<c>", self.toggle_cursor)
        self.root.bind("<C>", self.toggle_cursor)

        # 鍵盤左右切換圖片 (僅保留左右方向鍵 ← / → 切換 Pattern)
        self.root.bind("<Left>", lambda e: self.step_pattern(-1))
        self.root.bind("<Right>", lambda e: self.step_pattern(1))

        # 上下方向鍵不切換亮度，予以屏蔽 (避免焦點切換)
        self.root.bind("<Up>", lambda e: "break")
        self.root.bind("<Down>", lambda e: "break")

        self.root.bind("<space>", self.toggle_auto_play)

        self.image_label = tk.Label(root, bg="#000000")
        self.image_label.place(x=0, y=0, relwidth=1, relheight=1)
        # 系統不接滑鼠與鍵盤，停用滑鼠點擊喚出控制面板
        for target in (self.root, self.image_label):
            target.bind("<Button-1>", lambda e: "break")
            target.bind("<Double-Button-1>", lambda e: "break")
            target.bind("<Button-3>", lambda e: "break")

        # 換片重啟瞬間切黑用的全螢幕遮罩
        self.blackout_frame = tk.Frame(self.root, bg="#000000", cursor="none")

        # 螢幕 OSD 浮動提示標籤（bar 關閉時提供即時視覺回饋）
        self.osd_label = tk.Label(
            self.root,
            text="",
            bg="#11151c",
            fg="#5fd38d",
            font=("Consolas", 14, "bold"),
            relief=tk.SOLID,
            bd=1,
            highlightbackground="#4d9cff",
            highlightthickness=1,
            padx=16,
            pady=8,
        )
        self._osd_job = None

        self.is_panel_visible = True
        self.panel_x, self.panel_y = 54, 54
        rows = max(1, (len(self.patterns) + BUTTON_COLS - 1) // BUTTON_COLS)
        self.panel_w, self.panel_h = 520, 280 + rows * 36

        self._build_panel()
        # 強制關閉控制面板 (Tab / bar 功能已停用)
        self.control_frame.place_forget()
        self.is_panel_visible = False
        if self.hide_cursor:
            self.set_cursor_visible(False)

        if not initial_target and self.patterns:
            initial_target = self.patterns[0][1]

        # 依初始圖片設定並套用對應的固定檔位
        init_level = get_pattern_level(initial_target) if initial_target else self.brightness_level
        self.set_brightness_level(init_level, user_triggered=False, force=True)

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
        Tooltip(btn_hide, "隱藏面板 (點擊螢幕任意處或按 Ctrl / b 重新顯示)")

        hint = tk.Label(header, text="點擊螢幕/Ctrl/b：顯示面板", bg="#20252e", fg=MUTED,
                        font=("TkDefaultFont", 8))
        hint.pack(side=tk.RIGHT, padx=(0, 10))
        for w in (header, title, hint):
            w.bind("<ButtonPress-1>", self.on_drag_start)
            w.bind("<B1-Motion>", self.on_drag_motion)

        body = tk.Frame(self.control_frame, bg=PANEL, padx=16, pady=14)
        body.pack(fill=tk.BOTH, expand=True)

        self.preview = tk.Frame(body, bg=CARD, height=44,
                                highlightbackground=BORDER, highlightthickness=1)
        self.preview.pack(fill=tk.X, pady=(0, 10))
        self.preview.pack_propagate(False)
        self.preview_text = tk.Label(self.preview, bg=CARD, fg=WHITE,
                                     font=("Consolas", 12, "bold"))
        self.preview_text.pack(expand=True)

        # ----- DBV 亮度檔位 (依 Pattern 固定檔位) -----
        dbv_section = tk.Frame(body, bg=PANEL)
        dbv_section.pack(fill=tk.X, pady=(0, 4))
        tk.Label(dbv_section, text="DBV 亮度檔位 (依 Pattern 固定檔位)",
                 bg=PANEL, fg=MUTED,
                 font=("TkDefaultFont", 9, "bold")).pack(side=tk.LEFT)
        self.dbv_status_label = tk.Label(dbv_section, text="", bg=PANEL, fg="#5fd38d",
                                         font=("Consolas", 9, "bold"))
        self.dbv_status_label.pack(side=tk.RIGHT)

        dbv_grid = tk.Frame(body, bg=PANEL)
        dbv_grid.pack(fill=tk.X, pady=(0, 10))
        for c in range(LEVEL_COUNT):
            dbv_grid.columnconfigure(c, weight=1, uniform="dbv")

        self.dbv_buttons = {}
        for entry in DBV_LEVELS:
            lv = entry["level"]
            nits_val = entry.get("nits")
            lbl = f"{nits_val}" if nits_val else f"第 {lv} 檔"
            b = self._button(dbv_grid, lbl, lambda l=lv: self.set_brightness_level(l, user_triggered=True, force=True))
            b.grid(row=0, column=lv - 1, sticky="ew", padx=2, pady=2)
            desc_str = f"Pattern: {entry['desc']}" if entry.get("desc") else "無 Pattern"
            title_str = f"第 {lv} 檔 ({nits_val})" if nits_val else f"第 {lv} 檔"
            Tooltip(b, f"{title_str}: 0x{entry['data0']:02X}, 0x{entry['data1']:02X}\n{desc_str}")
            self.dbv_buttons[lv] = b

        # ----- 圖片清單 -----
        section_row = tk.Frame(body, bg=PANEL)
        section_row.pack(fill=tk.X, pady=(0, 5))
        tk.Label(section_row, text=f"{PATTERN_SUBDIR} Pattern（{len(self.patterns)} 張，← / → 切換）",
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
                pat_lv = get_pattern_level(fname)
                pat_entry = DBV_LEVELS[pat_lv - 1]
                pat_nits = pat_entry.get("nits")
                pat_bright_str = f"{pat_nits}" if pat_nits else f"第 {pat_lv} 檔"
                Tooltip(b, f"Pattern {label} ({fname})\n亮度：{pat_bright_str} (0x{pat_entry['data0']:02X}, 0x{pat_entry['data1']:02X})")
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
        Tooltip(btn_prev, "上一張 (←)")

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
        Tooltip(btn_next, "下一張 (→)")

        self._update_play_ui()

    # ---------- OSD 浮動提示 ----------
    def show_osd(self, text, duration_ms=1500, fg="#5fd38d"):
        if self._is_reloading:
            return
        if self._osd_job:
            try:
                self.root.after_cancel(self._osd_job)
            except Exception:
                pass
            self._osd_job = None
        self.osd_label.config(text=text, fg=fg)
        self.osd_label.place(relx=0.5, rely=0.08, anchor=tk.CENTER)
        self.osd_label.lift()
        self._osd_job = self.root.after(duration_ms, self._hide_osd)

    def _hide_osd(self):
        self._osd_job = None
        self.osd_label.place_forget()

    def _ensure_focus(self):
        """確保 X11 視窗擁有鍵盤焦點"""
        if self._running:
            try:
                self.root.lift()
                self.root.focus_force()
            except Exception:
                pass

    def _reset_reloading_state(self):
        """逾時防呆：若服務重啟失敗未重啟 fd.service，解除鎖定避免永遠卡在黑畫面"""
        self._reload_reset_job = None
        self._is_reloading = False
        self.blackout_frame.place_forget()

    def trigger_reload_pipeline(self):
        """觸發換片重啟流程：瞬間切全黑畫面，再依序重新執行 init.service -> auto_pipeline.service -> fd.service"""
        if self._is_reloading:
            return
        self._is_reloading = True

        # 1. 停止自動輪播、OSD 計時器與待執行的 DBV 寫入，避免重啟期間畫面跳回或搶佔 FT4222
        self._cancel_auto()
        with self._dbv_lock:
            self._pending_dbv_level = None
            self._force_dbv = False
            self._dbv_event.clear()
        if self._osd_job:
            try:
                self.root.after_cancel(self._osd_job)
            except Exception:
                pass
            self._osd_job = None

        # 2. 隱藏 OSD、控制面板、游標，並清除目前 Pattern
        self.osd_label.place_forget()
        if self.is_panel_visible:
            self.control_frame.place_forget()
            self.is_panel_visible = False
        self.set_cursor_visible(False)
        cur_fname = (self.current_filename or "").lower()
        self.image_label.configure(image="", bg="#000000")
        self.current_bmp_photo = None

        # 3. 瞬間切全黑畫面並強制刷新 X11 (若原本正好停在純黑圖 6/17/25.bmp，短閃暗灰 80ms 再轉純黑)
        if cur_fname in ("6.bmp", "17.bmp", "25.bmp"):
            self.blackout_frame.configure(bg="#404040")
            self.blackout_frame.place(x=0, y=0, relwidth=1, relheight=1)
            self.blackout_frame.lift()
            self.root.update()
            time.sleep(0.08)

        self.blackout_frame.configure(bg="#000000")
        self.blackout_frame.place(x=0, y=0, relwidth=1, relheight=1)
        self.blackout_frame.lift()
        self.root.update()

        # 防呆：與 gpio.py 的 15 秒等待逾時對齊
        if self._reload_reset_job:
            try:
                self.root.after_cancel(self._reload_reset_job)
            except Exception:
                pass
        self._reload_reset_job = self.root.after(15000, self._reset_reloading_state)

        reload_cmd = (
            "systemctl restart init.service && "
            "systemctl restart auto_pipeline.service && "
            "systemctl restart fd.service"
        )

        def worker():
            # 預留 50ms (120Hz 約 6 幀)，確保 X11_GPU_cal_DP_module 已將全黑幀刷滿 DRM buffer
            time.sleep(0.05)
            print("[Viewer] 換片重啟流程觸發...", flush=True)
            is_root = getattr(os, "geteuid", lambda: 1)() == 0
            run_cmd = ["systemd-run", "--collect", "/bin/bash", "-c", reload_cmd]
            if not is_root:
                run_cmd.insert(0, "sudo")

            try:
                res = subprocess.run(run_cmd, capture_output=True, text=True)
                if res.returncode != 0:
                    print(f"[Viewer] systemd-run 回傳非 0 ({res.stderr.strip()})，嘗試直接以 bash 執行...", flush=True)
                    direct_cmd = ["/bin/bash", "-c", reload_cmd]
                    if not is_root:
                        direct_cmd.insert(0, "sudo")
                    subprocess.run(direct_cmd)
            except Exception as e:
                print(f"[Viewer] 換片重啟例外: {e}", flush=True)

        threading.Thread(target=worker, daemon=True).start()

    # ---------- 亮度檔位控制 (每張 Pattern 固定檔位) ----------
    def _dbv_worker(self):
        while self._running:
            self._dbv_event.wait(timeout=0.2)
            if not self._running:
                break
            with self._dbv_lock:
                target = self._pending_dbv_level
                force = self._force_dbv
                self._pending_dbv_level = None
                self._force_dbv = False
                self._dbv_event.clear()
            if target is not None and not self._is_reloading:
                if force or (target != self._last_hardware_level):
                    if self.dbv.apply_level(target):
                        self._last_hardware_level = target

    def set_brightness_level(self, level, user_triggered=False, force=False):
        if self._is_reloading:
            return "break"
        level = max(1, min(LEVEL_COUNT, int(level)))
        self.brightness_level = level
        self.highlight_dbv_buttons(level)

        entry = DBV_LEVELS[level - 1]
        desc_txt = f"  ({entry['desc']})" if entry.get("desc") else ""
        icon = "🔆" if level <= 2 else "🔅"
        nits_val = entry.get("nits")
        if user_triggered:
            fname = getattr(self, "current_filename", None)
            if fname and nits_val:
                msg = f"{fname} | {nits_val}"
            elif nits_val:
                msg = f"{nits_val}"
            else:
                msg = f"第 {level} 檔"
            self.show_osd(msg, duration_ms=1500, fg="#ffffff")

        # 排入非同步硬體寫入佇列 (若硬體已在該檔位且非強制則略過重複寫入)
        with self._dbv_lock:
            if force:
                self._force_dbv = True
            if force or (self._last_hardware_level != level):
                self._pending_dbv_level = level
                self._dbv_event.set()

        return "break"

    def adjust_brightness(self, step):
        """
        step > 0: 變亮 (往第 1 檔最亮方向調整)
        step < 0: 變暗 (往第 4 檔最暗方向調整)
        若啟用 invert_brightness: 反轉方向
        """
        if self.invert_brightness:
            step = -step
        if step > 0:
            target = max(1, self.brightness_level - 1)
        else:
            target = min(LEVEL_COUNT, self.brightness_level + 1)
        return self.set_brightness_level(target, user_triggered=True, force=True)

    def highlight_dbv_buttons(self, active_level):
        for lv, btn in self.dbv_buttons.items():
            if lv == active_level:
                btn.config(bg=ACCENT, fg=WHITE, relief=tk.SUNKEN)
            else:
                btn.config(bg="#2b313c", fg=TEXT, relief=tk.FLAT)

        entry = DBV_LEVELS[active_level - 1]
        desc_str = f" [{entry['desc']}]" if entry.get("desc") else ""
        nits_str = f"{entry['nits']} (第 {active_level} 檔)" if entry.get("nits") else f"第 {active_level} 檔"
        self.dbv_status_label.config(
            text=f"{nits_str} (0x{entry['data0']:02X}, 0x{entry['data1']:02X}){desc_str}"
        )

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
        if self._is_reloading:
            return
        self.auto_play = bool(on)
        self._update_play_ui()
        self._schedule_next()
        status_txt = f"▶ 開始自動輪播 ({self.interval_ms/1000:g} 秒/張)" if self.auto_play else "❚❚ 已暫停自動輪播"
        self.show_osd(status_txt, duration_ms=1200, fg="#5fd38d" if self.auto_play else MUTED)

    def toggle_auto_play(self, event=None):
        if self._is_reloading:
            return "break"
        self.set_auto_play(not self.auto_play)
        return "break"

    def set_interval(self, sec):
        self.interval_ms = max(200, int(float(sec) * 1000))
        self._update_play_ui()
        self._schedule_next()

    def show_external(self, target):
        """外部（命令列 / IPC）指定特定圖片：暫停輪播，停在該圖"""
        if self._is_reloading:
            return False
        self.set_auto_play(False)
        ok = self.show_bmp(target)
        if ok and self.current_filename:
            lv = get_pattern_level(self.current_filename)
            e = DBV_LEVELS[lv - 1]
            nits_str = e.get("nits", "")
            osd_text = f"{self.current_filename} | {nits_str}" if nits_str else self.current_filename
            self.show_osd(osd_text, duration_ms=1200, fg="#ffffff")
        return ok

    def on_drag_start(self, event):
        self.drag_start_x, self.drag_start_y = event.x, event.y

    def on_drag_motion(self, event):
        x = self.control_frame.winfo_x() - self.drag_start_x + event.x
        y = self.control_frame.winfo_y() - self.drag_start_y + event.y
        self.panel_x, self.panel_y = x, y
        self.control_frame.place(x=x, y=y)

    def set_cursor_visible(self, visible):
        self.cursor_visible = bool(visible)
        cur = "" if self.cursor_visible else "none"
        for target in (self.root, self.image_label):
            try:
                target.config(cursor=cur)
            except Exception:
                pass

    def toggle_cursor(self, event=None):
        self.set_cursor_visible(not self.cursor_visible)
        status = "顯示" if self.cursor_visible else "隱藏"
        self.show_osd(f"鼠標：{status}", duration_ms=1200)
        return "break"

    def toggle_panel(self, event=None):
        """控制面板 (Tab / bar) 已停用"""
        self.control_frame.place_forget()
        self.is_panel_visible = False
        if self.hide_cursor:
            self.set_cursor_visible(False)
        return "break"

    def show_panel(self):
        """控制面板 (Tab / bar) 已停用"""
        self.control_frame.place_forget()
        self.is_panel_visible = False
        if self.hide_cursor:
            self.set_cursor_visible(False)

    def hide_panel(self):
        self.control_frame.place_forget()
        self.is_panel_visible = False
        if self.hide_cursor:
            self.set_cursor_visible(False)

    def on_bg_click(self, event=None):
        return "break"

    def on_bg_right_click(self, event=None):
        return "break"

    def toggle_fullscreen(self, event=None):
        self.root.attributes("-fullscreen", not self.root.attributes("-fullscreen"))
        return "break"

    def step_pattern(self, direction):
        if self._is_reloading or not self.patterns:
            return "break"
        cur_idx = None
        if self.current_filename:
            for i, (_, fname, _) in enumerate(self.patterns):
                if fname.lower() == self.current_filename.lower():
                    cur_idx = i
                    break
        if cur_idx is None:
            next_idx = 0 if direction > 0 else len(self.patterns) - 1
        else:
            next_idx = (cur_idx + direction) % len(self.patterns)
        fname = self.patterns[next_idx][1]
        self.show_bmp(fname)
        level = get_pattern_level(fname)
        entry = DBV_LEVELS[level - 1]
        nits_str = entry.get("nits", "")
        osd_text = f"{fname} | {nits_str}" if nits_str else fname
        self.show_osd(osd_text, duration_ms=1200, fg="#ffffff")
        return "break"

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
        if self._is_reloading:
            return False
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

            # 自動套用該 Pattern 的固定亮度檔位
            pat_level = get_pattern_level(fname)
            self.set_brightness_level(pat_level, user_triggered=False)

            entry = DBV_LEVELS[pat_level - 1]
            nits_txt = f"    |    {entry['nits']}" if entry.get("nits") else f"    |    第 {pat_level} 檔"
            self.info_label.config(
                text=f"BMP  {fname}    {w} × {h}{idx_str}{nits_txt}"
            )
            return True
        except Exception as e:
            self.info_label.config(text=f"BMP 載入失敗：{e}")
            return False

    def on_close(self):
        self._running = False
        self._cancel_auto()
        if self._reload_reset_job:
            try:
                self.root.after_cancel(self._reload_reset_job)
            except Exception:
                pass
            self._reload_reset_job = None
        with self._dbv_lock:
            self._dbv_event.set()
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
                    cmd = parts[0].upper() if parts else ""

                    if len(parts) >= 2 and cmd in ("BMP", "SHOW_BMP"):
                        self.root.after(0, self.show_external, data.split(maxsplit=1)[1].strip())
                    elif cmd in ("NEXT", "PREV"):
                        self.root.after(0, self.step_pattern, 1 if cmd == "NEXT" else -1)
                    elif cmd in ("RELOAD", "RELOAD_PIPELINE", "RESTART_ALL"):
                        self.root.after(0, self.trigger_reload_pipeline)
                    elif cmd in ("PLAY", "AUTO_ON", "START"):
                        self.root.after(0, self.set_auto_play, True)
                    elif cmd in ("PAUSE", "STOP", "AUTO_OFF"):
                        self.root.after(0, self.set_auto_play, False)
                    elif cmd in ("TOGGLE", "AUTO"):
                        self.root.after(0, self.toggle_auto_play)
                    elif len(parts) == 2 and cmd == "INTERVAL":
                        sec = float(parts[1])
                        self.root.after(0, self.set_interval, sec)
                    elif len(parts) >= 2 and cmd in ("DBV", "BRIGHTNESS", "LEVEL"):
                        sub = parts[1].upper()
                        if sub == "UP":
                            self.root.after(0, self.adjust_brightness, 1)
                        elif sub == "DOWN":
                            self.root.after(0, self.adjust_brightness, -1)
                        else:
                            try:
                                lv = int(parts[1])
                                self.root.after(0, self.set_brightness_level, lv)
                            except ValueError:
                                conn.sendall(b"ERR\n")
                                continue
                    elif cmd in ("DBV_UP", "BRIGHT_UP"):
                        self.root.after(0, self.adjust_brightness, 1)
                    elif cmd in ("DBV_DOWN", "BRIGHT_DOWN"):
                        self.root.after(0, self.adjust_brightness, -1)
                    elif cmd in ("PANEL_ON", "BAR_ON", "SHOW_BAR"):
                        self.root.after(0, self.show_panel)
                    elif cmd in ("PANEL_OFF", "BAR_OFF", "HIDE_BAR"):
                        self.root.after(0, self.hide_panel)
                    elif cmd in ("PANEL_TOGGLE", "BAR_TOGGLE", "TOGGLE_BAR"):
                        self.root.after(0, self.toggle_panel)
                    elif cmd in ("CURSOR_ON", "CURSOR_SHOW", "SHOW_CURSOR"):
                        self.root.after(0, self.set_cursor_visible, True)
                    elif cmd in ("CURSOR_OFF", "CURSOR_HIDE", "HIDE_CURSOR"):
                        self.root.after(0, self.set_cursor_visible, False)
                    elif cmd in ("CURSOR_TOGGLE", "TOGGLE_CURSOR"):
                        self.root.after(0, self.toggle_cursor)
                    elif len(parts) == 1 and self.resolve(parts[0]):
                        self.root.after(0, self.show_external, parts[0])
                    elif cmd == "QUIT":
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


def ensure_display_env():
    """在 Linux/X11 環境下，若未設定 $DISPLAY，嘗試自動探測本機 X display 與 Xauthority"""
    if sys.platform.startswith("win"):
        return
    if not os.environ.get("DISPLAY"):
        found_disp = None
        x11_dir = "/tmp/.X11-unix"
        if os.path.isdir(x11_dir):
            try:
                for f in sorted(os.listdir(x11_dir)):
                    if f.startswith("X") and f[1:].isdigit():
                        found_disp = f":{f[1:]}"
                        break
            except Exception:
                pass
        os.environ["DISPLAY"] = found_disp if found_disp else ":0"

    if not os.environ.get("XAUTHORITY"):
        candidates = [
            os.path.expanduser("~/.Xauthority"),
            "/home/auo/.Xauthority",
            "/root/.Xauthority",
        ]
        if os.path.isdir("/run/user"):
            try:
                for uid in sorted(os.listdir("/run/user")):
                    candidates.append(f"/run/user/{uid}/.Xauthority")
            except Exception:
                pass
        for cand in candidates:
            try:
                if os.path.isfile(cand) and os.access(cand, os.R_OK):
                    os.environ["XAUTHORITY"] = cand
                    break
            except Exception:
                pass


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
    show_panel_flag = any(a in argv for a in ("--show-panel", "--show-bar", "--bar"))
    hide_panel_flag = any(a in argv for a in ("--hide-panel", "--hide-bar"))
    hide_panel = not show_panel_flag  # bar 預設關閉
    auto_flag = any(a in argv for a in ("--auto", "--play"))
    no_auto_flag = "--no-auto" in argv
    auto_play = auto_flag and not no_auto_flag
    interval_sec = AUTO_PLAY_INTERVAL_SEC
    initial_level = 1
    level_specified = None
    up_flag = any(a in argv for a in ("--up", "-u"))
    down_flag = any(a in argv for a in ("--down", "-d"))
    invert_brightness = any(a in argv for a in ("--invert", "--invert-brightness"))
    hide_cursor = not any(a in argv for a in ("--show-cursor", "--cursor"))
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
        if a in ("--level", "-l", "--dbv", "--set") and i + 1 < len(argv):
            try:
                level_specified = int(argv[i + 1])
                initial_level = level_specified
            except ValueError:
                print(f"[FD_viewer] --level 需為 1~5，忽略：{argv[i + 1]}")
            i += 2
            continue
        if a in ("--bmp", "-bmp", "-B", "-b") and i + 1 < len(argv):
            bmp_target = argv[i + 1]
            i += 2
            continue
        if a in ("--hide-panel", "--show-panel", "--show-bar", "--hide-bar", "--bar",
                 "--no-auto", "--auto", "--play", "--invert", "--invert-brightness",
                 "--show-cursor", "--hide-cursor", "--cursor", "--no-cursor",
                 "--up", "-u", "--down", "-d"):
            i += 1
            continue
        rest.append(a)
        i += 1

    if bmp_target is None and rest and not rest[0].startswith("-"):
        bmp_target = rest[0]

    # IPC 轉發：若已有執行中的 viewer.py (如 fd.service)，直接將指令轉發給該實例並離開
    ipc_cmds = []
    if level_specified is not None:
        ipc_cmds.append(f"LEVEL {level_specified}")
    if up_flag:
        ipc_cmds.append("DBV_UP")
    if down_flag:
        ipc_cmds.append("DBV_DOWN")
    if bmp_target:
        ipc_cmds.append(f"BMP {bmp_target}")
    if show_panel_flag:
        ipc_cmds.append("PANEL_ON")
    elif hide_panel_flag:
        ipc_cmds.append("PANEL_OFF")
    if auto_flag:
        ipc_cmds.append("START")
    elif no_auto_flag:
        ipc_cmds.append("STOP")

    if ipc_cmds:
        all_ok = True
        for cmd in ipc_cmds:
            if not try_send(cmd):
                all_ok = False
                break
        if all_ok:
            print(f"[FD_viewer] 指令已成功轉發至運行中的 viewer (Port {DEFAULT_PORT}): {' | '.join(ipc_cmds)}")
            sys.exit(0)

    # 若未運行 GUI，但使用者僅要求調整亮度 (--level 或 --set 且無指定圖檔)
    if level_specified is not None and bmp_target is None and not show_panel_flag:
        print(f"[FD_viewer] 偵測到無運行中的 GUI，直接透過 DBVController 套用第 {level_specified} 檔亮度...")
        dbv_ctrl = DBVController()
        if dbv_ctrl.apply_level(level_specified):
            print(f"[FD_viewer] 亮度第 {level_specified} 檔已直接套用成功。")
            sys.exit(0)
        else:
            print(f"[FD_viewer 錯誤] 亮度第 {level_specified} 檔直接套用失敗！", file=sys.stderr)
            sys.exit(1)

    ensure_display_env()
    try:
        root = tk.Tk()
    except tk.TclError as e:
        print(f"[FD_viewer 錯誤] 無法初始化圖形視窗 (X11 Display 失敗): {e}", file=sys.stderr)
        print("可能原因與解決方式：", file=sys.stderr)
        print("  1. 透過 SSH 連線：", file=sys.stderr)
        print("     - 若欲顯示於 Ubuntu 本機實體螢幕：請在終端執行 export DISPLAY=:0", file=sys.stderr)
        print("       (若有權限問題，請加上 export XAUTHORITY=/home/auo/.Xauthority)", file=sys.stderr)
        print("     - 若欲顯示於遠端電腦：請使用 ssh -X auo@<ip> 啟用 X11 轉發", file=sys.stderr)
        print("  2. 以 systemd 服務執行：請確認 service 檔案有設定 Environment=\"DISPLAY=:0\"", file=sys.stderr)
        sys.exit(1)

    app = FDFullscreenApp(
        root,
        initial_target=bmp_target,
        hide_panel=hide_panel,
        auto_play=auto_play,
        interval_sec=interval_sec,
        initial_level=initial_level,
        invert_brightness=invert_brightness,
        hide_cursor=hide_cursor,
    )
    app.start_ipc_server()
    root.mainloop()