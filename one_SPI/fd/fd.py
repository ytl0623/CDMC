import struct, os

W, H = 1320, 1036
OUT = "./"
os.makedirs(OUT, exist_ok=True)

row_bytes = W * 3
pad = (4 - row_bytes % 4) % 4          # 1320*3=3960，剛好 4 的倍數，pad=0
img_size = (row_bytes + pad) * H

def write_bmp(path, rows):
    """rows[0] 為最底列（BMP 預設 bottom-up）"""
    with open(path, "wb") as f:
        f.write(b"BM")
        f.write(struct.pack("<IHHI", 14 + 40 + img_size, 0, 0, 54))
        f.write(struct.pack("<IiiHHIIiiII", 40, W, H, 1, 24, 0,
                            img_size, 2835, 2835, 0, 0))
        for r in rows:
            f.write(r)
            if pad:
                f.write(b"\x00" * pad)

def solid(r, g, b):                     # 注意 BMP 是 BGR 排列
    return [bytes((b, g, r)) * W] * H

patterns = {
    "W000": solid(0, 0, 0),
    "W010": solid(10, 10, 10),
    "W031": solid(31, 31, 31),
    "W063": solid(63, 63, 63),
    "W255": solid(255, 255, 255),
    "R255": solid(255, 0, 0),
    "G255": solid(0, 255, 0),
    "B255": solid(0, 0, 255),
}

# 灰階漸層：最底列 W0 → 最頂列 W255
ramp = []
for y in range(H):
    v = round(y * 255 / (H - 1))
    ramp.append(bytes((v, v, v)) * W)
patterns["GrayRamp_B0_T255"] = ramp

for name, rows in patterns.items():
    write_bmp(os.path.join(OUT, name + ".bmp"), rows)
    print("saved", name + ".bmp")