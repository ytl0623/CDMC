#!/bin/bash

# chmod +x cdmc.sh
# sudo ./cdmc.sh

set -e

PROJ_DIR="/home/auo/Desktop/CDMC/one_SPI"

# Uart
UART_SRC="uart.cpp"
UART_BIN="uart"

# SPI Write
SPI_SRC="SPI_Write.c"
SPI_BIN="SPI_Write"

# SPI Read
SPI_READ_SRC="SPI_Read.c"
SPI_READ_BIN="SPI_Read"

# CDMC
CDMC_SRC="cdmc.cpp"
CDMC_BIN="cdmc"

# Daemon
DAEMON_SRC="cdmc_daemon.cpp"
DAEMON_BIN="cdmc_daemon"

# Service
SERVICE_SRC="${PROJ_DIR}/cdmc.service"
SERVICE_DST="/etc/systemd/system/cdmc.service"
SERVICE_NAME="cdmc.service"

# I2C
I2C_SRC="I2C_Write.c"
I2C_BIN="I2C_Write"

# I2C Read
I2C_READ_SRC="I2C_Read.c"
I2C_READ_BIN="I2C_Read"

# Gamma
GAMMA_SRC="Gamma_Write.c"
GAMMA_BIN="Gamma_Write"

# root
if [ "$(id -u)" -ne 0 ]; then
    echo "[ERR] 請用 sudo 執行：sudo ./cdmc.sh"
    exit 1
fi

cd "$PROJ_DIR"

# Stop Service
echo "[0] Stopping ${SERVICE_NAME} (avoid ETXTBSY) ..."
systemctl stop "${SERVICE_NAME}" 2>/dev/null || true
systemctl stop cdmc-recv.service 2>/dev/null || true

# Uart
echo
echo "[1] Building ${UART_BIN} ..."
g++ -O3 -Wall "${UART_SRC}" -o "${UART_BIN}" -lpthread
echo "      OK -> ${PROJ_DIR}/${UART_BIN}"

# SPI Write
echo
echo "[2] Building ${SPI_BIN} ..."
gcc -O2 -Wall -o "${SPI_BIN}" "${SPI_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "      OK -> ${PROJ_DIR}/${SPI_BIN}"

# SPI Read
echo
echo "[2-1] Building ${SPI_READ_BIN} ..."
gcc -O2 -Wall -o "${SPI_READ_BIN}" "${SPI_READ_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "      OK -> ${PROJ_DIR}/${SPI_READ_BIN}"

# # CDMC
# echo
# echo "[3] Building ${CDMC_BIN} ..."
# g++ -O3 -std=c++17 -fopenmp "${CDMC_SRC}" \
#     -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,. \
#     -o "${CDMC_BIN}"
# echo "      OK -> ${PROJ_DIR}/${CDMC_BIN}"

# Daemon
echo
echo "[4] Building ${DAEMON_BIN} ..."
g++ -O2 -Wall "${DAEMON_SRC}" -o "${DAEMON_BIN}"
echo "      OK -> ${PROJ_DIR}/${DAEMON_BIN}"

# I2C
echo
echo "[5] Building ${I2C_BIN} ..."
gcc -O2 -Wall -o "${I2C_BIN}" "${I2C_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "      OK -> ${PROJ_DIR}/${I2C_BIN}"

# Gamma
echo
echo "[5-1] Building ${GAMMA_BIN} ..."
gcc -O2 -Wall -o "${GAMMA_BIN}" "${GAMMA_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "      OK -> ${PROJ_DIR}/${GAMMA_BIN}"

# I2C Read
echo
echo "[5-2] Building ${I2C_READ_BIN} ..."
gcc -O2 -Wall -o "${I2C_READ_BIN}" "${I2C_READ_SRC}" \
    -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
echo "      OK -> ${PROJ_DIR}/${I2C_READ_BIN}"

# Service
echo
echo "[6] Installing service file ..."
if [ -f "${SERVICE_SRC}" ]; then
    cp "${SERVICE_SRC}" "${SERVICE_DST}"
    echo "      copied ${SERVICE_SRC} -> ${SERVICE_DST}"
else
    echo "      (找不到 ${SERVICE_SRC}，沿用系統現有的 ${SERVICE_DST})"
fi

# Reload Service
echo
echo "[7] daemon-reload ${SERVICE_NAME} ..."
systemctl daemon-reload

# Enable Service
echo
echo "[8] enable ${SERVICE_NAME} ..."
systemctl enable "${SERVICE_NAME}" 2>/dev/null || true

# Restart Service
echo
echo "[9] restart ${SERVICE_NAME} ..."
systemctl restart --no-block "${SERVICE_NAME}"
sleep 1

# Check
echo
echo "is-enabled : $(systemctl is-enabled ${SERVICE_NAME} 2>/dev/null)"
echo "is-active  : $(systemctl is-active  ${SERVICE_NAME} 2>/dev/null)"
echo
systemctl status "${SERVICE_NAME}" --no-pager -l | head -n 12
echo
#journalctl -u "${SERVICE_NAME}" -f