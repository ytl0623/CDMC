#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Bear FD mode pattern 切換
  0x -> 切亮度 (2 / 10 / 100 / 800 / 2000 nits)
  0y -> 切灰階 (100nits 9 組,其餘 5 組)
訊號來源:/dev/ttyACM0 (Microchip 04d8:003f CDC)
"""

import serial
import serial.tools.list_ports
import time

VID, PID = 0x04D8, 0x003F
BAUD = 9600

# ---------- Pattern 定義 ----------

BRIGHTNESS = [2, 10, 100, 800, 2000]
GRAY_COMMON = ["W255", "W63", "W31", "W10", "W0"]
GRAY_100NIT = ["W255", "R255", "G255", "B255",
               "W63", "W31", "W10", "W0", "GrayRamp"]

def gray_list(nits):
    return GRAY_100NIT if nits == 100 else GRAY_COMMON


class PatternState:
    def __init__(self):
        self.b_idx = 0
        self.g_idx = {n: 0 for n in BRIGHTNESS}

    @property
    def nits(self):
        return BRIGHTNESS[self.b_idx]

    @property
    def grays(self):
        return gray_list(self.nits)

    @property
    def gray(self):
        return self.grays[self.g_idx[self.nits]]

    def next_brightness(self):
        self.b_idx = (self.b_idx + 1) % len(BRIGHTNESS)

    def next_gray(self):
        n = self.nits
        self.g_idx[n] = (self.g_idx[n] + 1) % len(self.grays)

    def describe(self):
        n = self.nits
        return (f"{n:>4} nits | {self.gray:<9} "
                f"| 亮度 {self.b_idx+1}/{len(BRIGHTNESS)} "
                f"| 灰階 {self.g_idx[n]+1}/{len(self.grays)}")


def apply_pattern(state, changed):
    tag = {"brightness": "[B]", "gray": "[G]", "init": "[I]"}[changed]
    print(f"{time.strftime('%H:%M:%S')} {tag} {state.describe()}", flush=True)
    # TODO 實機動作:
    #   set_dbv(NITS_TO_DBV[state.nits])     # 等 CW 給 DBV / PWCK width
    #   send_pattern(state.gray)


# ---------- 去彈跳 ----------

DEBOUNCE_S = 0.15
_last = {}

def handle_token(tok, state):
    t = tok.strip().upper()
    if t not in ("0X", "0Y"):
        if t:
            print(f"  (忽略: {tok!r})", flush=True)
        return

    now = time.monotonic()
    if now - _last.get(t, 0) < DEBOUNCE_S:
        return                      # 彈跳,丟掉
    _last[t] = now

    if t == "0X":
        state.next_brightness()
        apply_pattern(state, "brightness")
    else:
        state.next_gray()
        apply_pattern(state, "gray")


# ---------- 序列埠 ----------

def find_port():
    for p in serial.tools.list_ports.comports():
        if p.vid == VID and p.pid == PID:
            return p.device
    return None

def open_port():
    while True:
        dev = find_port() or "/dev/ttyACM0"
        try:
            s = serial.Serial(dev, BAUD, timeout=0.02)
            s.reset_input_buffer()
            print(f"connected: {dev}", flush=True)
            return s
        except Exception as e:
            print("等待裝置 04d8:003f ...", e, flush=True)
            time.sleep(1)


def main():
    state = PatternState()
    ser = open_port()
    apply_pattern(state, "init")

    buf = ""
    try:
        while True:
            try:
                data = ser.read(ser.in_waiting or 1)
            except (serial.SerialException, OSError):
                print("斷線,重連中", flush=True)
                try:
                    ser.close()
                except Exception:
                    pass
                ser = open_port()
                buf = ""
                continue

            if not data:
                continue

            buf += data.decode("utf-8", errors="replace")

            # 先吃掉可能存在的換行/空白
            buf = buf.replace("\r", "").replace("\n", "")

            while len(buf) >= 2:
                handle_token(buf[:2], state)
                buf = buf[2:]

    except KeyboardInterrupt:
        pass
    finally:
        try:
            ser.close()
        except Exception:
            pass
        print("\n離開")


if __name__ == "__main__":
    main()