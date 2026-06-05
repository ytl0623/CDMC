import cv2
import numpy as np
import os
import math

def calculate_psnr(img1, img2):
    """計算兩張圖片的 PSNR (Peak Signal-to-Noise Ratio)"""
    if img1.shape != img2.shape:
        raise ValueError("圖片大小或格式不一致，無法計算 PSNR")

    mse = np.mean((img1.astype(np.float64) - img2.astype(np.float64)) ** 2)
    if mse == 0:
        return float('inf')

    max_pixel = 255.0
    psnr = 20 * math.log10(max_pixel / math.sqrt(mse))
    return psnr

def main():
    dir_bmpout = r"../TEST3_1036_660"
    dir_cdmc = r"./bmp"

    values = [20, 32, 64, 96, 128, 192, 224]
    colors = ['R', 'G', 'B']   # ← RGB 一起測

    # 印出表格標頭
    print(f"{'BMPout 檔案':<15} | {'CDMC 檔案':<30} | {'PSNR (dB)':<10}")
    print("-" * 65)

    # 用 dict 存每個顏色的所有 PSNR,後面算平均
    psnr_by_color = {c: [] for c in colors}

    for color in colors:
        for val in values:
            file1_name = f"{color}{val}.bmp"
            file2_name = f"CDMC_render_{color}_g{str(val).zfill(3)}.bmp"

            path1 = os.path.join(dir_bmpout, file1_name)
            path2 = os.path.join(dir_cdmc, file2_name)

            if os.path.exists(path1) and os.path.exists(path2):
                img1 = cv2.imread(path1)
                img2 = cv2.imread(path2)

                try:
                    psnr_value = calculate_psnr(img1, img2)
                    psnr_by_color[color].append(psnr_value)
                    print(f"{file1_name:<15} | {file2_name:<30} | {psnr_value:.4f}")
                except Exception as e:
                    print(f"{file1_name:<15} | {file2_name:<30} | 錯誤: {e}")
            else:
                missing = []
                if not os.path.exists(path1): missing.append(file1_name)
                if not os.path.exists(path2): missing.append(file2_name)
                print(f"[{color}{val} 略過] 找不到檔案: {', '.join(missing)}")

        # 每個顏色跑完後印一條分隔線
        print("-" * 65)

    # ===== 平均 PSNR 摘要 =====
    print("\n=========== 平均 PSNR (per channel) ===========")
    all_values = []
    for color in colors:
        vals = [v for v in psnr_by_color[color] if v != float('inf')]
        if vals:
            avg = sum(vals) / len(vals)
            print(f"  {color} : {avg:.4f} dB  (n={len(vals)})")
            all_values.extend(vals)
        else:
            print(f"  {color} : 無有效資料")

    if all_values:
        overall = sum(all_values) / len(all_values)
        print(f"  ALL: {overall:.4f} dB  (n={len(all_values)})")
    print("=" * 47)

if __name__ == "__main__":
    main()