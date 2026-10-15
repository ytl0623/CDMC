"""
S06.py - 測試圖片產生器

用法:
    python S06.py                  # 預設執行 case1 (雙片 1320x1036)
    python S06.py --case 1         # 指定 case 1
    python S06.py --case 2         # 指定 case 2 (4 黑 4 白 垂直線)
    python S06.py --single         # 輸出單片 1036x660
"""
import argparse
from PIL import Image, ImageDraw


def combine_dual_panel(img_src: Image.Image) -> Image.Image:
    """將 1036x660 單片圖依雙片光學配置 (上片 CW 90°, 下片 CW 270°) 拼接成 1320x1036"""
    left_part = img_src.transpose(Image.Transpose.ROTATE_270)  # CW 90°
    right_part = img_src.transpose(Image.Transpose.ROTATE_90)  # CW 270°
    combined = Image.new("RGB", (1320, 1036))
    combined.paste(left_part, (0, 0))
    combined.paste(right_part, (660, 0))
    return combined


def case1(out_path="case1.bmp", width=1036, height=660, box=100, filled=True, dual=True):
    """產生 width x height 全白圖片,正中央放一個 box x box 的黑色方框。

    filled=True  -> 實心黑色方塊
    filled=False -> 只有黑色外框(線寬 1px)
    """
    img = Image.new("RGB", (width, height), (255, 255, 255))
    draw = ImageDraw.Draw(img)

    left = (width - box) // 2
    top = (height - box) // 2
    right = left + box - 1   # PIL 的座標包含終點,所以減 1 才是剛好 box 像素
    bottom = top + box - 1

    if filled:
        draw.rectangle([left, top, right, bottom], fill=(0, 0, 0))
    else:
        draw.rectangle([left, top, right, bottom], outline=(0, 0, 0), width=1)

    if dual:
        img = combine_dual_panel(img)
        img.save(out_path, format="BMP")
        print(f"[case1] 已輸出雙片 {out_path}  尺寸 1320x1036 (由兩張 1036x660 組合)")
    else:
        img.save(out_path, format="BMP")
        print(f"[case1] 已輸出單片 {out_path}  尺寸 {width}x{height}  "
              f"方框位置 x:{left}~{right}, y:{top}~{bottom}")
    return img


def case2(out_path="case2.bmp", width=1036, height=660, black=4, white=4, dual=True):
    """產生 width x height 垂直線(V-line)圖:
    從最左邊 x=0 開始,black 個像素黑、white 個像素白,左右交替重複到右邊。
    """
    img = Image.new("RGB", (width, height), (255, 255, 255))
    draw = ImageDraw.Draw(img)

    period = black + white
    for x in range(0, width, period):
        x_end = min(x + black, width) - 1   # 包含終點,最後一組若超出寬度就截掉
        draw.rectangle([x, 0, x_end, height - 1], fill=(0, 0, 0))

    if dual:
        img = combine_dual_panel(img)
        img.save(out_path, format="BMP")
        print(f"[case2] 已輸出雙片 {out_path}  尺寸 1320x1036 (由兩張 1036x660 組合)")
    else:
        img.save(out_path, format="BMP")
        print(f"[case2] 已輸出單片 {out_path}  尺寸 {width}x{height}  "
              f"{black} 黑 {white} 白 垂直線,週期 {period} px")
    return img


CASES = {
    1: case1,
    2: case2,
}


def main():
    parser = argparse.ArgumentParser(description="S06 測試圖片產生器")
    parser.add_argument("--case", type=int, default=1, choices=CASES.keys(),
                        help="要執行的 case 編號")
    parser.add_argument("--single", action="store_true",
                        help="輸出單片 1036x660 (預設為雙片 1320x1036)")
    args = parser.parse_args()
    CASES[args.case](dual=not args.single)


if __name__ == "__main__":
    main()