#!/usr/bin/env python3
# -*- coding: utf-8 -*-

"""

用法:
    python3 viewer.py                 # 輪播 viewer.py 所在資料夾 (fd) 內的 bmp
    python3 viewer.py /path/to/dir    # 指定其他資料夾
    python3 viewer.py --once          # 只播一輪就結束
    python3 viewer.py --interval 2000 # 每張顯示 2000 ms
    python3 viewer.py --show-cursor   # 顯示滑鼠游標 (預設隱藏)

按鍵:
    ESC / q   離開
    空白鍵    暫停 / 繼續
    ← / →     手動切換上一張 / 下一張
    F11       切換全螢幕
"""

import os
import re
import sys
import struct
import tkinter as tk

DEFAULT_INTERVAL_MS = 1000   # 每張圖片顯示時間 (毫秒)


# ------------------------------------------------------------------------------
# BMP 載入 (與 main.py 的 load_bmp_as_photoimage 相同邏輯)
# 優先使用 PIL，若無 PIL 則用純 Python 解析 24/32/8-bit BMP 轉 PPM 給 tk.PhotoImage
# ------------------------------------------------------------------------------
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

    top_down = (h < 0)
    abs_h = abs(h)
    abs_w = abs(w)

    row_stride = ((abs_w * bpp + 31) // 32) * 4
    pixel_data = data[offset:]

    rgb_rows = []
    if bpp == 24:
        for y in range(abs_h):
            row_idx = y if top_down else (abs_h - 1 - y)
            row = pixel_data[row_idx * row_stride: row_idx * row_stride + abs_w * 3]
            rgb = bytearray(abs_w * 3)
            rgb[0::3] = row[2::3]
            rgb[1::3] = row[1::3]
            rgb[2::3] = row[0::3]
            rgb_rows.append(bytes(rgb))
    elif bpp == 32:
        for y in range(abs_h):
            row_idx = y if top_down else (abs_h - 1 - y)
            row = pixel_data[row_idx * row_stride: row_idx * row_stride + abs_w * 4]
            rgb = bytearray(abs_w * 3)
            rgb[0::3] = row[2::4]
            rgb[1::3] = row[1::4]
            rgb[2::3] = row[0::4]
            rgb_rows.append(bytes(rgb))
    elif bpp == 8:
        palette = data[54:offset]
        for y in range(abs_h):
            row_idx = y if top_down else (abs_h - 1 - y)
            row = pixel_data[row_idx * row_stride: row_idx * row_stride + abs_w]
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


def natural_sort_key(s):
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", s)]


def find_bmps(folder):
    try:
        names = [f for f in os.listdir(folder) if f.lower().endswith(".bmp")]
    except Exception as e:
        print(f"[viewer 錯誤] 無法讀取資料夾 {folder}: {e}", file=sys.stderr)
        return []
    names.sort(key=natural_sort_key)
    return [os.path.join(folder, n) for n in names]


# ------------------------------------------------------------------------------
# 輪播主程式
# ------------------------------------------------------------------------------
class SlideshowApp:
    def __init__(self, root, files, interval_ms=DEFAULT_INTERVAL_MS,
                 loop_forever=True, hide_cursor=True):
        self.root = root
        self.interval_ms = interval_ms
        self.loop_forever = loop_forever
        self.paused = False
        self.idx = -1
        self.after_id = None

        self.root.title("BMP Viewer")
        self.root.attributes("-fullscreen", True)
        self.root.configure(bg="#000000")
        cursor_val = "none" if hide_cursor else ""
        self.root.config(cursor=cursor_val)

        self.label = tk.Label(self.root, bg="#000000", bd=0,
                              highlightthickness=0, cursor=cursor_val)
        self.label.place(x=0, y=0, relwidth=1.0, relheight=1.0)

        # 預先載入所有圖片，切換時不會因讀檔造成延遲
        self.images = []
        for path in files:
            try:
                photo, w, h = load_bmp_as_photoimage(path)
                self.images.append((os.path.basename(path), photo, w, h))
                print(f"[viewer] 載入 {os.path.basename(path)} ({w}x{h})")
            except Exception as e:
                print(f"[viewer 錯誤] 載入失敗 {path}: {e}", file=sys.stderr)

        # 按鍵綁定
        self.root.bind("<Escape>", lambda e: self.close())
        self.root.bind("<q>", lambda e: self.close())
        self.root.bind("<Q>", lambda e: self.close())
        self.root.bind("<space>", self.toggle_pause)
        self.root.bind("<Right>", lambda e: self.manual_step(1))
        self.root.bind("<Left>", lambda e: self.manual_step(-1))
        self.root.bind("<F11>", self.toggle_fullscreen)
        self.root.protocol("WM_DELETE_WINDOW", self.close)

    def start(self):
        if not self.images:
            print("[viewer 錯誤] 沒有可顯示的圖片", file=sys.stderr)
            self.close()
            return
        self.next_slide()

    def show(self, i):
        name, photo, w, h = self.images[i]
        self.label.configure(image=photo)
        self.label.image = photo   # 保留參照，避免被回收
        print(f"[viewer] 顯示 {i + 1}/{len(self.images)}: {name} ({w}x{h})")

    def next_slide(self):
        self.after_id = None
        nxt = self.idx + 1
        if nxt >= len(self.images):
            if not self.loop_forever:
                self.close()
                return
            nxt = 0
        self.idx = nxt
        self.show(self.idx)
        if not self.paused:
            self.after_id = self.root.after(self.interval_ms, self.next_slide)

    def cancel_timer(self):
        if self.after_id is not None:
            self.root.after_cancel(self.after_id)
            self.after_id = None

    def manual_step(self, direction):
        self.cancel_timer()
        self.idx = (self.idx + direction) % len(self.images)
        self.show(self.idx)
        if not self.paused:
            self.after_id = self.root.after(self.interval_ms, self.next_slide)

    def toggle_pause(self, event=None):
        self.paused = not self.paused
        if self.paused:
            self.cancel_timer()
            print("[viewer] 暫停")
        else:
            print("[viewer] 繼續")
            self.after_id = self.root.after(self.interval_ms, self.next_slide)

    def toggle_fullscreen(self, event=None):
        self.root.attributes("-fullscreen", not self.root.attributes("-fullscreen"))

    def close(self):
        self.cancel_timer()
        try:
            self.root.quit()
            self.root.destroy()
        except Exception:
            pass


def main():
    argv = sys.argv[1:]
    loop_forever = True
    hide_cursor = True
    interval_ms = DEFAULT_INTERVAL_MS
    folder = None

    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--once":
            loop_forever = False
        elif a == "--show-cursor":
            hide_cursor = False
        elif a == "--interval" and i + 1 < len(argv):
            interval_ms = int(argv[i + 1])
            i += 1
        elif not a.startswith("-"):
            folder = a
        i += 1

    if folder is None:
        folder = os.path.dirname(os.path.abspath(__file__))

    files = find_bmps(folder)
    if not files:
        print(f"[viewer 錯誤] 在 {folder} 找不到任何 bmp 檔", file=sys.stderr)
        sys.exit(1)

    print(f"[viewer] 在 {folder} 找到 {len(files)} 張圖片，每張 {interval_ms} ms")

    # 透過 SSH 執行時沒有 DISPLAY，預設輸出到本機螢幕 :1
    if not os.environ.get("DISPLAY"):
        os.environ["DISPLAY"] = ":1"
        print("[viewer] 未設定 DISPLAY，改用本機螢幕 :1")

    try:
        root = tk.Tk()   # PhotoImage 需在 Tk root 建立後才能載入
    except tk.TclError as e:
        print(f"[viewer 錯誤] 無法開啟顯示器 {os.environ.get('DISPLAY')}: {e}",
              file=sys.stderr)
        print("  請確認本機已登入桌面，並在本機終端機執行一次: xhost +local:",
              file=sys.stderr)
        sys.exit(1)
    app = SlideshowApp(root, files, interval_ms=interval_ms,
                       loop_forever=loop_forever, hide_cursor=hide_cursor)
    root.after(50, app.start)
    root.mainloop()


if __name__ == "__main__":
    main()