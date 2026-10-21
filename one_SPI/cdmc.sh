#!/bin/bash

# chmod +x cdmc.sh
# sudo ./cdmc.sh

set -e

PROJ_DIR="/home/auo/Desktop/CDMC/one_SPI"

# Uart
UART_SRC="uart.cpp"
UART_BIN="uart"

# Uart DG
UART_DG_SRC="uart_DG.cpp"
UART_DG_BIN="uart_DG"

# SPI Write
SPI_SRC="SPI_Write.c"
SPI_BIN="SPI_Write"

# SPI Read
SPI_READ_SRC="SPI_Read.c"
SPI_READ_BIN="SPI_Read"

# DG Write
DG_WRITE_SRC="DG_Write.c"
DG_WRITE_BIN="DG_Write"

# DG Read
DG_READ_SRC="DG_Read.c"
DG_READ_BIN="DG_Read"

# Bin to Demura BMP
BIN2BMP_SRC="bin_to_demura_bmp.cpp"
BIN2BMP_BIN="bin_to_demura_bmp"

# Bin to CSV (DG)
BIN2CSV_SRC="bin_to_csv.cpp"
BIN2CSV_BIN="bin_to_csv"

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

# Uart DG
if [ -f "${UART_DG_SRC}" ]; then
    echo
    echo "[1-1] Building ${UART_DG_BIN} ..."
    g++ -O3 -Wall "${UART_DG_SRC}" -o "${UART_DG_BIN}" -lpthread
    echo "      OK -> ${PROJ_DIR}/${UART_DG_BIN}"
fi

# Bin to Demura BMP
if [ -f "${BIN2BMP_SRC}" ]; then
    echo
    echo "[1-2] Building ${BIN2BMP_BIN} ..."
    g++ -O3 -std=c++17 "${BIN2BMP_SRC}" -o "${BIN2BMP_BIN}"
    echo "      OK -> ${PROJ_DIR}/${BIN2BMP_BIN}"
fi

# Bin to CSV (DG)
if [ -f "${BIN2CSV_SRC}" ]; then
    echo
    echo "[1-3] Building ${BIN2CSV_BIN} ..."
    g++ -O3 -Wall "${BIN2CSV_SRC}" -o "${BIN2CSV_BIN}" -lpthread
    echo "      OK -> ${PROJ_DIR}/${BIN2CSV_BIN}"
fi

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

# DG Write
if [ -f "${DG_WRITE_SRC}" ]; then
    echo
    echo "[2-2] Building ${DG_WRITE_BIN} ..."
    gcc -O2 -Wall -o "${DG_WRITE_BIN}" "${DG_WRITE_SRC}" \
        -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
    echo "      OK -> ${PROJ_DIR}/${DG_WRITE_BIN}"
fi

# DG Read
if [ -f "${DG_READ_SRC}" ]; then
    echo
    echo "[2-3] Building ${DG_READ_BIN} ..."
    gcc -O2 -Wall -o "${DG_READ_BIN}" "${DG_READ_SRC}" \
        -L. -lft4222 -lftd2xx -lpthread -lrt -ldl -Wl,-rpath,.
    echo "      OK -> ${PROJ_DIR}/${DG_READ_BIN}"
fi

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
