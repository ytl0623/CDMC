import cv2
import numpy as np
import os
import math

def calculate_psnr(img1, img2):
    """計算兩張圖片的 PSNR (Peak Signal-to-Noise Ratio)"""
    # 確保兩張圖片尺寸與通道數相同
    if img1.shape != img2.shape:
        raise ValueError("圖片大小或格式不一致，無法計算 PSNR")
    
    # 計算 MSE (均方誤差)
    mse = np.mean((img1.astype(np.float64) - img2.astype(np.float64)) ** 2)
    
    # 如果 MSE 為 0，代表兩張圖片完全相同
    if mse == 0:
        return float('inf')
        
    # 計算 PSNR (假設 8-bit 影像，最大像素值為 255)
    max_pixel = 255.0
    psnr = 20 * math.log10(max_pixel / math.sqrt(mse))
    return psnr

def main():
    # 設定資料夾相對路徑 (請確保在正確的工作目錄下執行腳本)
    dir_bmpout = r"./BMPout"
    dir_cdmc = r"./CDMC"
    print(dir_bmpout)
    print(dir_cdmc)
    print("\n")

    # 指定要計算的數值與顏色前綴
    values = [20, 32, 64, 96, 128, 192, 224]
    
    # 若您也需要比對 R、G、W，可以將列表改為 ['B', 'G', 'R', 'W']
    colors = ['G'] 

    # 印出表格標頭
    print(f"{'BMPout 檔案':<15} | {'CDMC 檔案':<25} | {'PSNR (dB)':<10}")
    print("-" * 60)

    for color in colors:
        for val in values:
            # 組合 BMPout 資料夾的檔名 (例如: B32.bmp)
            file1_name = f"{color}{val}.bmp"
            
            # 組合 CDMC 資料夾的檔名，使用 zfill(3) 將數字補齊三位數 (例如: CDMC_render_B_g032.bmp)
            file2_name = f"CDMC_render_{color}_g{str(val).zfill(3)}.bmp"
            
            path1 = os.path.join(dir_bmpout, file1_name)
            path2 = os.path.join(dir_cdmc, file2_name)
            
            # 檢查兩個檔案是否都存在
            if os.path.exists(path1) and os.path.exists(path2):
                # 讀取圖片 (預設讀取為 BGR 格式)
                img1 = cv2.imread(path1)
                img2 = cv2.imread(path2)
                
                try:
                    psnr_value = calculate_psnr(img1, img2)
                    print(f"{file1_name:<15} | {file2_name:<25} | {psnr_value:.4f}")
                except Exception as e:
                    print(f"{file1_name:<15} | {file2_name:<25} | 錯誤: {e}")
            else:
                # 提示缺少的檔案
                missing = []
                if not os.path.exists(path1): missing.append(file1_name)
                if not os.path.exists(path2): missing.append(file2_name)
                print(f"[{color}{val} 略過] 找不到檔案: {', '.join(missing)}")

if __name__ == "__main__":
    main()