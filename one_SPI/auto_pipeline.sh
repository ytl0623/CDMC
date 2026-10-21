#!/bin/bash

# sudo ./auto_pipeline.sh [all|demura|dg]

# set -e  # 避免硬體暫態或非致命退出碼導致流程中斷

MODE="${1:-all}"  # 預設模式為 all (Demura + DG)

# 定位腳本所在目錄與日誌檔路徑
SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")" &> /dev/null && pwd)
[ -z "$SCRIPT_DIR" ] && SCRIPT_DIR="/home/auo/Desktop/CDMC/one_SPI"
CDMC_DIR="${SCRIPT_DIR}"
DEMO_DIR="/home/auo/Desktop/Demo/X11_GPU_to_DP"
CONFIG_FILE="${DEMO_DIR}/config.csv"
CONVERT_BIN="${CDMC_DIR}/bin_to_demura_bmp"
DG_READ_BIN="${CDMC_DIR}/DG_Read"
BIN2CSV_BIN="${CDMC_DIR}/bin_to_csv"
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

echo "${LOG_PREFIX} === 啟動跨目錄自動化校正流程 [模式: ${MODE}] ==="

case "$MODE" in
    demura|dg|all) ;;
    *)
        echo "${LOG_PREFIX} [錯誤] 未知的模式: $MODE (僅支援 demura | dg | all)"
        exit 1
        ;;
esac

if [ ! -f "$CONFIG_FILE" ]; then
    echo "${LOG_PREFIX} [錯誤] 找不到設定檔: $CONFIG_FILE"
    exit 1
fi

WIDTH=$(awk -F',' '/^panel_width/{print $2}' "$CONFIG_FILE" | tr -d ' \r\n\t')
HEIGHT=$(awk -F',' '/^panel_height/{print $2}' "$CONFIG_FILE" | tr -d ' \r\n\t')
echo "${LOG_PREFIX} 偵測到面板目標解析度: ${WIDTH} x ${HEIGHT}"

# 依解析度判定目標路徑
if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
    TARGET_DIR="${DEMO_DIR}/combined"
elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
    TARGET_DIR="${DEMO_DIR}/single"
else
    echo "${LOG_PREFIX} [錯誤] 不支援的解析度: ${WIDTH} x ${HEIGHT}"
    exit 1
fi

# ─── 【優化順序 1】：第一時間依模式清理/預先設定 config.csv ─────────────────
# demura 模式下第一時間清空 DG 路徑，確保即使後續步驟異常，開機也絕不會誤用舊 DG
if [ "$MODE" = "demura" ]; then
    echo "${LOG_PREFIX} [模式: demura] 優先設定 config.csv 的 dg_csv_path,,,,,,, (確保開機無 DG)"
    if grep -q "^dg_csv_path" "$CONFIG_FILE"; then
        sed -i "s|^dg_csv_path,.*|dg_csv_path,,,,,,,|" "$CONFIG_FILE"
    else
        echo "dg_csv_path,,,,,,," >> "$CONFIG_FILE"
    fi
fi

if [ -n "$TARGET_DIR" ]; then
    echo "${LOG_PREFIX} 更新 config.csv 的 demura_bmp_folder_path -> $TARGET_DIR"
    if grep -q "^demura_bmp_folder_path" "$CONFIG_FILE"; then
        sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"
    else
        echo "demura_bmp_folder_path,${TARGET_DIR}" >> "$CONFIG_FILE"
    fi
fi

# ─── 【步驟 1】：關閉舊主程式 ─────────────────────────────────────────────
if pgrep -x "X11_GPU_cal_DP_module" > /dev/null; then
    echo "${LOG_PREFIX} 偵測到舊的 X11_GPU_cal_DP_module 運行中，正在關閉..."
    sudo pkill -2 X11_GPU_cal_DP_module || sudo killall -9 X11_GPU_cal_DP_module 2>/dev/null || true
    sleep 1
fi

cd "$CDMC_DIR"

# ─── 【步驟 2】：執行 Flash 讀取與產生補償圖 (demura / all 模式) ───────────
if [ "$MODE" = "all" ] || [ "$MODE" = "demura" ]; then
    if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
        echo "${LOG_PREFIX} [雙片模式 1320x1036] 執行 SPI 平行讀取雙面板 Flash..."
        sudo ./SPI_Read --all
        
        BIN_L="${CDMC_DIR}/test_LEFT.bin"
        BIN_R="${CDMC_DIR}/test_RIGHT.bin"
        LEFT_TMP_DIR="${DEMO_DIR}/left"
        RIGHT_TMP_DIR="${DEMO_DIR}/right"

        mkdir -p "$TARGET_DIR" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR"
        echo "${LOG_PREFIX} 開始解析 BIN 並執行 90°/270° 旋轉拼接產出 28 張補償圖..."
        "$CONVERT_BIN" dual "$BIN_L" "$BIN_R" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR" "$TARGET_DIR"

    elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
        echo "${LOG_PREFIX} [單片模式 1036x660] 執行 SPI 讀取單片面板 Flash..."
        sudo ./SPI_Read --panel 0 --out test.bin
        
        BIN_S="${CDMC_DIR}/test.bin"

        mkdir -p "$TARGET_DIR"
        echo "${LOG_PREFIX} 開始解析單片 BIN 產出 28 張補償圖 (含 R/G/B/W 各 7 階，不旋轉)..."
        "$CONVERT_BIN" single "$BIN_S" "$TARGET_DIR"
    fi
else
    echo "${LOG_PREFIX} [模式: ${MODE}] 略過 Demura Flash 讀取與補償圖產生"
fi

