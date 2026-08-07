#!/usr/bin/env python3
# cdmc_uart_recv.py  —  跑在 NX2:接收更新 → 解壓 → 執行 cdmc.sh
#   sudo python3 cdmc_uart_recv.py --port /dev/ttyUSB0 --baud 3000000

import serial, struct, zlib, os, io, zipfile, subprocess, argparse

SYNC0, SYNC1 = 0xAA, 0x55
T_META, T_DATA, T_END, T_ACK, T_NAK = 0x01, 0x02, 0x03, 0x06, 0x15

def read_exact(ser, n):
    buf = bytearray()
    while len(buf) < n:
        c = ser.read(n - len(buf))
        if not c: raise TimeoutError()
        buf += c
    return bytes(buf)

def read_frame(ser):
    while True:                       # 找 SYNC
        b = ser.read(1)
        if not b: raise TimeoutError()
        if b[0] != SYNC0: continue
        b = ser.read(1)
        if not b: raise TimeoutError()
        if b[0] == SYNC1: break
    typ = read_exact(ser, 1)[0]
    seq = struct.unpack('<i', read_exact(ser, 4))[0]
    ln  = struct.unpack('<i', read_exact(ser, 4))[0]
    payload = read_exact(ser, ln) if ln > 0 else b''
    crc = struct.unpack('<I', read_exact(ser, 4))[0]
    ok = (zlib.crc32(payload) & 0xFFFFFFFF) == crc
    return typ, seq, payload, ok

def send_ack(ser, typ, seq):
    ser.write(bytes([SYNC0, SYNC1, typ]) + struct.pack('<i', seq)); ser.flush()

def apply_update(zip_bytes, dst, script):
    import tempfile, shutil
    print(f"[recv] 解壓 ...")
    with tempfile.TemporaryDirectory() as tmp:
        with zipfile.ZipFile(io.BytesIO(zip_bytes)) as z:
            z.extractall(tmp)

        # 若 zip 只含單一最外層資料夾,就進到那層當作真正的根
        entries = [e for e in os.listdir(tmp) if not e.startswith('__MACOSX')]
        root = tmp
        if len(entries) == 1 and os.path.isdir(os.path.join(tmp, entries[0])):
            root = os.path.join(tmp, entries[0])

        os.makedirs(dst, exist_ok=True)
        for name in os.listdir(root):
            s = os.path.join(root, name)
            d = os.path.join(dst, name)
            if os.path.isdir(s):
                shutil.copytree(s, d, dirs_exist_ok=True)   # Python 3.8+
            else:
                shutil.copy2(s, d)

    sh = os.path.join(dst, script)
    if os.path.exists(sh):
        os.chmod(sh, 0o755)
        print(f"[recv] 執行 {sh} ...")
        subprocess.run(['sudo', 'bash', sh], cwd=dst, check=False, timeout=120)
    else:
        print(f"[WARN] 找不到 {sh},略過。")
    print("[recv] 更新完成。")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', default='/dev/ttyUSB0')
    ap.add_argument('--baud', type=int, default=115200)
    ap.add_argument('--script', default='cdmc.sh')
    a = ap.parse_args()

    ser = serial.Serial(a.port, a.baud, timeout=3)
    print(f"[recv] listening on {a.port} @ {a.baud}")

    file_crc = 0; dst = "/home/auo/Desktop/CDMC/one_SPI"
    data = bytearray(); next_seq = 0

    while True:
        try:
            typ, seq, payload, ok = read_frame(ser)
        except TimeoutError:
            continue
        if not ok:
            send_ack(ser, T_NAK, seq); continue

        if typ == T_META:
            s = payload.decode('utf-8').split('|')
            file_crc = int(s[2], 16); dst = s[3]
            data = bytearray(); next_seq = 0
            print(f"[recv] META size={s[0]} chunks={s[1]} dst={dst}")
            send_ack(ser, T_ACK, seq)

        elif typ == T_DATA:
            if seq == next_seq:
                data += payload; next_seq += 1; send_ack(ser, T_ACK, seq)
            elif seq < next_seq:          # 重複包(前次 ACK 掉了)→ 再 ACK
                send_ack(ser, T_ACK, seq)
            else:
                send_ack(ser, T_NAK, seq)

        elif typ == T_END:
            send_ack(ser, T_ACK, seq)
            print(f"[recv] END, got {len(data)} bytes")
            if (zlib.crc32(data) & 0xFFFFFFFF) != file_crc:
                print("[ERR] 整檔 CRC 不符,放棄。"); continue
            apply_update(bytes(data), dst, a.script)

if __name__ == '__main__':
    main()