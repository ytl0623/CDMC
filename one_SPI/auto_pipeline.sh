#!/bin/bash

# sudo ./auto_pipeline.sh [all|demura|dg]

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

# 輔助函式：檢查二進位檔案是否存在且大小合規
check_bin_valid() {
    local file="$1"
    local min_sz="$2"
    [ -f "$file" ] || return 1
    local sz
    sz=$(wc -c < "$file" 2>/dev/null || echo 0)
    [ "$sz" -ge "$min_sz" ] || return 1
    return 0
}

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
        echo "${LOG_PREFIX} [雙片模式 1320x1036] 執行 SPI 平行讀取雙面板 Flash (嚴格校驗模式)..."
        # 讀取前清理暫存舊檔，避免殘留偽正常檔案
        rm -f "${CDMC_DIR}/test_LEFT.bin" "${CDMC_DIR}/test_RIGHT.bin"

        SPI_RET=0
        sudo ./SPI_Read --all --strict || SPI_RET=$?

        BIN_L="${CDMC_DIR}/test_LEFT.bin"
        BIN_R="${CDMC_DIR}/test_RIGHT.bin"
        LEFT_TMP_DIR="${DEMO_DIR}/left"
        RIGHT_TMP_DIR="${DEMO_DIR}/right"

        L_VALID=0
        R_VALID=0
        if check_bin_valid "$BIN_L" 4621932; then L_VALID=1; fi
        if check_bin_valid "$BIN_R" 4621932; then R_VALID=1; fi

        # 【規則 1】：嚴格限定 Demura 雙片皆成功 (L_VALID=1 && R_VALID=1) 才轉檔，任一片失敗絕不 copy bin，跳過轉檔並清空設定 (直通模式)
        if [ "$L_VALID" -ne 1 ] || [ "$R_VALID" -ne 1 ]; then
            echo "${LOG_PREFIX} [Demura 降級] 偵測到面板讀取 Demura 失敗 (左片有效=${L_VALID}, 右片有效=${R_VALID})"
            echo "${LOG_PREFIX} [Demura 降級] 不複製跨片 bin 檔案，直接跳過轉檔並清空 config.csv 設定，GPU 以直通模式 (Raw Video) 顯示！"
            if grep -q "^demura_bmp_folder_path" "$CONFIG_FILE"; then
                sed -i "s|^demura_bmp_folder_path,.*|demura_bmp_folder_path,,,,,,,|" "$CONFIG_FILE"
            else
                echo "demura_bmp_folder_path,,,,,,," >> "$CONFIG_FILE"
            fi
        else
            # 雙片讀取均成功才進行轉檔與拼接
            mkdir -p "$TARGET_DIR" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR"
            echo "${LOG_PREFIX} 雙片 Demura 讀取皆正常，開始解析 BIN 並執行 90°/270° 旋轉拼接產出 28 張補償圖..."
            if "$CONVERT_BIN" dual "$BIN_L" "$BIN_R" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR" "$TARGET_DIR"; then
                echo "${LOG_PREFIX} 成功產生 28 張 Demura 補償圖並部署至 $TARGET_DIR"
                if grep -q "^demura_bmp_folder_path" "$CONFIG_FILE"; then
                    sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"
                else
                    echo "demura_bmp_folder_path,${TARGET_DIR}" >> "$CONFIG_FILE"
                fi
            else
                echo "${LOG_PREFIX} [Demura 錯誤] bin_to_demura_bmp 解析失敗，清空設定以直通模式顯示"
                sed -i "s|^demura_bmp_folder_path,.*|demura_bmp_folder_path,,,,,,,|" "$CONFIG_FILE"
            fi
        fi

    elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
        echo "${LOG_PREFIX} [單片模式 1036x660] 執行 SPI 讀取單片面板 Flash (嚴格模式)..."
        rm -f "${CDMC_DIR}/test.bin"
        sudo ./SPI_Read --panel 0 --out test.bin --strict || true
        
        BIN_S="${CDMC_DIR}/test.bin"
        if check_bin_valid "$BIN_S" 4621932; then
            mkdir -p "$TARGET_DIR"
            echo "${LOG_PREFIX} 開始解析單片 BIN 產出 28 張補償圖 (含 R/G/B/W 各 7 階，不旋轉)..."
            if "$CONVERT_BIN" single "$BIN_S" "$TARGET_DIR"; then
                if grep -q "^demura_bmp_folder_path" "$CONFIG_FILE"; then
                    sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"
                else
                    echo "demura_bmp_folder_path,${TARGET_DIR}" >> "$CONFIG_FILE"
                fi
            else
                echo "${LOG_PREFIX} [Demura 警告] 單片轉檔失敗，清空 demura 設定以直通顯示"
                sed -i "s|^demura_bmp_folder_path,.*|demura_bmp_folder_path,,,,,,,|" "$CONFIG_FILE"
            fi
        else
            echo "${LOG_PREFIX} [Demura 警告] 單片 Flash 讀取失敗，清空 demura 設定以直通顯示"
            sed -i "s|^demura_bmp_folder_path,.*|demura_bmp_folder_path,,,,,,,|" "$CONFIG_FILE"
        fi
    fi