# ─── 【步驟 3】：執行 DG Flash 回讀與產生 DG.csv (dg / all 模式) ───────────
if [ "$MODE" = "all" ] || [ "$MODE" = "dg" ]; then
    echo "${LOG_PREFIX} [DG] 執行 DG_Read 回讀 Flash DG.bin..."
    sudo "${DG_READ_BIN}"

    if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
        echo "${LOG_PREFIX} [DG 雙片模式 1320x1036] 執行 bin_to_csv 分別解析 DG_LEFT.bin 與 DG_RIGHT.bin..."

        # 若 DG_LEFT.bin 不存在但有相容 DG.bin 則作為備援
        if [ ! -f "${CDMC_DIR}/DG_LEFT.bin" ] && [ -f "${CDMC_DIR}/DG.bin" ]; then
            cp -f "${CDMC_DIR}/DG.bin" "${CDMC_DIR}/DG_LEFT.bin"
        fi

        # 若 DG_RIGHT.bin 缺失但有 DG_LEFT.bin 則複製備援
        if [ -f "${CDMC_DIR}/DG_LEFT.bin" ] && [ ! -f "${CDMC_DIR}/DG_RIGHT.bin" ]; then
            echo "${LOG_PREFIX} [DG 提示] 缺少 DG_RIGHT.bin，將 DG_LEFT.bin 作為右片備援"
            cp -f "${CDMC_DIR}/DG_LEFT.bin" "${CDMC_DIR}/DG_RIGHT.bin"
        fi

        if [ -f "${CDMC_DIR}/DG_LEFT.bin" ] && [ -f "${CDMC_DIR}/DG_RIGHT.bin" ]; then
            "$BIN2CSV_BIN" "${CDMC_DIR}/DG_LEFT.bin" "${CDMC_DIR}/DG_LEFT.csv"
            "$BIN2CSV_BIN" "${CDMC_DIR}/DG_RIGHT.bin" "${CDMC_DIR}/DG_RIGHT.csv"

            if [ -f "${CDMC_DIR}/DG_LEFT.csv" ] && [ -f "${CDMC_DIR}/DG_RIGHT.csv" ]; then
                echo "${LOG_PREFIX} [DG] 複製 DG_LEFT.csv 與 DG_RIGHT.csv 覆蓋至 ${DEMO_DIR}/"
                cp -f "${CDMC_DIR}/DG_LEFT.csv" "${DEMO_DIR}/DG_LEFT.csv"
                cp -f "${CDMC_DIR}/DG_RIGHT.csv" "${DEMO_DIR}/DG_RIGHT.csv"

                echo "${LOG_PREFIX} [模式: dg] 更新 config.csv 的 dg_csv_path (雙片模式: LEFT, RIGHT)"
                DG_PATHS="${DEMO_DIR}/DG_LEFT.csv,${DEMO_DIR}/DG_RIGHT.csv"
                if grep -q "^dg_csv_path" "$CONFIG_FILE"; then
                    sed -i "s|^dg_csv_path,.*|dg_csv_path,${DG_PATHS}|" "$CONFIG_FILE"
                else
                    echo "dg_csv_path,${DG_PATHS}" >> "$CONFIG_FILE"
                fi
            else
                echo "${LOG_PREFIX} [錯誤] 找不到產出的 DG_LEFT.csv 或 DG_RIGHT.csv！"
                exit 1
            fi
        else
            echo "${LOG_PREFIX} [警告] 找不到 DG_LEFT.bin 或 DG_RIGHT.bin，略過 DG.csv 更新"
        fi

    elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
        echo "${LOG_PREFIX} [DG 單片模式 1036x660] 執行 bin_to_csv 解析 DG.bin 產出 DG.csv..."
        if [ -f "${CDMC_DIR}/DG.bin" ]; then
            "$BIN2CSV_BIN" "${CDMC_DIR}/DG.bin" "${CDMC_DIR}/DG.csv"

            # 覆蓋 Demo/X11_GPU_to_DP/DG.csv
            if [ -f "${CDMC_DIR}/DG.csv" ]; then
                echo "${LOG_PREFIX} [DG] 複製 DG.csv 覆蓋至 ${DEMO_DIR}/DG.csv"
                cp -f "${CDMC_DIR}/DG.csv" "${DEMO_DIR}/DG.csv"

                echo "${LOG_PREFIX} [模式: dg] 更新 config.csv 的 dg_csv_path -> ${DEMO_DIR}/DG.csv (啟用 DG)"
                if grep -q "^dg_csv_path" "$CONFIG_FILE"; then
                    sed -i "s|^dg_csv_path,.*|dg_csv_path,${DEMO_DIR}/DG.csv|" "$CONFIG_FILE"
                else
                    echo "dg_csv_path,${DEMO_DIR}/DG.csv" >> "$CONFIG_FILE"
                fi
            else
                echo "${LOG_PREFIX} [錯誤] 找不到產出的 DG.csv！"
                exit 1
            fi
        else
            echo "${LOG_PREFIX} [警告] 未能由 Flash 回讀 DG.bin，略過 DG.csv 更新"
        fi
    fi
else
    echo "${LOG_PREFIX} [模式: ${MODE}] 略過 DG Flash 回讀與產出 DG.csv"
fi

# ─── 【步驟 4】：啟動 run_demo.sh ─────────────────────────────────────────
cd "$DEMO_DIR"
echo "${LOG_PREFIX} 啟動 ./run_demo.sh ..."
./run_demo.sh &

PIPELINE_SUCCESS=1
echo "${LOG_PREFIX} === 自動化校正流程已成功完成並啟動主程式 [模式: ${MODE}] ==="
