#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
GPIO 按鈕切換圖片 —— 搭配 cdmc --serve

接線:
    按鈕一腳 -> Pin 31 (GPIO11)
    另一腳   -> Pin 39 (GND)
    Pin 31 與 3.3V (Pin 1) 之間外接 10k 上拉電阻 (Jetson 內部上拉不一定可用)
    => 平時 HIGH, 按下 LOW  (ACTIVE_LOW = True)

執行:
    sudo python3 btn_show.py                 # 用預設設定
    sudo python3 btn_show.py ./pics          # 指定圖片資料夾

操作:
    短按        下一張
    長按 2 秒   結束程式
    Ctrl+C      結束程式
"""

import os
import select
import signal
import subprocess
import sys
import time
from pathlib import Path

import Jetson.GPIO as GPIO

# ============================================================
# 設定
# ============================================================
CDMC = "./cdmc"

# 有補償資料 (推薦, 不需改 C++):
# CDMC_ARGS = ["--flash", "--serve", "--vt"]
CDMC_ARGS = ["--pack", "./maps.pack", "--serve", "--vt"]
# CDMC_ARGS = ["--bin",  "./test.bin",  "--serve", "--vt"]

# 純顯示 (需先把 RunWithSource 的 serve/show 判斷順序對調):
# CDMC_ARGS = ["--serve", "--vt", "--show", "./pics"]

IMG_DIR = Path("./test")
EXTS    = {".bmp", ".jpg", ".jpeg", ".png", ".webp", ".tif", ".tiff"}

# True  -> 送 I <file>: 逐像素補償 (需要補償資料, 尺寸要相符)
# False -> 送 S <file>: 純顯示, 不查表 / 不內插 / 不過 gamma
COMPENSATE = False

BUT_PIN    = 31      # BOARD 編號
ACTIVE_LOW = True    # 按下 = LOW
USE_PULLUP = True    # 嘗試開內部上拉 (失敗會自動忽略)

DEBOUNCE_S  = 0.03   # 去彈跳
REPEAT_LOCK = 0.25   # 兩次有效觸發的最短間隔
HOLD_QUIT_S = 2.0    # 長按幾秒離開; None = 停用

LOOP        = False  # True = 最後一張後回到第一張
QUIT_AT_END = False  # True = 播完最後一張再按就結束程式

CMD_TIMEOUT = 15.0   # 等 cdmc 回 OK/ERR 的秒數
VERBOSE     = True   # 印出 cdmc 的其他訊息


# ============================================================
# cdmc 子行程
# ============================================================
class Cdmc:
    def __init__(self, exe, args):
        if not Path(exe).exists():
            raise FileNotFoundError(f"找不到 {exe}")
        cmd = [exe] + list(args)
        print("[RUN]", " ".join(cmd))
        self.p = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=None,               # stderr 直接輸出到終端機
            text=True,
            bufsize=1,                 # 行緩衝
        )

    def alive(self):
        return self.p.poll() is None

    def _readline(self, deadline):
        """有 timeout 的 readline; 逾時或行程結束回 None"""
        remain = deadline - time.monotonic()
        if remain <= 0:
            return None
        r, _, _ = select.select([self.p.stdout], [], [], remain)
        if not r:
            return None
        line = self.p.stdout.readline()
        return None if line == "" else line.rstrip("\r\n")

    def wait_token(self, tokens, timeout):
        """讀到開頭符合 tokens 的行為止"""
        deadline = time.monotonic() + timeout
        while True:
            line = self._readline(deadline)
            if line is None:
                return None
            for t in tokens:
                if line.startswith(t):
                    return line
            if VERBOSE and line.strip():
                print("   ", line)

    def ready(self, timeout=60.0):
        return self.wait_token(("READY",), timeout) is not None

    def send(self, cmd, timeout=CMD_TIMEOUT):
        if not self.alive():
            return False, "cdmc 已結束"
        try:
            self.p.stdin.write(cmd + "\n")
            self.p.stdin.flush()
        except (BrokenPipeError, ValueError):
            return False, "stdin 已關閉"
        line = self.wait_token(("OK", "ERR"), timeout)
        if line is None:
            return False, "逾時或無回應"
        return line.startswith("OK"), line

    def close(self):
        if not self.alive():
            return
        try:
            self.p.stdin.write("q\n")
            self.p.stdin.flush()
        except Exception:
            pass
        try:
            self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.terminate()
            try:
                self.p.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.p.kill()


# ============================================================
# 工具
# ============================================================
def list_images(d: Path):
    if not d.is_dir():
        sys.exit(f"[ERROR] 不是資料夾: {d}")
    files = [p for p in d.iterdir()
             if p.is_file() and p.suffix.lower() in EXTS]
    files.sort(key=lambda p: p.name)          # 與 cdmc ScanFolder 相同排序
    return files


def setup_gpio():
    GPIO.setmode(GPIO.BOARD)
    GPIO.setwarnings(False)
    try:
        pud = GPIO.PUD_UP if USE_PULLUP else GPIO.PUD_DOWN
        GPIO.setup(BUT_PIN, GPIO.IN, pull_up_down=pud)
    except Exception:
        GPIO.setup(BUT_PIN, GPIO.IN)          # 該腳位不支援內部上下拉
        print("[WARN] 內部上下拉不可用, 請確認有外接電阻")


def is_pressed(level):
    return (level == GPIO.LOW) if ACTIVE_LOW else (level == GPIO.HIGH)


def read_stable():
    """去彈跳: 連續兩次取樣一致才算數, 不一致回 None"""
    a = GPIO.input(BUT_PIN)
    time.sleep(DEBOUNCE_S)
    b = GPIO.input(BUT_PIN)
    return a if a == b else None


# ============================================================
# 主流程
# ============================================================
def main():
    img_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else IMG_DIR
    imgs = list_images(img_dir)
    if not imgs:
        sys.exit(f"[ERROR] {img_dir} 內沒有可顯示的圖片")

    print(f"[LIST] {len(imgs)} 張  <- {img_dir}")
    if os.geteuid() != 0:
        print("[WARN] 非 root, framebuffer / GPIO 可能開不起來 (請用 sudo)")

    cdmc = Cdmc(CDMC, CDMC_ARGS)
    if not cdmc.ready():
        cdmc.close()
        sys.exit("[ERROR] cdmc 沒有回報 READY (檢查來源參數 / fb 權限)")
    print("[CDMC] READY")

    verb = "I" if COMPENSATE else "S"

    def show(i):
        ok, msg = cdmc.send(f"{verb} {imgs[i]}")
        tag = "OK " if ok else "ERR"
        print(f"[{tag}] ({i + 1}/{len(imgs)}) {imgs[i].name}"
              + ("" if ok else f"   <- {msg}"))
        return ok

    setup_gpio()
    idx = 0
    show(idx)
    print(f"[KEY] Pin{BUT_PIN} 短按=下一張   長按{HOLD_QUIT_S}s / Ctrl+C=離開")

    prev = GPIO.input(BUT_PIN)
    press_t = None
    last_fire = 0.0
    running = True

    def on_sig(_sig, _frm):
        nonlocal running
        running = False
    signal.signal(signal.SIGINT, on_sig)
    signal.signal(signal.SIGTERM, on_sig)

    try:
        while running:
            if not cdmc.alive():
                print("[ERROR] cdmc 已結束")
                break

            curr = GPIO.input(BUT_PIN)

            if curr != prev:
                stable = read_stable()
                if stable is None or stable == prev:
                    continue                    # 只是抖動
                prev = stable

                if is_pressed(prev):            # ---- 按下 ----
                    press_t = time.monotonic()
                    if press_t - last_fire < REPEAT_LOCK:
                        continue
                    last_fire = press_t

                    nxt = idx + 1
                    if nxt >= len(imgs):
                        if LOOP:
                            nxt = 0
                        else:
                            print("[END] 已是最後一張")
                            if QUIT_AT_END:
                                break
                            continue
                    if show(nxt):
                        idx = nxt
                else:                           # ---- 放開 ----
                    press_t = None

            # 長按離開
            if (HOLD_QUIT_S and press_t
                    and time.monotonic() - press_t >= HOLD_QUIT_S):
                print("[KEY] 長按 -> 離開")
                break

            time.sleep(0.01)
    finally:
        print("[EXIT] cleanup")
        cdmc.close()
        GPIO.cleanup()


if __name__ == "__main__":
    main()