#!/bin/bash

# sudo ./auto_pipeline.sh

set -e

# 定位腳本所在目錄與日誌檔路徑
SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")" &> /dev/null && pwd)
[ -z "$SCRIPT_DIR" ] && SCRIPT_DIR="/home/auo/Desktop/CDMC/one_SPI"
CDMC_DIR="${SCRIPT_DIR}"
DEMO_DIR="/home/auo/Desktop/Demo/X11_GPU_to_DP"
CONFIG_FILE="${DEMO_DIR}/config.csv"
CONVERT_BIN="${CDMC_DIR}/bin_to_demura_bmp"
LOG_FILE="${CDMC_DIR}/auto_pipeline.log"

# 支援 -a / --append 參數累加日誌，預設為每次執行重新輸出
TEE_OPT=""
for arg in "$@"; do
    if [ "$arg" = "-a" ] || [ "$arg" = "--append" ]; then
        TEE_OPT="-a"
    fi
done

# 將後續所有輸出（stdout 與 stderr）同時輸出至終端與 auto_pipeline.log
exec > >(tee $TEE_OPT "$LOG_FILE") 2>&1
chmod 666 "$LOG_FILE" 2>/dev/null || true

LOG_PREFIX="[AutoPipeline $(date +'%Y-%m-%d %T')]"

PIPELINE_SUCCESS=0

# 若中途出錯退出，確保重啟 run_demo.sh 恢復畫面作為防呆兜底
cleanup_on_exit() {
    local exit_code=$?
    trap - EXIT  # 解除 trap，防止重複執行
    if [ "$PIPELINE_SUCCESS" -ne 1 ]; then
        echo "${LOG_PREFIX} [警告] Pipeline 執行過程異常終止 (退出碼: ${exit_code})"
        # 若 GPU 主程式未在運行（如先前已被關閉），重啟 run_demo.sh 兜底恢復畫面
        if ! pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
            echo "${LOG_PREFIX} [防呆機制] 偵測到 X11_GPU_cal_DP_module 未運行，正在重啟 run_demo.sh 恢復畫面..."
            cd "$DEMO_DIR"
            ./run_demo.sh &
        fi
        [ "$exit_code" -eq 0 ] && exit_code=1
        exit "$exit_code"
    fi
}
trap cleanup_on_exit EXIT

echo "${LOG_PREFIX} === 啟動跨目錄自動化校正流程 ==="

if [ ! -f "$CONFIG_FILE" ]; then
    echo "${LOG_PREFIX} [錯誤] 找不到設定檔: $CONFIG_FILE"
    exit 1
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

# 2. 執行 Flash 讀取與產生補償圖
if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
    echo "${LOG_PREFIX} [雙片模式 1320x1036] 執行 SPI 平行讀取雙面板 Flash..."
    sudo ./SPI_Read --all
    
    BIN_L="${CDMC_DIR}/test_LEFT.bin"
    BIN_R="${CDMC_DIR}/test_RIGHT.bin"
    TARGET_DIR="${DEMO_DIR}/combined"
    LEFT_TMP_DIR="${DEMO_DIR}/left"
    RIGHT_TMP_DIR="${DEMO_DIR}/right"

    echo "${LOG_PREFIX} 開始解析 BIN 並執行 90°/270° 旋轉拼接產出 28 張補償圖..."
    "$CONVERT_BIN" dual "$BIN_L" "$BIN_R" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR" "$TARGET_DIR"

elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
    echo "${LOG_PREFIX} [單片模式 1036x660] 執行 SPI 讀取單片面板 Flash..."
    sudo ./SPI_Read --panel 0 --out test.bin
    
    BIN_S="${CDMC_DIR}/test.bin"
    TARGET_DIR="${DEMO_DIR}/single"

    echo "${LOG_PREFIX} 開始解析單片 BIN 產出 28 張補償圖 (含 R/G/B/W 各 7 階，不旋轉)..."
    "$CONVERT_BIN" single "$BIN_S" "$TARGET_DIR"

else
    echo "${LOG_PREFIX} [錯誤] 不支援的解析度: ${WIDTH} x ${HEIGHT}"
    exit 1
fi

# 3. 更新 config.csv
echo "${LOG_PREFIX} 更新 config.csv 的 demura_bmp_folder_path -> $TARGET_DIR"
sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"

# 4. 啟動 run_demo.sh
cd "$DEMO_DIR"
echo "${LOG_PREFIX} 啟動 ./run_demo.sh ..."
./run_demo.sh &

PIPELINE_SUCCESS=1
echo "${LOG_PREFIX} === 自動化校正流程已成功完成並啟動主程式 ==="