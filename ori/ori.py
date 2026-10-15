import os
import struct

# ===== 參數 =====
WIDTH, HEIGHT = 1036, 660
GRAYS = [24, 32, 64, 96, 128, 192, 224, 255]
MODE = "solid"          # "solid" 或 "bar"
OUT_DIR = "./" + str(WIDTH) + "x" + str(HEIGHT)

# R, G, B 三通道的開關遮罩
CHANNELS = {
    "R": (1, 0, 0),
    "G": (0, 1, 0),
    "B": (0, 0, 1),
    "W": (1, 1, 1),
}


def write_bmp(path, width, height, row_pixels):
    """row_pixels: 一列的 [(r,g,b), ...]，長度為 width；所有列相同。"""
    row_raw = b"".join(bytes((b, g, r)) for (r, g, b) in row_pixels)
    padding = b"\x00" * ((4 - (width * 3) % 4) % 4)
    row = row_raw + padding
    image_size = len(row) * height
    file_size = 54 + image_size

    with open(path, "wb") as f:
        # BITMAPFILEHEADER (14 bytes)
        f.write(struct.pack("<2sIHHI", b"BM", file_size, 0, 0, 54))
        # BITMAPINFOHEADER (40 bytes)
        f.write(struct.pack("<IiiHHIIiiII",
                            40,          # 標頭大小
                            width,
                            height,      # 正值 = bottom-up
                            1,           # planes
                            24,          # bit count
                            0,           # BI_RGB 不壓縮
                            image_size,
                            2835, 2835,  # 約 72 DPI
                            0, 0))
        f.write(row * height)


def make_solid(level, mask):
    r, g, b = (level * m for m in mask)
    return [(r, g, b)] * WIDTH


def make_bar(level):
    seq = ["R", "G", "B", "W"]
    row = []
    for i in range(WIDTH):
        name = seq[min(i * 4 // WIDTH, 3)]
        r, g, b = (level * m for m in CHANNELS[name])
        row.append((r, g, b))
    return row


os.makedirs(OUT_DIR, exist_ok=True)

for level in GRAYS:
    if MODE == "solid":
        for name, mask in CHANNELS.items():
            path = os.path.join(OUT_DIR, f"{name}{level:d}.bmp")
            write_bmp(path, WIDTH, HEIGHT, make_solid(level, mask))
            print("產生:", path)
    else:
        path = os.path.join(OUT_DIR, f"RGBW_bar_{level:d}.bmp")
        write_bmp(path, WIDTH, HEIGHT, make_bar(level))
        print("產生:", path)