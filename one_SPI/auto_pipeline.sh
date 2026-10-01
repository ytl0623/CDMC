#!/bin/bash

# sudo ./auto_pipeline.sh

# set -e  # 已依需求取消 set -e，避免中途非致命失敗導致腳本中止與畫面中斷

CDMC_DIR="/home/auo/Desktop/CDMC/one_SPI"
DEMO_DIR="/home/auo/Desktop/Demo/X11_GPU_to_DP"
CONFIG_FILE="${DEMO_DIR}/config.csv"
CONVERT_BIN="${CDMC_DIR}/bin_to_demura_bmp"
LOG_FILE="${CDMC_DIR}/auto_pipeline.log"

# ===== Log 設定：之後所有 stdout / stderr 同時輸出到畫面與 log 檔 (每次執行覆蓋) =====
exec > >(tee "$LOG_FILE") 2>&1

# 每一行都帶當下時間 (原本 LOG_PREFIX 只在開頭算一次，時間不會變)
log() {
    echo "[AutoPipeline $(date +'%F %T')] $*"
}

# 外部程式以行緩衝輸出，確保內容即時、完整寫進 log
run() {
    stdbuf -oL -eL "$@"
}

log "=== 執行開始 (PID $$) ==="

# 啟動 run_demo.sh 函式，確保畫面主程式必定運作
start_demo_app() {
    cd "$DEMO_DIR" || { log "[錯誤] 無法進入 $DEMO_DIR"; return 1; }
    if ! pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
        log "正在啟動 ./run_demo.sh 確保畫面輸出..."
        # 主程式輸出不進 log，且必須導走，否則會佔住 tee 的管線
        nohup ./run_demo.sh > /dev/null 2>&1 &
        disown 2>/dev/null || true
        sleep 2
    else
        log "偵測到 X11_GPU_cal_DP_module 已在運行中。"
    fi
}

# 防呆兜底：若中途出錯退出，確保重啟 run_demo.sh 恢復畫面
cleanup_on_exit() {
    local rc=$?
    trap - EXIT INT TERM  # 解除 trap，防止重複執行
    if ! pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
        log "[防呆機制] 偵測到 X11_GPU_cal_DP_module 未運行，正在重啟 run_demo.sh 恢復畫面..."
        start_demo_app
    fi
    log "腳本結束 (exit code: ${rc})"
}
trap cleanup_on_exit EXIT INT TERM

log "=== 啟動跨目錄自動化校正流程 ==="

if [ ! -f "$CONFIG_FILE" ]; then
    log "[錯誤] 找不到設定檔: $CONFIG_FILE"
    start_demo_app
    exit 0
fi

WIDTH=$(awk -F',' '/^panel_width/{print $2}' "$CONFIG_FILE" | tr -d ' \r\n\t')
HEIGHT=$(awk -F',' '/^panel_height/{print $2}' "$CONFIG_FILE" | tr -d ' \r\n\t')
log "偵測到面板目標解析度: ${WIDTH} x ${HEIGHT}"

# 1. 關閉舊主程式
if pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
    log "偵測到舊的 X11_GPU_cal_DP_module 運行中，正在關閉..."
    sudo pkill -2 X11_GPU_cal_DP_module || sudo killall -9 X11_GPU_cal_DP_module 2>/dev/null || true
    sleep 1
fi

cd "$CDMC_DIR" || { log "[錯誤] 無法進入 $CDMC_DIR"; exit 0; }

TARGET_DIR=""

# 2. 執行 Flash 讀取與產生補償圖
if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
    BIN_L="${CDMC_DIR}/test_LEFT.bin"
    BIN_R="${CDMC_DIR}/test_RIGHT.bin"
    TARGET_DIR="${DEMO_DIR}/combined"
    LEFT_TMP_DIR="${DEMO_DIR}/left"
    RIGHT_TMP_DIR="${DEMO_DIR}/right"

    log "[雙片模式 1320x1036] 執行 SPI 平行讀取雙面板 Flash..."
    run sudo ./SPI_Read --all
    SPI_RC=$?
    log "SPI_Read 結束 (exit code: ${SPI_RC})"

    if [ "$SPI_RC" -eq 0 ]; then
        log "開始解析 BIN 並執行 90°/270° 旋轉拼接產出 28 張補償圖..."
        if [ -x "$CONVERT_BIN" ]; then
            run "$CONVERT_BIN" dual "$BIN_L" "$BIN_R" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR" "$TARGET_DIR"
            log "bin_to_demura_bmp 結束 (exit code: $?)"
        else
            log "[錯誤] 找不到可執行檔: $CONVERT_BIN"
        fi
    else
        log "[警告] SPI_Read 讀取失敗，略過產生補償圖，沿用現有補償圖以確保畫面顯示"
    fi

elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
    BIN_S="${CDMC_DIR}/test.bin"
    TARGET_DIR="${DEMO_DIR}/single"

    log "[單片模式 1036x660] 執行 SPI 讀取單片面板 Flash..."
    run sudo ./SPI_Read --panel 0 --out test.bin
    SPI_RC=$?
    log "SPI_Read 結束 (exit code: ${SPI_RC})"

    if [ "$SPI_RC" -eq 0 ]; then
        log "開始解析單片 BIN 產出 28 張補償圖 (含 R/G/B/W 各 7 階，不旋轉)..."
        if [ -x "$CONVERT_BIN" ]; then
            run "$CONVERT_BIN" single "$BIN_S" "$TARGET_DIR"
            log "bin_to_demura_bmp 結束 (exit code: $?)"
        else
            log "[錯誤] 找不到可執行檔: $CONVERT_BIN"
        fi
    else
        log "[警告] SPI_Read 讀取失敗，略過產生補償圖，沿用現有補償圖以確保畫面顯示"
    fi

else
    log "[警告] 不支援的解析度: ${WIDTH} x ${HEIGHT}"
fi

# 3. 更新 config.csv (若 TARGET_DIR 存在且有效)
if [ -n "$TARGET_DIR" ] && [ -d "$TARGET_DIR" ]; then
    log "更新 config.csv 的 demura_bmp_folder_path -> $TARGET_DIR"
    sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"
fi

# 4. 務必啟動 run_demo.sh 確保畫面輸出
start_demo_app

log "=== 自動化校正流程已成功完成並啟動主程式 ==="
exit 0