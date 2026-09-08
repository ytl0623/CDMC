#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
xlsx -> BMP  (1036 x 660, 24-bit)

MODE 1 : 原樣輸出（可選鏡像）
MODE 2 : 依 UDC 半徑，在面板正中心 (518, 330) 畫一顆相同大小的圓
MODE 3 : UDC 區域顯示白色十字線，其餘全黑
"""

import numpy as np
from openpyxl import load_workbook
from PIL import Image
from scipy import ndimage

SRC   = "1.bmp.xlsx"
SHEET = "Sheet1"
W, H  = 1036, 660
CX, CY = 518, 330

MODE = 2
DST  = {1: "1.bmp", 2: "2.bmp", 3: "3.bmp"}

FLIP_LR = True
FLIP_UD = True

UDC_VALUES   = (0, 2)
LARGEST_ONLY = True
MIN_AREA     = 50

# ---- 模式 2 參數 ----
FLIP_MODE2    = True
CIRCLE_FILL   = True            # True = 實心圓，False = 只畫圓環
RING_WIDTH    = 3               # CIRCLE_FILL=False 時的環厚度
CIRCLE_COLOR  = (255, 255, 255) # 圓的顏色
MODE2_BG      = (0, 0, 0)       # 背景色
RADIUS_MODE   = "bbox"          # "area" = 由面積推算, "bbox" = 取 bbox 半寬高
RADIUS_OFFSET = 0               # 半徑微調（像素），可正可負

# ---- 模式 3 參數 ----
FLIP_MODE3  = True
CROSS_WIDTH = 1
CROSS_FULL  = True
CROSS_LEN   = 60


def load_grid(path, sheet=SHEET):
    wb = load_workbook(path, data_only=True, read_only=True)
    ws = wb[sheet]
    rows = []
    for row in ws.iter_rows(values_only=True):
        if all(c is None for c in row):
            continue
        rows.append([int(c) if isinstance(c, (int, float)) else 0 for c in row])
    wb.close()
    if not rows:
        raise ValueError(f"工作表 {sheet} 沒有讀到資料")
    width = max(len(r) for r in rows)
    for r in rows:
        r.extend([0] * (width - len(r)))
    return np.array(rows, dtype=np.int16)


def to_gray(grid):
    return np.where(grid == 1, 0, 255).astype(np.uint8)


def fit_panel(arr):
    if arr.shape == (H, W):
        return arr
    print(f"※ 尺寸 {arr.shape[1]}x{arr.shape[0]} 與面板不符，縮放至 {W}x{H}")
    return np.array(Image.fromarray(arr).resize((W, H), Image.NEAREST))


def udc_mask(grid):
    m = np.isin(grid, UDC_VALUES).astype(np.uint8) * 255
    return fit_panel(m) > 127


def pick_udc(grid, flip_lr=False, flip_ud=False):
    """取出 UDC 遮罩（已濾除雜訊區域），回傳 mask"""
    if flip_lr:
        grid = np.fliplr(grid)
    if flip_ud:
        grid = np.flipud(grid)

    mask = udc_mask(grid)
    if not mask.any():
        raise ValueError(f"找不到數值屬於 {UDC_VALUES} 的 UDC 區域")

    lab, n = ndimage.label(mask)
    sizes = ndimage.sum(mask, lab, range(1, n + 1))
    print(f"UDC 連通區域數：{n}")
    for i, sl in enumerate(ndimage.find_objects(lab), 1):
        w = sl[1].stop - sl[1].start
        h = sl[0].stop - sl[0].start
        print(f"  #{i}: X {sl[1].start}~{sl[1].stop - 1}, "
              f"Y {sl[0].start}~{sl[0].stop - 1}, {w}x{h}, "
              f"{int(sizes[i - 1])} px")

    if LARGEST_ONLY and n > 1:
        keep = int(np.argmax(sizes)) + 1
        print(f"→ 取最大區域 #{keep}（{int(sizes.max())} px）")
        mask = (lab == keep)
    elif MIN_AREA > 0 and n > 1:
        keep = [i + 1 for i, s in enumerate(sizes) if s >= MIN_AREA]
        print(f"→ 保留面積 >= {MIN_AREA} 的區域：{keep}")
        mask = np.isin(lab, keep)

    return mask


# ------------------------------------------------------------------ 模式 2
def measure_radius(mask):
    """量測 UDC 半徑"""
    ys, xs = np.nonzero(mask)
    x0, x1 = xs.min(), xs.max() + 1
    y0, y1 = ys.min(), ys.max() + 1
    bw, bh = x1 - x0, y1 - y0
    area = int(mask.sum())

    r_area = np.sqrt(area / np.pi)          # 由面積回推等效半徑
    r_bbox = (bw + bh) / 4.0                # bbox 寬高平均的一半

    print(f"UDC bbox：X {x0}~{x1 - 1}, Y {y0}~{y1 - 1} → {bw} x {bh}")
    print(f"UDC 面積：{area} px")
    print(f"半徑（面積法）：{r_area:.2f}　半徑（bbox 法）：{r_bbox:.2f}")
    print(f"圓度檢查：bbox 寬高比 {bw / bh:.3f}（越接近 1 越圓）")

    r = r_area if RADIUS_MODE == "area" else r_bbox
    r = int(round(r)) + RADIUS_OFFSET
    print(f"採用半徑（{RADIUS_MODE}）：{r} px　直徑：{r * 2} px")
    return r


def draw_center_circle(grid, flip_lr=False, flip_ud=False):
    """在面板正中心畫一顆與 UDC 同半徑的圓"""
    mask = pick_udc(grid, flip_lr, flip_ud)
    r = measure_radius(mask)

    if r <= 0:
        raise ValueError(f"半徑計算結果為 {r}，請檢查 RADIUS_OFFSET")
    if CX - r < 0 or CX + r > W or CY - r < 0 or CY + r > H:
        print(f"※ 警告：圓超出面板範圍，將被裁切")

    # 以 (CX, CY) 為心產生圓遮罩
    yy, xx = np.ogrid[:H, :W]
    dist2 = (xx - CX) ** 2 + (yy - CY) ** 2

    if CIRCLE_FILL:
        circle = dist2 <= r * r
    else:
        r_in = max(0, r - RING_WIDTH)
        circle = (dist2 <= r * r) & (dist2 >= r_in * r_in)

    out = np.zeros((H, W, 3), dtype=np.uint8)
    out[:] = MODE2_BG
    out[circle] = CIRCLE_COLOR

    print(f"圓心：({CX}, {CY})　半徑：{r}　"
          f"{'實心' if CIRCLE_FILL else f'環寬 {RING_WIDTH}'}")
    print(f"圓的像素數：{int(circle.sum())}（UDC 原始 {int(mask.sum())}）")
    return out


# ------------------------------------------------------------------ 模式 3
def draw_udc_cross(grid, flip_lr=False, flip_ud=False):
    mask = pick_udc(grid, flip_lr, flip_ud)

    ys, xs = np.nonzero(mask)
    x0, x1 = xs.min(), xs.max() + 1
    y0, y1 = ys.min(), ys.max() + 1
    cx, cy = int(round(xs.mean())), int(round(ys.mean()))

    if not mask[cy, cx]:
        bx, by = (x0 + x1) // 2, (y0 + y1) // 2
        print(f"※ 質心 ({cx}, {cy}) 不在 UDC 內，改用 bbox 中心 ({bx}, {by})")
        cx, cy = bx, by

    print(f"UDC 範圍：X {x0}~{x1 - 1}, Y {y0}~{y1 - 1} → {x1 - x0} x {y1 - y0}")
    print(f"十字中心：({cx}, {cy})　面板中心：({CX}, {CY})"
          f"　偏移：({cx - CX}, {cy - CY})")

    cross = np.zeros((H, W), dtype=bool)
    hw = CROSS_WIDTH // 2
    ry0, ry1 = max(0, cy - hw), min(H, cy - hw + CROSS_WIDTH)
    rx0, rx1 = max(0, cx - hw), min(W, cx - hw + CROSS_WIDTH)

    if CROSS_FULL:
        hx0, hx1, vy0, vy1 = x0, x1, y0, y1
    else:
        hx0, hx1 = max(0, cx - CROSS_LEN), min(W, cx + CROSS_LEN + 1)
        vy0, vy1 = max(0, cy - CROSS_LEN), min(H, cy + CROSS_LEN + 1)

    cross[ry0:ry1, hx0:hx1] = True
    cross[vy0:vy1, rx0:rx1] = True
    cross &= mask

    out = np.zeros((H, W, 3), dtype=np.uint8)
    out[cross] = (255, 255, 255)
    print(f"十字線像素數：{int(cross.sum())}")
    return out


# ------------------------------------------------------------------ 主流程
def main():
    grid = load_grid(SRC)
    uniq, cnt = np.unique(grid, return_counts=True)
    print(f"原始格子尺寸：{grid.shape[1]} 欄 x {grid.shape[0]} 列")
    print(f"數值分布：{dict(zip(uniq.tolist(), cnt.tolist()))}")
    print(f"執行模式：{MODE}　面板中心：({CX}, {CY})")

    if MODE == 1:
        gray = to_gray(grid)
        if FLIP_LR:
            gray = np.fliplr(gray)
        if FLIP_UD:
            gray = np.flipud(gray)
        rgb = np.stack([fit_panel(gray)] * 3, axis=-1)
    elif MODE == 2:
        rgb = draw_center_circle(grid, FLIP_MODE2, FLIP_UD)
    elif MODE == 3:
        rgb = draw_udc_cross(grid, FLIP_MODE3, FLIP_UD)
    else:
        raise ValueError("MODE 只能是 1、2 或 3")

    Image.fromarray(rgb).save(DST[MODE])
    print(f"已輸出 {DST[MODE]}（{W} x {H}, 24-bit）")


if __name__ == "__main__":
    main()