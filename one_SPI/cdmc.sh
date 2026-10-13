#!/bin/bash

# ==============================================================================
#  CDMC 編譯與佈署管理腳本 (cdmc.sh)
#  使用方式:
#    chmod +x cdmc.sh
#    sudo ./cdmc.sh
# ==============================================================================

set -e

PROJ_DIR="/home/auo/Desktop/CDMC/one_SPI"

# root 權限檢查
if [ "$(id -u)" -ne 0 ]; then
    echo "[ERR] 請用 sudo 執行：sudo ./cdmc.sh"
    exit 1
fi

cd "$PROJ_DIR"

# ==============================================================================
#  [A] 目標清單定義 (Targets Configuration)
# ==============================================================================

# ─── C++ 相關程式 (CPP Targets) ───
DAEMON_SRC="cdmc_daemon.cpp"          # 主控制常駐程式 (監聽 UART 指令、控制顯示與調度)
DAEMON_BIN="cdmc_daemon"

BIN2BMP_SRC="bin_to_demura_bmp.cpp"   # Demura 補償圖生成器 (auto_pipeline.sh 調用)
BIN2BMP_BIN="bin_to_demura_bmp"

BIN2CSV_SRC="bin_to_csv.cpp"          # DG.bin 解析轉出 DG.csv 工具
BIN2CSV_BIN="bin_to_csv"

UART_SRC="uart.cpp"                   # 獨立 UART 高速接收 test.bin 工具 (3,000,000 bps)
UART_BIN="uart"

UART_DG_SRC="uart_DG.cpp"             # 獨立 UART 高速接收 DG.bin 工具 (3,000,000 bps)
UART_DG_BIN="uart_DG"

CDMC_SRC="cdmc.cpp"                   # CDMC 核心補償運算模組
CDMC_BIN="cdmc"

# ─── C 相關硬體工具 (C Targets) ───
SPI_SRC="SPI_Write.c"                 # SPI Flash 燒錄工具 (test.bin)
SPI_BIN="SPI_Write"

SPI_READ_SRC="SPI_Read.c"             # SPI Flash 讀取工具
SPI_READ_BIN="SPI_Read"

DG_WRITE_SRC="DG_Write.c"             # DG Flash 寫入工具 (DG.bin)
DG_WRITE_BIN="DG_Write"

DG_READ_SRC="DG_Read.c"               # DG Flash 讀取工具 (DG.bin)
DG_READ_BIN="DG_Read"

I2C_SRC="I2C_Write.c"                 # 面板 I2C 初始化工具
I2C_BIN="I2C_Write"

GAMMA_SRC="Gamma_Write.c"             # Gamma 曲線寫入工具
GAMMA_BIN="Gamma_Write"

I2C_READ_SRC="I2C_Read.c"             # 面板 I2C 讀回工具
I2C_READ_BIN="I2C_Read"

# ─── 系統服務 ───
SERVICE_SRC="${PROJ_DIR}/cdmc.service"
SERVICE_DST="/etc/systemd/system/cdmc.service"
SERVICE_NAME="cdmc.service"

echo
echo "[0] 停止執行中之服務 (避免 Text file busy) ..."
systemctl stop "${SERVICE_NAME}" 2>/dev/null || true
systemctl stop cdmc-recv.service 2>/dev/null || true
echo "    OK -> 服務已停止"

echo
echo "================================================================================"
echo " [1/3] 開始編譯所有 C++ 程式 (CPP Targets)"
echo "================================================================================"

# 1-1 cdmc_daemon.cpp
echo
echo "  [1-1] 編譯 ${DAEMON_BIN} (主控制常駐程式) ..."
g++ -O2 -Wall -std=c++11 "${DAEMON_SRC}" -o "${DAEMON_BIN}"
echo "        OK -> ${PROJ_DIR}/${DAEMON_BIN}"

# 1-2 bin_to_demura_bmp.cpp
echo
echo "  [1-2] 編譯 ${BIN2BMP_BIN} (Demura 補償圖生成器) ..."
g++ -O3 -std=c++17 "${BIN2BMP_SRC}" -o "${BIN2BMP_BIN}"
echo "        OK -> ${PROJ_DIR}/${BIN2BMP_BIN}"

# 1-3 bin_to_csv.cpp
echo
echo "  [1-3] 編譯 ${BIN2CSV_BIN} (DG.bin 轉 DG.csv 轉換工具) ..."
g++ -O3 -Wall "${BIN2CSV_SRC}" -o "${BIN2CSV_BIN}" -lpthread
echo "        OK -> ${PROJ_DIR}/${BIN2CSV_BIN}"

