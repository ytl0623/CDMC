#!/bin/bash
# CDMC 自動化流程: UART 接收 → SPI 燒錄 → Flash 讀回 → 產生 BMP

WORK_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$WORK_DIR"

BIN_FILE="$WORK_DIR/test.bin"
FLASH_BIN="$WORK_DIR/flash_readback.bin"
BMP_OUT="$WORK_DIR/bmp"
LOG="$WORK_DIR/pipeline_$(date +%Y%m%d_%H%M%S).log"
BIN_SIZE_EXPECT=3096072
# BIN_SIZE_EXPECT=4621932

# 必須 sudo (FT4222 需要)
if [ "$EUID" -ne 0 ]; then
    echo "[ERROR] 需要 sudo 執行: sudo $0"
    exit 1
fi

# 三個執行檔都在 ?
SPI_BIN="SPI_Write"
if [ ! -x "$WORK_DIR/$SPI_BIN" ] && [ -x "$WORK_DIR/SPIwrite" ]; then
    SPI_BIN="SPIwrite"
fi

for f in uart "$SPI_BIN" cdmc_bin_to_bmp; do
    if [ ! -x "$WORK_DIR/$f" ]; then
        echo "[ERROR] 找不到或無執行權限: $f"
        exit 1
    fi
done

echo "===== CDMC Auto Pipeline =====" | tee "$LOG"
date | tee -a "$LOG"

# ---------- Step 1: 清理 ----------
echo -e "\n[1/4] 清理舊檔..." | tee -a "$LOG"
rm -f "$BIN_FILE" "$FLASH_BIN"
rm -rf "$BMP_OUT"
mkdir -p "$BMP_OUT"

# ---------- Step 2: UART 接收 ----------
echo -e "\n[2/4] UART 接收 test.bin..." | tee -a "$LOG"
"$WORK_DIR/uart" 2>&1 | tee -a "$LOG"
UART_RC=${PIPESTATUS[0]}
if [ $UART_RC -ne 0 ]; then
    echo "[FATAL] UART 接收失敗 (rc=$UART_RC)" | tee -a "$LOG"
    exit 2
fi
ACTUAL_SIZE=$(stat -c%s "$BIN_FILE" 2>/dev/null || echo 0)
if [ "$ACTUAL_SIZE" != "$BIN_SIZE_EXPECT" ]; then
    echo "[FATAL] test.bin 大小不符: $ACTUAL_SIZE / $BIN_SIZE_EXPECT" | tee -a "$LOG"
    exit 2
fi
echo "[OK] 收到 $ACTUAL_SIZE bytes" | tee -a "$LOG"

# ---------- Step 3: SPI 燒錄 ----------
echo -e "\n[3/4] SPI Flash 燒錄..." | tee -a "$LOG"
"$WORK_DIR/$SPI_BIN" "$BIN_FILE" 2>&1 | tee -a "$LOG"
SPI_RC=${PIPESTATUS[0]}
if [ $SPI_RC -ne 0 ]; then
    echo "[FATAL] SPI 燒錄/驗證失敗 (rc=$SPI_RC)" | tee -a "$LOG"
    exit 3
fi

# 等 FT4222 釋放
sleep 1

# ---------- Step 4: Flash 讀回 + 產 BMP ----------
echo -e "\n[4/4] Flash 讀回 + 渲染 BMP..." | tee -a "$LOG"
"$WORK_DIR/cdmc_bin_to_bmp" --flash "$BMP_OUT" \
    --save-bin "$FLASH_BIN" 2>&1 | tee -a "$LOG"
CDMC_RC=${PIPESTATUS[0]}
if [ $CDMC_RC -ne 0 ]; then
    echo "[FATAL] CDMC 處理失敗 (rc=$CDMC_RC)" | tee -a "$LOG"
    exit 4
fi

# ---------- 端對端驗證 ----------
echo -e "\n[VERIFY] 比對 UART 收到 vs Flash 讀回的前 $BIN_SIZE_EXPECT bytes..." | tee -a "$LOG"
if cmp -n "$BIN_SIZE_EXPECT" "$BIN_FILE" "$FLASH_BIN" 2>&1 | tee -a "$LOG"; then
    echo "[PASS] 端對端資料一致" | tee -a "$LOG"
    E2E_OK=1
else
    echo "[FAIL] UART 收到 ≠ Flash 讀回" | tee -a "$LOG"
    E2E_OK=0
fi

# 還原檔案擁有者
if [ -n "$SUDO_USER" ]; then
    chown -R "$SUDO_USER:$SUDO_USER" "$BMP_OUT" "$BIN_FILE" "$FLASH_BIN" "$LOG" 2>/dev/null
fi

echo -e "\n===== 完成 =====" | tee -a "$LOG"
echo "BMP 輸出: $BMP_OUT ($(ls "$BMP_OUT" | wc -l) files)" | tee -a "$LOG"
echo "Log     : $LOG"

[ "$E2E_OK" = "1" ] && exit 0 || exit 5