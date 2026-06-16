#!/bin/bash
# cdmc.sh
# 改完程式後，依序重編 cdmc_bin_to_bmp -> cdmc_daemon，再重裝 + 重啟 service。
#   (daemon 執行時會呼叫 cdmc_bin_to_bmp 來顯示，所以先編它、再編 daemon)
#
# 用法：
#   chmod +x cdmc.sh        # 第一次先給執行權限
#   sudo ./cdmc.sh          # 之後每次改完跑這個就好
#
# 需要 sudo，因為要寫 /etc/systemd/system 和 restart service。

set -e   # 任何指令失敗就停下來，不要硬著頭皮往下跑

# ─── 設定（路徑不同就改這裡）─────────────────────────────
PROJ_DIR="/home/auo/Desktop/CDMC/one_SPI"   # 原始碼所在資料夾

# cdmc_bin_to_bmp（daemon 會呼叫它來顯示，先編這個）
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

echo "============================================"
echo " Rebuild cdmc_bin_to_bmp + cdmc_daemon + service"
echo "============================================"

# 0) 必須 root
if [ "$(id -u)" -ne 0 ]; then
    echo "[ERR] 請用 sudo 執行：sudo ./cdmc.sh"
    exit 1
fi

cd "$PROJ_DIR"

# 1) 先編 cdmc_bin_to_bmp（daemon 執行時會呼叫它）
#    它需要 OpenMP + FT4222 函式庫，編譯指令跟 daemon 不同。
echo
echo "[1/6] Building ${BMP_BIN} ..."
g++ -O3 -std=c++17 -fopenmp "${BMP_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. \
    -o "${BMP_BIN}"
echo "      OK -> ${PROJ_DIR}/${BMP_BIN}"

# 2) 再編 cdmc_daemon
echo
echo "[2/6] Building ${DAEMON_BIN} ..."
g++ -O2 -Wall "${DAEMON_SRC}" -o "${DAEMON_BIN}"
echo "      OK -> ${PROJ_DIR}/${DAEMON_BIN}"

# 3) 安裝/更新 service 檔（有改才裝；沒有就沿用系統現有的）
echo
echo "[3/6] Installing service file ..."
if [ -f "${SERVICE_SRC}" ]; then
    cp "${SERVICE_SRC}" "${SERVICE_DST}"
    echo "      copied ${SERVICE_SRC} -> ${SERVICE_DST}"
else
    echo "      (找不到 ${SERVICE_SRC}，沿用系統現有的 ${SERVICE_DST})"
fi

# 4) reload systemd 設定
echo
echo "[4/6] systemctl daemon-reload ..."
systemctl daemon-reload

# 5) 確保開機自啟
echo
echo "[5/6] enable (開機自啟) ..."
systemctl enable "${SERVICE_NAME}" 2>/dev/null || true

# 6) 重啟 service 套用新的 daemon
echo
echo "[6/6] restart ${SERVICE_NAME} ..."
systemctl restart "${SERVICE_NAME}"
sleep 1

# ─── 結果檢查 ─────────────────────────────────────────────
echo
echo "============================================"
echo " 狀態檢查"
echo "============================================"
echo "is-enabled : $(systemctl is-enabled ${SERVICE_NAME} 2>/dev/null)"
echo "is-active  : $(systemctl is-active  ${SERVICE_NAME} 2>/dev/null)"
echo
systemctl status "${SERVICE_NAME}" --no-pager -l | head -n 12
echo
echo "最近 log（journalctl 末 15 行）："
journalctl -u "${SERVICE_NAME}" -n 15 --no-pager
echo
echo "[完成] 若 is-active = active，daemon 已用新版本在跑。"
echo "       即時看 log： journalctl -u ${SERVICE_NAME} -f"