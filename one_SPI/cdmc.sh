#!/bin/bash

#   chmod +x cdmc.sh        # 第一次先給執行權限
#   sudo ./cdmc.sh          # 之後每次改完跑這個就好

set -e   # 任何指令失敗就停下來

# ─── 設定（路徑不同就改這裡）─────────────────────────────
PROJ_DIR="/home/auo/Desktop/CDMC/one_SPI"   # 原始碼所在資料夾

# uart2
UART_SRC="uart2.cpp"
UART_BIN="uart"

# SPI_write
SPI_SRC="SPI_write.c"
SPI_BIN="SPIwrite"

# cdmc_bin_to_bmp
BMP_SRC="cdmc_bin_to_bmp.cpp"
BMP_BIN="cdmc_bin_to_bmp"

# cdmc_daemon
DAEMON_SRC="cdmc_daemon.cpp"
DAEMON_BIN="cdmc_daemon"

# service
SERVICE_SRC="${PROJ_DIR}/cdmc.service"       # 你的 service 檔放這（也可放別處）
SERVICE_DST="/etc/systemd/system/cdmc.service"
SERVICE_NAME="cdmc.service"
# ──────────────────────────────────────────────────────────

# 0) 必須 root
if [ "$(id -u)" -ne 0 ]; then
    echo "[ERR] 請用 sudo 執行：sudo ./cdmc.sh"
    exit 1
fi

cd "$PROJ_DIR"

# 1) 編 uart2
echo
echo "[1/8] Building ${UART_BIN} ..."
g++ -O3 -Wall "${UART_SRC}" -o "${UART_BIN}" -lpthread
echo "      OK -> ${PROJ_DIR}/${UART_BIN}"

# 2) 編 SPI_write
echo
echo "[2/8] Building ${SPI_BIN} ..."
gcc -o "${SPI_BIN}" "${SPI_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "      OK -> ${PROJ_DIR}/${SPI_BIN}"

# 3) 編 cdmc_bin_to_bmp
echo
echo "[3/8] Building ${BMP_BIN} ..."
g++ -O3 -std=c++17 -fopenmp "${BMP_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. \
    -o "${BMP_BIN}"
echo "      OK -> ${PROJ_DIR}/${BMP_BIN}"

# 4) 編 cdmc_daemon
echo
echo "[4/8] Building ${DAEMON_BIN} ..."
g++ -O2 -Wall "${DAEMON_SRC}" -o "${DAEMON_BIN}"
echo "      OK -> ${PROJ_DIR}/${DAEMON_BIN}"

# 5) 安裝/更新 service 檔
echo
echo "[5/8] Installing service file ..."
if [ -f "${SERVICE_SRC}" ]; then
    cp "${SERVICE_SRC}" "${SERVICE_DST}"
    echo "      copied ${SERVICE_SRC} -> ${SERVICE_DST}"
else
    echo "      (找不到 ${SERVICE_SRC}，沿用系統現有的 ${SERVICE_DST})"
fi

# 6) reload systemd 設定
echo
echo "[6/8] daemon-reload ${SERVICE_NAME} ..."
systemctl daemon-reload

# 7) 確保開機自啟
echo
echo "[7/8] enable ${SERVICE_NAME} ..."
systemctl enable "${SERVICE_NAME}" 2>/dev/null || true

# 8) 重啟 service 套用新的 daemon
echo
echo "[8/8] restart ${SERVICE_NAME} ..."
systemctl restart --no-block "${SERVICE_NAME}"
sleep 1

# ─── 結果檢查 ─────────────────────────────────────────────
echo
echo "is-enabled : $(systemctl is-enabled ${SERVICE_NAME} 2>/dev/null)"
echo "is-active  : $(systemctl is-active  ${SERVICE_NAME} 2>/dev/null)"
echo
systemctl status "${SERVICE_NAME}" --no-pager -l | head -n 12
echo
#journalctl -u "${SERVICE_NAME}" -f