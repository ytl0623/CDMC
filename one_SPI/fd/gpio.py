#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
  0x -> 往左切換 Pattern
  0y -> 往右切換 Pattern
  0x + 0y -> 換片模式
"""

import os
import sys
import time
import glob
import socket
import subprocess
import threading
import signal

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    serial = None

VID, PID = 0x04D8, 0x003F
BAUD = 9600
VIEWER_HOST = "127.0.0.1"
VIEWER_PORT = 18888

# ---------- 參數設定 ----------
DEBOUNCE_S = 0.15            # 單鍵防彈跳時間 (秒)
CHORD_WINDOW_S = 0.10        # 判定同時按的時間窗口 (秒)
RELOAD_WAIT_TIMEOUT_S = 15.0 # 等待新 viewer.py 就緒的最大秒數 (防卡死)
RELOAD_POLL_INTERVAL_S = 0.1 # 輪詢間隔 (秒)
RELOAD_STABLE_S = 0.2        # 確認新實例穩定監聽的最短時間 (秒)

# 狀態管理
_lock = threading.Lock()
_serials_lock = threading.Lock()
_active_serials = {}         # dev -> serial.Serial 實例
_pending_key = None
_pending_source = None
_timer = None
_last_press_time = {"0X": 0.0, "0Y": 0.0}
_is_reloading = False        # 避免在重啟服務期間重複觸發
_running = True


def send_viewer_cmd(cmd):
    """傳送控制指令 (PREV, NEXT, RELOAD) 至 viewer.py IPC Server"""
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(0.4)
        s.connect((VIEWER_HOST, VIEWER_PORT))
        s.sendall(f"{cmd}\n".encode("utf-8"))
        res = s.recv(1024)
        s.close()
        return b"OK" in res
    except Exception:
        return False


def get_fd_service_state():
    """取得 fd.service 的 (MainPID, ActiveState, SubState)；失敗時回傳 (None, None, None)"""
    try:
        out = subprocess.check_output(
            [
                "systemctl", "show", "fd.service",
                "-p", "MainPID", "-p", "ActiveState", "-p", "SubState",
                "--no-pager",
            ],
            text=True,
            timeout=1.5,
            stderr=subprocess.DEVNULL,
        )
        info = {}
        for line in out.strip().splitlines():
            if "=" in line:
                k, v = line.split("=", 1)
                info[k.strip()] = v.strip()
        return info.get("MainPID"), info.get("ActiveState"), info.get("SubState")
    except Exception:
        return None, None, None


def is_viewer_ipc_ready(timeout=0.15):
    """測試 viewer.py IPC Port (127.0.0.1:18888) 是否已開始監聽"""
    try:
        with socket.create_connection((VIEWER_HOST, VIEWER_PORT), timeout=timeout):
            return True
    except Exception:
        return False


def wait_for_viewer_ready(old_pid, timeout_s=RELOAD_WAIT_TIMEOUT_S):
    """
    輪詢等待新的 viewer.py 啟動完成並重新監聽 Port 18888。
    優先比對 fd.service 的 MainPID 變更；若無法查詢 systemd，則退回偵測 IPC 斷線後重連。
    回傳 (ready: bool, elapsed: float, new_pid: str | None)
    """
    t0 = time.monotonic()
    deadline = t0 + timeout_s
    use_pid = old_pid is not None
    seen_down = False
    ready_pid = None
    ready_since = None

    while _running and time.monotonic() < deadline:
        now = time.monotonic()
        if use_pid:
            pid, active, sub = get_fd_service_state()
            if pid is None:
                # 無法查詢 systemctl，改用 IPC 斷線重連偵測
                use_pid = False
                ready_pid = None
                ready_since = None
                continue

            if pid != "0" and pid != old_pid and active == "active" and sub == "running":
                if is_viewer_ipc_ready():
                    if ready_pid != pid:
                        ready_pid = pid
                        ready_since = now
                    elif now - ready_since >= RELOAD_STABLE_S:
                        return True, now - t0, pid
                else:
                    ready_pid = None
                    ready_since = None
            else:
                ready_pid = None
                ready_since = None
        else:
            if not is_viewer_ipc_ready():
                seen_down = True
                ready_since = None
            elif seen_down:
                if ready_since is None:
                    ready_since = now
                elif now - ready_since >= RELOAD_STABLE_S:
                    return True, now - t0, None

        time.sleep(RELOAD_POLL_INTERVAL_S)

    return False, time.monotonic() - t0, None


def reload_pipeline_services(source=""):
    """換片程序：依序重新執行三項服務 (init -> auto_pipeline -> fd)"""
    global _is_reloading
    with _lock:
        if _is_reloading:
            return
        _is_reloading = True

    try:
        src_info = f"來自 {source} " if source else ""
        print("\n" + "=" * 56, flush=True)
        print(f"[{time.strftime('%H:%M:%S')}] [換片] 偵測到 {src_info}雙鍵同時按下！啟動換片重啟流程...", flush=True)
        print("=" * 56, flush=True)

        # 先記下重啟前 fd.service 的 MainPID，供後續確認新 viewer.py 已啟動就緒
        old_pid, _, _ = get_fd_service_state()

        # 1. 優先嘗試通知 viewer.py (可於畫面上顯示 OSD 提示並由 systemd-run 執行)
        if send_viewer_cmd("RELOAD"):
            print(
                f"[{time.strftime('%H:%M:%S')}] 已通知 viewer.py 觸發換片重啟流程"
                f" (舊 PID={old_pid})，輪詢等待新畫面就緒...",
                flush=True,
            )
            ready, elapsed, new_pid = wait_for_viewer_ready(old_pid)
            if ready:
                pid_info = f" (新 PID={new_pid})" if new_pid else ""
                print(
                    f"[{time.strftime('%H:%M:%S')}] 新 viewer.py 已就緒{pid_info}，耗時 {elapsed:.2f} 秒",
                    flush=True,
                )
            else:
                print(
                    f"[{time.strftime('%H:%M:%S')}] [警告] 等待新 viewer.py 就緒逾時 ({elapsed:.2f} 秒)，強制恢復按鍵監聽",
                    flush=True,
                )
        else:
            # 2. 若 viewer 未運行或未回應，由 gpio.py 本身直接調用 systemctl 執行
            services = ["init.service", "auto_pipeline.service", "fd.service"]
            is_root = getattr(os, "geteuid", lambda: 1)() == 0
            all_ok = True

            for s in services:
                print(f"[{time.strftime('%H:%M:%S')}] 正在重啟: {s} ...", flush=True)
                cmd = ["systemctl", "restart", s]
                if not is_root:
                    cmd.insert(0, "sudo")

                try:
                    subprocess.run(cmd, check=True)
                    print(f"[{time.strftime('%H:%M:%S')}] -> {s} 執行成功", flush=True)
                except subprocess.CalledProcessError as e:
                    print(f"[{time.strftime('%H:%M:%S')}] [錯誤] {s} 重啟失敗 (退出碼 {e.returncode})", flush=True)
                    all_ok = False
                    break
                except Exception as e:
                    print(f"[{time.strftime('%H:%M:%S')}] [例外] 重啟 {s} 時發生錯誤: {e}", flush=True)
                    all_ok = False
                    break

            if all_ok:
                ready, elapsed, new_pid = wait_for_viewer_ready(old_pid)
                if ready:
                    pid_info = f" (新 PID={new_pid})" if new_pid else ""
                    print(
                        f"[{time.strftime('%H:%M:%S')}] 新 viewer.py 已就緒{pid_info}，等待 {elapsed:.2f} 秒",
                        flush=True,
                    )
                else:
                    print(
                        f"[{time.strftime('%H:%M:%S')}] [警告] 等待新 viewer.py 就緒逾時 ({elapsed:.2f} 秒)，強制恢復按鍵監聽",
                        flush=True,
                    )

        # 清空所有活躍序列埠的緩衝區
        with _serials_lock:
            for s in _active_serials.values():
                try:
                    s.reset_input_buffer()
                except Exception:
                    pass

        print(f"[{time.strftime('%H:%M:%S')}] [換片] 重啟流程結束，立即恢復按鍵監聽。\n", flush=True)
    finally:
        with _lock:
            _is_reloading = False


def execute_single_action(key, source=""):
    """時間窗口到期，確認為單鍵操作"""
    global _pending_key, _pending_source, _timer
    with _lock:
        _pending_key = None
        _pending_source = None
        _timer = None

    if _is_reloading:
        return

    src_str = f"[{source}] " if source else ""
    if key == "0X":
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}[按鍵] 0x -> 往左 (PREV)", flush=True)
        send_viewer_cmd("PREV")
    elif key == "0Y":
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}[按鍵] 0y -> 往右 (NEXT)", flush=True)
        send_viewer_cmd("NEXT")


def handle_token(tok, source=""):
    """處理接收到的 0x / 0y 信號 (支援多 port 統一彙整)"""
    global _pending_key, _pending_source, _timer
    t = tok.strip().upper()
    if t not in ("0X", "0Y"):
        return

    now = time.monotonic()

    with _lock:
        if _is_reloading:
            return  # 換片重啟服務中，忽略按鍵

        # 單鍵防彈跳
        if now - _last_press_time.get(t, 0) < DEBOUNCE_S:
            return
        _last_press_time[t] = now

        # 若目前已有暫存的按鍵，且收到了另一個不同的鍵 -> 判定為「同時按下」
        if _pending_key and _pending_key != t:
            if _timer:
                _timer.cancel()
                _timer = None
            _pending_key = None
            _pending_source = None

            # 另起 thread 執行重啟服務，避免阻塞序列埠接收循環
            threading.Thread(target=reload_pipeline_services, args=(source,), daemon=True).start()
            return

        # 若目前無暫存鍵，開啟時間窗口計時器
        if _timer:
            _timer.cancel()
        _pending_key = t
        _pending_source = source
        _timer = threading.Timer(CHORD_WINDOW_S, execute_single_action, args=[t, source])
        _timer.start()


# ---------- 序列埠搜尋與多執行緒監聽 ----------

def find_all_ports():
    """搜尋所有符合 04d8:003f 或 /dev/ttyACM* 的序列埠"""
    if not serial:
        return []
    matched = set()
    try:
        for p in serial.tools.list_ports.comports():
            if p.vid == VID and p.pid == PID:
                matched.add(p.device)
    except Exception:
        pass

    if matched:
        return sorted(list(matched))

    # 若系統未回報 VID/PID，以系統節點 /dev/ttyACM* 作為備用支援
    acm_nodes = sorted(glob.glob("/dev/ttyACM*"))
    if acm_nodes:
        return acm_nodes
    return []


def port_listener_worker(dev):
    """專門監聽單一序列埠的背景 Worker Thread"""
    print(f"[{dev}] 正在嘗試建立連線...", flush=True)
    try:
        ser = serial.Serial(dev, BAUD, timeout=0.02)
        ser.reset_input_buffer()
        with _serials_lock:
            _active_serials[dev] = ser
        print(f"[{dev}] 連線成功！開始監聽按鍵信號", flush=True)
    except Exception as e:
        print(f"[{dev}] 連線失敗: {e}", flush=True)
        return

    buf = ""
    try:
        while _running:
            try:
                data = ser.read(ser.in_waiting or 1)
            except (serial.SerialException, OSError):
                print(f"[{dev}] 裝置斷線或移除", flush=True)
                break

            if not data:
                continue

            if _is_reloading:
                ser.reset_input_buffer()
                buf = ""
                time.sleep(0.1)
                continue

            buf += data.decode("utf-8", errors="replace")
            buf = buf.replace("\r", "").replace("\n", "")

            while len(buf) >= 2:
                handle_token(buf[:2], source=dev)
                buf = buf[2:]

    finally:
        with _serials_lock:
            _active_serials.pop(dev, None)
        try:
            ser.close()
        except Exception:
            pass
        print(f"[{dev}] 監聽已終止並釋放連線", flush=True)


def main():
    global _running
    if not serial:
        print("未安裝 pyserial 模組，請先執行：sudo apt install -y python3-serial", flush=True)
        sys.exit(1)

    print("=" * 60, flush=True)
    print("=== FD 多裝置按鍵監聽器已啟動 ===", flush=True)
    print("    支援: 單片/雙片 (/dev/ttyACM0, /dev/ttyACM1 ...) 同時偵測與熱插拔", flush=True)
    print("    功能: 0x -> 往左, 0y -> 往右, 同時按 -> 換片重啟", flush=True)
    print("=" * 60, flush=True)

    active_threads = {}

    def sig_handler(signum, frame):
        global _running
        _running = False
        print("\n接收到終止信號，正在關閉所有監聽連線...", flush=True)

    signal.signal(signal.SIGINT, sig_handler)
    signal.signal(signal.SIGTERM, sig_handler)

    while _running:
        # 清理已結束的 thread
        dead_ports = [dev for dev, t in active_threads.items() if not t.is_alive()]
        for dev in dead_ports:
            del active_threads[dev]

        ports = find_all_ports()
        for dev in ports:
            if dev not in active_threads:
                t = threading.Thread(target=port_listener_worker, args=(dev,), daemon=True)
                t.start()
                active_threads[dev] = t
                print(f"[系統] 偵測到裝置: {dev}，已指派獨立監聽執行緒", flush=True)

        time.sleep(1.5)  # 每 1.5 秒自動巡檢一次設備插拔狀態

    print("程式正常退出")


if __name__ == "__main__":
    main()
