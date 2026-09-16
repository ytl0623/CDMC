#!/bin/bash
set -e

CDMC_DIR="/home/auo/Desktop/CDMC/one_SPI"
DEMO_DIR="/home/auo/Desktop/Demo/X11_GPU_to_DP"
CONFIG_FILE="${DEMO_DIR}/config.csv"
CPP_BIN="${CDMC_DIR}/bin_to_demura_bmp"
CPP_SRC="${CDMC_DIR}/bin_to_demura_bmp.cpp"
PYTHON_SCRIPT="${CDMC_DIR}/bin_to_demura_bmp.py"

LOG_PREFIX="[AutoPipeline $(date +'%T')]"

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

# 2. 自動選擇引擎 (優先 C++，若無則純 Python NumPy)
RUN_CONVERT=""
if [ -x "$CPP_BIN" ]; then
    RUN_CONVERT="$CPP_BIN"
elif [ -f "$CPP_SRC" ] && which g++ >/dev/null 2>&1; then
    echo "${LOG_PREFIX} 自動編譯 C++ 轉檔引擎 (零相依庫)..."
    g++ -O3 -std=c++17 "$CPP_SRC" -o "$CPP_BIN" 2>/dev/null && RUN_CONVERT="$CPP_BIN" || true
fi

if [ -z "$RUN_CONVERT" ]; then
    RUN_CONVERT="python3 $PYTHON_SCRIPT"
fi

# 3. 執行讀取與轉檔
if [ "$WIDTH" = "1320" ] && [ "$HEIGHT" = "1036" ]; then
    echo "${LOG_PREFIX} [雙片模式 1320x1036] 執行 SPI 平行讀取雙面板 Flash..."
    sudo ./SPI_Read --all
    
    BIN_L="${CDMC_DIR}/test_LEFT.bin"
    BIN_R="${CDMC_DIR}/test_RIGHT.bin"

    MD5_L=$(md5sum "$BIN_L" | awk '{print $1}')
    MD5_R=$(md5sum "$BIN_R" | awk '{print $1}')
    CACHE_KEY="${MD5_L:0:8}_${MD5_R:0:8}"
    TARGET_DIR="${DEMO_DIR}/combined"
    LEFT_TMP_DIR="${DEMO_DIR}/left"
    RIGHT_TMP_DIR="${DEMO_DIR}/right"

    BMP_COUNT=0
    if [ -d "$TARGET_DIR" ]; then
        BMP_COUNT=$(ls -1 "$TARGET_DIR"/*.bmp 2>/dev/null | wc -l || echo 0)
    fi

    if [ "$BMP_COUNT" -eq 28 ]; then
        echo "${LOG_PREFIX} [快取命中] 偵測到已有完整 28 張補償圖 ($CACHE_KEY)，跳過還原與拼接！"
    else
        echo "${LOG_PREFIX} [快取未命中] 開始解析 BIN 並執行 90°/270° 旋轉拼接 (使用: $RUN_CONVERT)..."
        if [ "$RUN_CONVERT" = "$CPP_BIN" ]; then
            "$CPP_BIN" dual "$BIN_L" "$BIN_R" "$LEFT_TMP_DIR" "$RIGHT_TMP_DIR" "$TARGET_DIR"
        else
            python3 "$PYTHON_SCRIPT" dual \
                --left-bin "$BIN_L" \
                --right-bin "$BIN_R" \
                --left-dir "$LEFT_TMP_DIR" \
                --right-dir "$RIGHT_TMP_DIR" \
                --combined-dir "$TARGET_DIR"
        fi
    fi

elif [ "$WIDTH" = "1036" ] && [ "$HEIGHT" = "660" ]; then
    echo "${LOG_PREFIX} [單片模式 1036x660] 執行 SPI 讀取單片面板 Flash..."
    sudo ./SPI_Read --panel 0 --out test.bin
    
    BIN_S="${CDMC_DIR}/test.bin"
    MD5_S=$(md5sum "$BIN_S" | awk '{print $1}')
    CACHE_KEY="${MD5_S:0:8}"
    TARGET_DIR="${DEMO_DIR}/single"

    BMP_COUNT=0
    if [ -d "$TARGET_DIR" ]; then
        BMP_COUNT=$(ls -1 "$TARGET_DIR"/*.bmp 2>/dev/null | wc -l || echo 0)
    fi

    if [ "$BMP_COUNT" -eq 28 ]; then
        echo "${LOG_PREFIX} [快取命中] 偵測到已有完整 28 張補償圖 ($CACHE_KEY)，跳過還原！"
    else
        echo "${LOG_PREFIX} [快取未命中] 開始解析單片 BIN 產出 28 張補償圖 (不旋轉)..."
        if [ "$RUN_CONVERT" = "$CPP_BIN" ]; then
            "$CPP_BIN" single "$BIN_S" "$TARGET_DIR"
        else
            python3 "$PYTHON_SCRIPT" single \
                --bin "$BIN_S" \
                --out "$TARGET_DIR"
        fi
    fi
else
    echo "${LOG_PREFIX} [錯誤] 不支援的解析度: ${WIDTH} x ${HEIGHT}"
    exit 1
fi

# 4. 更新 config.csv
echo "${LOG_PREFIX} 更新 config.csv 的 demura_bmp_folder_path -> $TARGET_DIR"
sed -i "s|^demura_bmp_folder_path,[^,]*|demura_bmp_folder_path,${TARGET_DIR}|" "$CONFIG_FILE"

# 5. 啟動 run_demo.sh
cd "$DEMO_DIR"
echo "${LOG_PREFIX} 啟動 ./run_demo.sh ..."
./run_demo.sh &

echo "${LOG_PREFIX} === 自動化校正流程已成功完成並啟動主程式 ==="