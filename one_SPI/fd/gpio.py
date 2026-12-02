#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
S06 硬體訊號監聽服務 (參考 branch fd gpio.py)
  偵測序列埠 (/dev/ttyACM*, VID:PID = 04d8:003f) 傳入之 0x / 0y 訊號：
  - 單按 0x       -> 取得 FT4222 互斥鎖 (/tmp/ft4222.lock) 執行 I2C_Write fd，成功後顯示 test/999.bmp
  - 單按 0y       -> 略過
  - 同時按 0x + 0y -> 換片重啟流程，依序重啟 init.service -> auto_pipeline.service -> cdmc.service
"""

import os
import sys
import time
import glob
import socket
import signal
import subprocess
import threading
from contextlib import contextmanager

try:
    import fcntl
except ImportError:
    fcntl = None

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    serial = None

VID, PID = 0x04D8, 0x003F
BAUD = 9600

ONE_SPI_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
I2C_WRITE_BIN = os.path.join(ONE_SPI_DIR, "I2C_Write")
MAIN_PY_PATH = os.path.join(ONE_SPI_DIR, "main.py")
TEST_DIR = os.path.join(ONE_SPI_DIR, "test")
POST_INIT_BMP = "999.bmp"
MAIN_IPC_HOST = "127.0.0.1"
MAIN_IPC_PORT = 18888
FT4222_LOCK_PATH = "/tmp/ft4222.lock"
FT4222_LOCK_ENV = "FT4222_LOCK_HELD"

# ---------- 參數設定 ----------
DEBOUNCE_S = 0.20                  # 單鍵防彈跳時間 (秒)
CHORD_WINDOW_S = 0.10              # 判定 0x + 0y 同時按的時間窗口 (秒)
I2C_TIMEOUT_S = 30.0               # I2C_Write 執行逾時 (秒)
PROC_WAIT_TIMEOUT_S = 90.0         # 等待其他 FT4222 行程結束的最長時間 (秒)
SERVICE_RESTART_TIMEOUT_S = 600.0  # systemctl restart 逾時 (秒)
RELOAD_SERVICES = (
    "init.service",
    "auto_pipeline.service",
    "cdmc.service",
)

# 可能會使用 FT4222 的外部行程名稱
FT4222_BUSY_PROCS = {
    "I2C_Write",
    "SPI_Write",
    "SPI_Read",
    "DG_Write",
    "DG_Read",
    "Gamma_Write",
    "I2C_Read",
    "auto_pipeline.sh",
    "dbv",
}

# 狀態管理
_lock = threading.Lock()
_serials_lock = threading.Lock()
_active_serials = {}                    # dev -> serial.Serial 實例
_pending_key = None                     # 時間窗口內暫存的首鍵 ("0X" 或 "0Y")
_pending_source = None                  # 暫存首鍵來源裝置
_timer = None                           # 單鍵延遲確認 Timer
_last_press_time = {"0X": 0.0, "0Y": 0.0}
_is_executing = False                   # 避免在執行 I2C_Write 或換片重啟期間重複觸發
_running = True


@contextmanager
def ft4222_file_lock():
    """取得與 cdmc.service / main.py / 各 FT4222 工具共用的檔案互斥鎖"""
    if fcntl is None:
        yield
        return

    fd = os.open(FT4222_LOCK_PATH, os.O_CREAT | os.O_RDWR, 0o666)
    try:
        try:
            os.fchmod(fd, 0o666)
        except OSError:
            pass

        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            print(f"[{time.strftime('%H:%M:%S')}] [LOCK] 等待 cdmc.service 或其他 FT4222 作業完成...", flush=True)
            fcntl.flock(fd, fcntl.LOCK_EX)
            print(f"[{time.strftime('%H:%M:%S')}] [LOCK] 已取得 FT4222 存取權", flush=True)

        yield
    finally:
        try:
            fcntl.flock(fd, fcntl.LOCK_UN)
        except OSError:
            pass
        os.close(fd)


def find_busy_ft4222_procs():
    """檢查 /proc 中是否有其他正在使用 FT4222 的行程 (即使舊執行檔未重編也能防撞)"""
    if not os.path.isdir("/proc"):
        return []

    my_pid = str(os.getpid())
    busy = []

    for entry in os.listdir("/proc"):
        if not entry.isdigit() or entry == my_pid:
            continue

        comm_path = f"/proc/{entry}/comm"
        cmd_path = f"/proc/{entry}/cmdline"
        try:
            with open(comm_path, "r", encoding="utf-8", errors="ignore") as f:
                comm = f.read().strip()
        except OSError:
            continue

        if comm in FT4222_BUSY_PROCS:
            busy.append(f"{comm}({entry})")
            continue

        if comm.startswith("python"):
            try:
                with open(cmd_path, "rb") as f:
                    argv = [
                        part.decode("utf-8", errors="ignore")
                        for part in f.read().split(b"\x00")
                        if part
                    ]
            except OSError:
                continue

            if any("main.py" in a for a in argv) and any(
                flag in argv for flag in ("--level", "-l", "--dbv", "--set")
            ):
                busy.append(f"main.py({entry})")

    return busy


def wait_for_ft4222_idle(timeout_s=PROC_WAIT_TIMEOUT_S):
    """等待現有使用 FT4222 的子行程結束"""
    deadline = time.monotonic() + timeout_s
    logged = False

    while _running:
        busy = find_busy_ft4222_procs()
        if not busy:
            return True

        if time.monotonic() >= deadline:
            print(f"[{time.strftime('%H:%M:%S')}] [WARN] 等待 FT4222 行程逾時，仍偵測到: {', '.join(busy)}", flush=True)
            return False

        if not logged:
            print(f"[{time.strftime('%H:%M:%S')}] [WAIT] 偵測到 FT4222 使用中 ({', '.join(busy)})，排隊等待中...", flush=True)
            logged = True
        time.sleep(0.1)

    return False


def get_panel_args():
    """依 sysfs USB 埠位自動判斷單/雙片參數 (與 cdmc_daemon.cpp get_panel_arg 一致)"""
    p0 = os.path.exists("/sys/bus/usb/devices/1-2.1")
    p1 = os.path.exists("/sys/bus/usb/devices/1-2.3")

    if p0 and p1:
        return ["--all"]
    if p0:
        return ["--panel", "0"]
    if p1:
        return ["--panel", "1"]
    return []


def send_bmp_ipc(target):
    """透過 Socket IPC (127.0.0.1:18888) 通知運行中的 main.py 切換圖片"""
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(0.3)
        s.connect((MAIN_IPC_HOST, MAIN_IPC_PORT))
        s.sendall(f"BMP {target}\n".encode("utf-8"))
        res = s.recv(1024)
        s.close()
        return b"OK" in res
    except Exception:
        return False


def show_test_bmp(bmp_name=POST_INIT_BMP, source=""):
    """呼叫 main.py 顯示 test 資料夾內的指定圖片 (預設 999.bmp)"""
    src_str = f"[{source}] " if source else ""
    candidate = os.path.join(TEST_DIR, bmp_name)
    target = candidate if os.path.isfile(candidate) else bmp_name

    if not os.path.isfile(candidate):
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}[WARN] 找不到 {candidate}，仍嘗試交由 main.py 解析 {bmp_name}", flush=True)

    # 1. 若 main.py 已在運行中，直接透過 IPC 切換圖片
    if send_bmp_ipc(target):
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}[BMP] 已透過 IPC 顯示圖片: {target}", flush=True)
        return True

    if not os.path.isfile(MAIN_PY_PATH):
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] 找不到 {MAIN_PY_PATH}", flush=True)
        return False

    # 2. 尚未啟動 main.py 時，於背景啟動 python3 main.py <target> (移除 FT4222_LOCK_HELD 避免影響後續 DBV 上鎖)
    env = dict(os.environ)
    env.pop(FT4222_LOCK_ENV, None)
    env["DISPLAY"] = ":1"
    env["LD_LIBRARY_PATH"] = f"{ONE_SPI_DIR}:{env.get('LD_LIBRARY_PATH', '')}".rstrip(":")

    cmd = [sys.executable, MAIN_PY_PATH, target]
    launch_log = "/tmp/cdmc_main_launch.log"
    print(f"[{time.strftime('%H:%M:%S')}] {src_str}[BMP] 啟動 main.py 顯示圖片: {' '.join(cmd)}", flush=True)
    log_fp = None
    try:
        log_fp = open(launch_log, "w+", encoding="utf-8", errors="replace")
        proc = subprocess.Popen(
            cmd,
            cwd=ONE_SPI_DIR,
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=log_fp,
            stderr=subprocess.STDOUT,
            start_new_session=True,
        )
    except Exception as e:
        if log_fp is not None:
            log_fp.close()
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] 啟動 main.py 失敗: {e}", flush=True)
        return False

    try:
        for _ in range(20):
            time.sleep(0.1)
            if proc.poll() is not None:
                print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] main.py 啟動後提前退出 (exit={proc.returncode})", flush=True)
                try:
                    log_fp.seek(0)
                    for err_line in log_fp.read().strip().splitlines()[-15:]:
                        print(f"  [main.py] {err_line}", flush=True)
                except Exception:
                    pass
                return False
            if send_bmp_ipc(target):
                print(f"[{time.strftime('%H:%M:%S')}] {src_str}[BMP] main.py 已啟動並顯示圖片: {target}", flush=True)
                return True
    finally:
        try:
            log_fp.close()
        except Exception:
            pass

    print(f"[{time.strftime('%H:%M:%S')}] {src_str}[WARN] main.py 已啟動，但尚未回應 IPC 確認", flush=True)
    return True


def reset_all_serial_buffers():
    """清空所有活躍序列埠緩衝區，避免動作執行期間的殘留彈跳重複觸發"""
    with _serials_lock:
        for ser in _active_serials.values():
            try:
                ser.reset_input_buffer()
            except Exception:
                pass


def run_i2c_write_fd(source=""):
    """取得 FT4222 互斥鎖後執行 I2C_Write fd，成功後顯示 test/999.bmp"""
    global _is_executing

    src_str = f"[{source}] " if source else ""
    i2c_ok = False
    try:
        if not os.path.isfile(I2C_WRITE_BIN) or not os.access(I2C_WRITE_BIN, os.X_OK):
            print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] 找不到可執行的 {I2C_WRITE_BIN}", flush=True)
            return

        with ft4222_file_lock():
            wait_for_ft4222_idle()

            cmd = [I2C_WRITE_BIN, "fd"] + get_panel_args()
            env = dict(os.environ)
            env[FT4222_LOCK_ENV] = "1"
            env["LD_LIBRARY_PATH"] = f"{ONE_SPI_DIR}:{env.get('LD_LIBRARY_PATH', '')}".rstrip(":")

            print(f"[{time.strftime('%H:%M:%S')}] {src_str}[EXEC] 執行: {' '.join(cmd)}", flush=True)
            try:
                res = subprocess.run(
                    cmd,
                    cwd=ONE_SPI_DIR,
                    env=env,
                    capture_output=True,
                    text=True,
                    timeout=I2C_TIMEOUT_S,
                )
                if res.stdout:
                    for line in res.stdout.strip().splitlines():
                        print(f"  [I2C_Write] {line}", flush=True)
                if res.stderr:
                    for line in res.stderr.strip().splitlines():
                        print(f"  [I2C_Write ERR] {line}", flush=True)

                if res.returncode == 0:
                    print(f"[{time.strftime('%H:%M:%S')}] {src_str}[OK] I2C_Write fd 執行成功", flush=True)
                    i2c_ok = True
                else:
                    print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] I2C_Write fd 失敗 (exit={res.returncode})", flush=True)
            except subprocess.TimeoutExpired:
                print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] I2C_Write fd 執行逾時 ({I2C_TIMEOUT_S}s)", flush=True)
            except Exception as e:
                print(f"[{time.strftime('%H:%M:%S')}] {src_str}[ERR] 執行 I2C_Write fd 例外: {e}", flush=True)

        if i2c_ok:
            show_test_bmp(POST_INIT_BMP, source=source)
    finally:
        reset_all_serial_buffers()

        now = time.monotonic()
        with _lock:
            _last_press_time["0X"] = now
            _last_press_time["0Y"] = now
            _is_executing = False


def reload_pipeline_services(source=""):
    """換片重啟程序：依序重啟 init.service -> auto_pipeline.service -> cdmc.service (不重開機)"""
    global _is_executing

    src_info = f"來自 {source} " if source else ""
    try:
        print("\n" + "=" * 56, flush=True)
        print(
            f"[{time.strftime('%H:%M:%S')}] [換片] 偵測到 {src_info}雙鍵 (0x + 0y) 同時按下！"
            f"啟動換片重啟流程 ({' -> '.join(RELOAD_SERVICES)})...",
            flush=True,
        )
        print("=" * 56, flush=True)

        # 不在此處持有 ft4222_file_lock()，避免與 systemd 服務內的 I2C_Write / SPI_Read 互鎖；
        # 僅先等待目前進行中的 FT4222 行程結束再開始重啟服務。
        wait_for_ft4222_idle()

        is_root = getattr(os, "geteuid", lambda: 1)() == 0
        all_ok = True
        for svc in RELOAD_SERVICES:
            if not _running:
                all_ok = False
                break

            cmd = ["systemctl", "restart", svc]
            if not is_root:
                cmd.insert(0, "sudo")

            print(f"[{time.strftime('%H:%M:%S')}] [換片] 正在重啟: {svc} ...", flush=True)
            try:
                res = subprocess.run(
                    cmd,
                    capture_output=True,
                    text=True,
                    timeout=SERVICE_RESTART_TIMEOUT_S,
                )
                if res.stdout:
                    for line in res.stdout.strip().splitlines():
                        print(f"  [{svc}] {line}", flush=True)
                if res.stderr:
                    for line in res.stderr.strip().splitlines():
                        print(f"  [{svc} ERR] {line}", flush=True)

                if res.returncode == 0:
                    print(f"[{time.strftime('%H:%M:%S')}] [換片] -> {svc} 重啟成功", flush=True)
                else:
                    print(
                        f"[{time.strftime('%H:%M:%S')}] [換片][ERR] {svc} 重啟失敗 (exit={res.returncode})",
                        flush=True,
                    )
                    all_ok = False
                    break
            except subprocess.TimeoutExpired:
                print(
                    f"[{time.strftime('%H:%M:%S')}] [換片][ERR] {svc} 重啟逾時 ({SERVICE_RESTART_TIMEOUT_S}s)",
                    flush=True,
                )
                all_ok = False
                break
            except Exception as e:
                print(f"[{time.strftime('%H:%M:%S')}] [換片][ERR] 重啟 {svc} 發生例外: {e}", flush=True)
                all_ok = False
                break

        if all_ok:
            print(f"[{time.strftime('%H:%M:%S')}] [換片] 換片重啟流程完成！", flush=True)
    finally:
        reset_all_serial_buffers()
        print(f"[{time.strftime('%H:%M:%S')}] [換片] 重啟流程結束，恢復按鍵監聽。\n", flush=True)
        time.sleep(1.0)
        reset_all_serial_buffers()

        now = time.monotonic()
        with _lock:
            _last_press_time["0X"] = now
            _last_press_time["0Y"] = now
            _is_executing = False


def execute_single_action(key, source=""):
    """時間窗口到期，確認為單鍵操作"""
    global _pending_key, _pending_source, _timer, _is_executing

    with _lock:
        if not _running or _is_executing or _pending_key != key:
            return
        _pending_key = None
        _pending_source = None
        _timer = None
        if key == "0X":
            _is_executing = True

    src_str = f"[{source}] " if source else ""
    if key == "0X":
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}偵測到單按 0x 訊號 -> 準備執行 I2C_Write fd", flush=True)
        threading.Thread(target=run_i2c_write_fd, args=(source,), daemon=True).start()
    elif key == "0Y":
        print(f"[{time.strftime('%H:%M:%S')}] {src_str}收到單按 0y (略過)", flush=True)


def handle_token(tok, source=""):
    """處理接收到的 0x / 0y 信號 (支援多 port 統一彙整與同時按判定)"""
    global _pending_key, _pending_source, _timer, _is_executing
    t = tok.strip().upper()
    if t not in ("0X", "0Y"):
        return

    now = time.monotonic()
    trigger_reload_source = None

    with _lock:
        if _is_executing:
            return
        if now - _last_press_time.get(t, 0.0) < DEBOUNCE_S:
            return
        _last_press_time[t] = now

        # 若時間窗口內已有另一個暫存鍵 -> 判定為「0x + 0y 同時按下」
        if _pending_key and _pending_key != t:
            if _timer:
                _timer.cancel()
                _timer = None
            prev_source = _pending_source
            _pending_key = None
            _pending_source = None
            _is_executing = True

            if prev_source and source and prev_source != source:
                trigger_reload_source = f"{prev_source} + {source}"
            else:
                trigger_reload_source = source or prev_source or ""
        else:
            # 尚未湊齊雙鍵：開啟 / 重置時間窗口計時器，待視窗到期確認是否為單鍵
            if _timer:
                _timer.cancel()
            _pending_key = t
            _pending_source = source
            _timer = threading.Timer(CHORD_WINDOW_S, execute_single_action, args=(t, source))
            _timer.daemon = True
            _timer.start()

    if trigger_reload_source is not None:
        threading.Thread(
            target=reload_pipeline_services,
            args=(trigger_reload_source,),
            daemon=True,
        ).start()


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
        print(f"[{dev}] 連線成功！開始監聽 0x / 0y 訊號", flush=True)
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

            if _is_executing:
                ser.reset_input_buffer()
                buf = ""
                time.sleep(0.05)
                continue

            buf += data.decode("utf-8", errors="replace")
            buf = buf.replace("\r", "").replace("\n", "")

            while len(buf) >= 2:
                pair = buf[:2].upper()
                if pair in ("0X", "0Y"):
                    handle_token(pair, source=dev)
                    buf = buf[2:]
                else:
                    # 逐字元滑動對齊，避免雜訊造成永久錯位
                    buf = buf[1:]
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
    print("=== S06 0x / 0y 訊號監聽器已啟動 ===", flush=True)
    print("    來源: 04d8:003f / /dev/ttyACM* (支援單/雙片與熱插拔)", flush=True)
    print("    單按 0x       : 取得 FT4222 鎖 -> 執行 I2C_Write fd -> 顯示 test/999.bmp", flush=True)
    print("    單按 0y       : 略過", flush=True)
    print(f"    同時按 0x + 0y: 換片重啟 ({' -> '.join(RELOAD_SERVICES)})", flush=True)
    print("=" * 60, flush=True)

    active_threads = {}

    def sig_handler(signum, frame):
        global _running, _timer
        _running = False
        with _lock:
            if _timer:
                _timer.cancel()
                _timer = None
        print("\n接收到終止信號，正在關閉所有監聽連線...", flush=True)

    signal.signal(signal.SIGINT, sig_handler)
    signal.signal(signal.SIGTERM, sig_handler)

    while _running:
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

        time.sleep(1.5)

    print("程式正常退出", flush=True)


if __name__ == "__main__":
    main()
