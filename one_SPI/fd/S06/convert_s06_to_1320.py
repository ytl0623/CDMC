#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
convert_s06_to_1320.py - S06 測試圖片雙片拼接轉換器

功能:
    將 S06 資料夾內的 1036x660 單片圖片，組合成 1320x1036 的雙片全螢幕測試圖 (BMP 24-bit)。
"""

import os
import glob
from PIL import Image

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
S06_DIR = SCRIPT_DIR
BACKUP_DIR = os.path.join(os.path.dirname(SCRIPT_DIR), "S06_1036x660")


def combine_dual_panel(img_src: Image.Image) -> Image.Image:
    """
    將單片 1036x660 測試圖組合成 1320x1036 雙片測試圖:
      - 左半部 (660x1036): 上面面板，順時針旋轉 90° (PIL ROTATE_270)
      - 右半部 (660x1036): 下面面板，順時針旋轉 270° (PIL ROTATE_90)
    """
    if img_src.size != (1036, 660):
        # 若已經是 1320x1036 則跳過
        if img_src.size == (1320, 1036):
            return img_src
        raise ValueError(f"來源圖片尺寸非 1036x660: {img_src.size}")

    # PIL 的 ROTATE_270 為順時針 90 度
    left_part = img_src.transpose(Image.Transpose.ROTATE_270)
    # PIL 的 ROTATE_90 為順時針 270 度 (逆時針 90 度)
    right_part = img_src.transpose(Image.Transpose.ROTATE_90)

    combined = Image.new("RGB", (1320, 1036))
    combined.paste(left_part, (0, 0))
    combined.paste(right_part, (660, 0))
    return combined


def process_all_bmps():
    os.makedirs(BACKUP_DIR, exist_ok=True)
    bmp_files = sorted(glob.glob(os.path.join(S06_DIR, "*.bmp")))

    if not bmp_files:
        print(f"[提示] 在 {S06_DIR} 找不到任何 BMP 檔案")
        return

    print(f"=== 開始轉換 S06 資料夾內圖片 (共 {len(bmp_files)} 張) 為 1320x1036 ===")

    converted_count = 0
    for path in bmp_files:
        fname = os.path.basename(path)
        backup_path = os.path.join(BACKUP_DIR, fname)

        # 備份原始檔案 (若備份區尚未存在)
        if not os.path.exists(backup_path):
            with open(path, "rb") as rf, open(backup_path, "wb") as wf:
                wf.write(rf.read())

        # 開啟原圖 (優先從備份讀取以防重複執行)
        source_to_read = backup_path if os.path.exists(backup_path) else path
        with Image.open(source_to_read) as im:
            im_rgb = im.convert("RGB")
            if im_rgb.size == (1320, 1036):
                print(f"  [跳過] {fname} 已經是 1320x1036")
                continue

            out_im = combine_dual_panel(im_rgb)
            out_im.save(path, format="BMP")
            print(f"  [完成] {fname:<10} 1036x660 -> 1320x1036 (大小: {os.path.getsize(path):,} bytes)")
            converted_count += 1

    print(f"=== 轉換完成！成功處理 {converted_count} 張圖片 ===")
    print(f"原始 1036x660 圖片已安全備份至: {BACKUP_DIR}")


if __name__ == "__main__":
    process_all_bmps()
