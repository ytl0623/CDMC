#!/bin/bash

# sudo ./auto_pipeline.sh

# set -e  # 已依需求取消 set -e，避免中途非致命失敗導致腳本中止與畫面中斷

CDMC_DIR="/home/auo/Desktop/CDMC/one_SPI"
DEMO_DIR="/home/auo/Desktop/Demo/X11_GPU_to_DP"
CONFIG_FILE="${DEMO_DIR}/config.csv"
CONVERT_BIN="${CDMC_DIR}/bin_to_demura_bmp"
CONVERT_LOG="${CDMC_DIR}/bin_to_demura_bmp.log"

LOG_PREFIX="[AutoPipeline $(date +'%T')]"

# 啟動 run_demo.sh 函式，確保畫面主程式必定運作
start_demo_app() {
    cd "$DEMO_DIR"
    if ! pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
        echo "${LOG_PREFIX} 正在啟動 ./run_demo.sh 確保畫面輸出..."
        nohup ./run_demo.sh > /dev/null 2>&1 &
        disown 2>/dev/null || true
        sleep 2
    else
        echo "${LOG_PREFIX} 偵測到 X11_GPU_cal_DP_module 已在運行中。"
    fi
}

# 防呆兜底：若中途出錯退出，確保重啟 run_demo.sh 恢復畫面
cleanup_on_exit() {
    trap - EXIT INT TERM  # 解除 trap，防止重複執行
    if ! pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
        echo "${LOG_PREFIX} [防呆機制] 偵測到 X11_GPU_cal_DP_module 未運行，正在重啟 run_demo.sh 恢復畫面..."
        start_demo_app
    fi
}
trap cleanup_on_exit EXIT INT TERM

echo "${LOG_PREFIX} === 啟動跨目錄自動化校正流程 ==="

if [ ! -f "$CONFIG_FILE" ]; then
    echo "${LOG_PREFIX} [錯誤] 找不到設定檔: $CONFIG_FILE"
    start_demo_app
    exit 0
fi

WIDTH=$(awk -F',' '/^panel_width/{print $2}' "$CONFIG_FILE" | tr -d ' \r\n\t')
HEIGHT=$(awk -F',' '/^panel_height/{print $2}' "$CONFIG_FILE" | tr -d ' \r\n\t')
echo "${LOG_PREFIX} 偵測到面板目標解析度: ${WIDTH} x ${HEIGHT}"

# 1. 關閉舊主程式
if pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
    echo "${LOG_PREFIX} 偵測到舊的 X11_GPU_cal_DP_module 運行中，正在關閉..."
    sudo pkill -2 X11_GPU_cal_DP_module || sudo killall -9 X11_GPU_cal_DP_module 2>/dev/null || true
    sleep 1
fi

cd "$CDMC_DIR"

TARGET_DIR=""

# 2. 執行 Flash 讀取與產生補償圖
if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
    BIN_L="${CDMC_DIR}/test_LEFT.bin"
    BIN_R="${CDMC_DIR}/test_RIGHT.bin"
    TARGET_DIR="${DEMO_DIR}/combined"
    LEFT_TMP_DIR="${DEMO_DIR}/left"
    RIGHT_TMP_DIR="${DEMO_DIR}/right"

    echo "${LOG_PREFIX} [雙片模式 1320x1036] 執行 SPI 平行讀取雙面板 Flash..."
    if sudo ./SPI_Read --all; then
        echo "${LOG_PREFIX} 開始解析 BIN 並執行 90°/270° 旋轉拼接產出 28 張補償圖 (log: ${CONVERT_LOG})..."
        if [ -x "$CONVERT_BIN" ]; then
            "$CONVERT_BIN" dual "$BIN_L" "$BIN_R" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR" "$TARGET_DIR" 2>&1 | tee "$CONVERT_LOG"
        else
            echo "${LOG_PREFIX} [錯誤] 找不到可執行檔: $CONVERT_BIN"
        fi
    else
        echo "${LOG_PREFIX} [警告] SPI_Read 讀取失敗，略過產生補償圖，沿用現有補償圖以確保畫面顯示"
    fi

elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
    BIN_S="${CDMC_DIR}/test.bin"
    TARGET_DIR="${DEMO_DIR}/single"

    echo "${LOG_PREFIX} [單片模式 1036x660] 執行 SPI 讀取單片面板 Flash..."
    if sudo ./SPI_Read --panel 0 --out test.bin; then
        echo "${LOG_PREFIX} 開始解析單片 BIN 產出 28 張補償圖 (含 R/G/B/W 各 7 階，不旋轉) (log: ${CONVERT_LOG})..."
        if [ -x "$CONVERT_BIN" ]; then
            "$CONVERT_BIN" single "$BIN_S" "$TARGET_DIR" 2>&1 | tee "$CONVERT_LOG"
        else
            echo "${LOG_PREFIX} [錯誤] 找不到可執行檔: $CONVERT_BIN"
        fi
    else
        echo "${LOG_PREFIX} [警告] SPI_Read 讀取失敗，略過產生補償圖，沿用現有補償圖以確保畫面顯示"
    fi

else
    echo "${LOG_PREFIX} [警告] 不支援的解析度: ${WIDTH} x ${HEIGHT}"
fi

# 3. 更新 config.csv (若 TARGET_DIR 存在且有效)
if [ -n "$TARGET_DIR" ] && [ -d "$TARGET_DIR" ]; then
    echo "${LOG_PREFIX} 更新 config.csv 的 demura_bmp_folder_path -> $TARGET_DIR"
    sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"
fi

# 4. 務必啟動 run_demo.sh 確保畫面輸出
start_demo_app

echo "${LOG_PREFIX} === 自動化校正流程已成功完成並啟動主程式 ==="
exit 0