# 1-4 uart.cpp
echo
echo "  [1-4] 編譯 ${UART_BIN} (UART 接收 test.bin 工具) ..."
g++ -O3 -Wall "${UART_SRC}" -o "${UART_BIN}" -lpthread
echo "        OK -> ${PROJ_DIR}/${UART_BIN}"

# 1-5 uart_DG.cpp
echo
echo "  [1-5] 編譯 ${UART_DG_BIN} (UART 接收 DG.bin 工具) ..."
g++ -O3 -Wall "${UART_DG_SRC}" -o "${UART_DG_BIN}" -lpthread
echo "        OK -> ${PROJ_DIR}/${UART_DG_BIN}"

# 1-6 cdmc.cpp
echo
echo "  [1-6] 編譯 ${CDMC_BIN} (CDMC 核心補償模組) ..."
g++ -O3 -std=c++17 -fopenmp "${CDMC_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. \
    -o "${CDMC_BIN}"
echo "        OK -> ${PROJ_DIR}/${CDMC_BIN}"

echo
echo "================================================================================"
echo " [2/3] 開始編譯所有 C 程式 (C Targets)"
echo "================================================================================"

# 2-1 SPI_Write.c
echo
echo "  [2-1] 編譯 ${SPI_BIN} (SPI Flash 燒錄工具) ..."
gcc -O2 -Wall -o "${SPI_BIN}" "${SPI_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${SPI_BIN}"

# 2-2 SPI_Read.c
echo
echo "  [2-2] 編譯 ${SPI_READ_BIN} (SPI Flash 讀取工具) ..."
gcc -O2 -Wall -o "${SPI_READ_BIN}" "${SPI_READ_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${SPI_READ_BIN}"

# 2-3 DG_Write.c
echo
echo "  [2-3] 編譯 ${DG_WRITE_BIN} (DG Flash 寫入工具) ..."
gcc -O2 -Wall -o "${DG_WRITE_BIN}" "${DG_WRITE_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${DG_WRITE_BIN}"

# 2-4 DG_Read.c
echo
echo "  [2-4] 編譯 ${DG_READ_BIN} (DG Flash 讀取工具) ..."
gcc -O2 -Wall -o "${DG_READ_BIN}" "${DG_READ_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${DG_READ_BIN}"

# 2-5 I2C_Write.c
echo
echo "  [2-5] 編譯 ${I2C_BIN} (面板 I2C 初始化工具) ..."
gcc -O2 -Wall -o "${I2C_BIN}" "${I2C_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${I2C_BIN}"

# 2-6 Gamma_Write.c
echo
echo "  [2-6] 編譯 ${GAMMA_BIN} (Gamma 曲線寫入工具) ..."
gcc -O2 -Wall -o "${GAMMA_BIN}" "${GAMMA_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${GAMMA_BIN}"

# 2-7 I2C_Read.c
echo
echo "  [2-7] 編譯 ${I2C_READ_BIN} (面板 I2C 讀回工具) ..."
gcc -O2 -Wall -o "${I2C_READ_BIN}" "${I2C_READ_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "        OK -> ${PROJ_DIR}/${I2C_READ_BIN}"

# ==============================================================================
#  [3] 安裝與重啟 Systemd 服務 (Systemd Management)
# ==============================================================================
echo
echo "================================================================================"
echo " [3/3] 安裝與重啟 Systemd 服務 (${SERVICE_NAME})"
echo "================================================================================"

echo "  [3-1] 安裝服務檔 ..."
if [ -f "${SERVICE_SRC}" ]; then
    cp "${SERVICE_SRC}" "${SERVICE_DST}"
    echo "        OK -> 複製 ${SERVICE_SRC} 至 ${SERVICE_DST}"
else
    echo "        (未找到 ${SERVICE_SRC}，沿用系統現有 ${SERVICE_DST})"
fi

echo "  [3-2] 重載 systemd daemon ..."
systemctl daemon-reload

echo "  [3-3] 設定開機自啟 (enable) ..."
systemctl enable "${SERVICE_NAME}" 2>/dev/null || true

echo "  [3-4] 重啟服務 (restart) ..."
systemctl restart --no-block "${SERVICE_NAME}"
sleep 1

# ==============================================================================
#  狀態檢查與彙整
# ==============================================================================
echo
echo "================================================================================"
echo "                      編譯與服務狀態彙整"
echo "================================================================================"
echo "  服務開機自啟 : $(systemctl is-enabled ${SERVICE_NAME} 2>/dev/null)"
echo "  服務運行狀態 : $(systemctl is-active  ${SERVICE_NAME} 2>/dev/null)"
echo
systemctl status "${SERVICE_NAME}" --no-pager -l | head -n 12
echo "================================================================================"
echo "  [OK] 所有 C++ 與 C 程式已全數編譯完成，常駐服務已成功重啟！"
echo "================================================================================"