else
    echo "${LOG_PREFIX} [模式: ${MODE}] 略過 Demura Flash 讀取與補償圖產生"
fi

# ─── 【步驟 3】：執行 DG Flash 回讀與產生 DG.csv (dg / all 模式) ───────────
if [ "$MODE" = "all" ] || [ "$MODE" = "dg" ]; then
    echo "${LOG_PREFIX} [DG] 執行 DG_Read 回讀 Flash DG.bin (嚴格校驗模式)..."
    # 讀取前清理暫存舊檔，避免殘留
    rm -f "${CDMC_DIR}/DG_LEFT.bin" "${CDMC_DIR}/DG_RIGHT.bin"

    DG_RET=0
    sudo "${DG_READ_BIN}" --strict || DG_RET=$?

    if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
        echo "${LOG_PREFIX} [DG 雙片模式 1320x1036] 驗證並解析 DG_LEFT.bin 與 DG_RIGHT.bin..."

        L_DG_VALID=0
        R_DG_VALID=0
        if check_bin_valid "${CDMC_DIR}/DG_LEFT.bin" 4608; then L_DG_VALID=1; fi
        if check_bin_valid "${CDMC_DIR}/DG_RIGHT.bin" 4608; then R_DG_VALID=1; fi

        # 【規則 2】：嚴格限定 DG 雙片皆成功 (L_DG_VALID=1 && R_DG_VALID=1) 才轉檔，任一片失敗絕不 copy bin，清空 dg_csv_path 直通
        if [ "$L_DG_VALID" -ne 1 ] || [ "$R_DG_VALID" -ne 1 ]; then
            echo "${LOG_PREFIX} [DG 降級] 偵測到面板讀取 DG 失敗 (左片有效=${L_DG_VALID}, 右片有效=${R_DG_VALID})"
            echo "${LOG_PREFIX} [DG 降級] 嚴格限定雙片皆成功才轉檔，任一片失敗絕不 copy bin，直接清空 dg_csv_path 停用 DG (直通模式顯示原本畫面)！"
            if grep -q "^dg_csv_path" "$CONFIG_FILE"; then
                sed -i "s|^dg_csv_path,.*|dg_csv_path,,,,,,,|" "$CONFIG_FILE"
            else
                echo "dg_csv_path,,,,,,," >> "$CONFIG_FILE"
            fi
        else
            # 雙片讀取均成功才進行轉換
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
                echo "${LOG_PREFIX} [DG 錯誤] 找不到產出的 DG_LEFT.csv 或 DG_RIGHT.csv，清空 dg_csv_path 以直通模式顯示"
                sed -i "s|^dg_csv_path,.*|dg_csv_path,,,,,,,|" "$CONFIG_FILE"
            fi
        fi

    elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
        echo "${LOG_PREFIX} [DG 單片模式 1036x660] 執行 bin_to_csv 解析 DG.bin 產出 DG.csv..."
        if check_bin_valid "${CDMC_DIR}/DG.bin" 4608; then
            "$BIN2CSV_BIN" "${CDMC_DIR}/DG.bin" "${CDMC_DIR}/DG.csv"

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
                echo "${LOG_PREFIX} [錯誤] 找不到產出的 DG.csv！清空 dg_csv_path 直通"
                sed -i "s|^dg_csv_path,.*|dg_csv_path,,,,,,,|" "$CONFIG_FILE"
            fi
        else
            echo "${LOG_PREFIX} [警告] 未能由 Flash 回讀有效 DG.bin，清空 dg_csv_path 直通"
            if grep -q "^dg_csv_path" "$CONFIG_FILE"; then
                sed -i "s|^dg_csv_path,.*|dg_csv_path,,,,,,,|" "$CONFIG_FILE"
            else
                echo "dg_csv_path,,,,,,," >> "$CONFIG_FILE"
            fi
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
