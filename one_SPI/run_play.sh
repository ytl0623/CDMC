#!/bin/bash
# CDMC: 對 ./test 內的圖片/影片做色補並循環播放，按 q 結束後回桌面

# 1980  sudo cp /home/auo/Desktop/CDMC/one_SPI/run_play.sh /usr/local/bin/cdmc-play.sh
# 1981  sudo chown root:root /usr/local/bin/cdmc-play.sh
# 1982  sudo chmod 755 /usr/local/bin/cdmc-play.sh
# 1983  echo 'auo ALL=(root) NOPASSWD: /usr/local/bin/cdmc-play.sh' | sudo tee /etc/sudoers.d/cdmc
# 1984  sudo chmod 440 /etc/sudoers.d/cdmc
# 1985  sudo visudo -c
# 1986  sudo -n /usr/local/bin/cdmc-play.sh
# 1987  chmod +x ~/Desktop/CDMC-Play.desktop
# 1988  gio set ~/Desktop/CDMC-Play.desktop metadata::trusted true




set -u

LOG=/tmp/cdmc_play.log
WORK_DIR=/home/auo/Desktop/CDMC/one_SPI
PACK=./maps.pack
PLAY_DIR=./test
EXTRA_OPTS=""

# ---- 第二階段：已經在新 VT 裡 ----
if [ -n "${CDMC_IN_VT:-}" ]; then
    echo "[$(date +%T)] stage2 進入 VT, tty=$(tty)" >>"$LOG"
    cd "$WORK_DIR" || exit 1
    clear
    echo "=== CDMC 色補播放 (循環) ==="
    echo "n=下一個   b=上一個   space=暫停   q=結束並回桌面"
    echo
    sleep 1

    ./cdmc --pack "$PACK" --play "$PLAY_DIR" --vt $EXTRA_OPTS 2>>"$LOG"
    rc=$?
    echo "[$(date +%T)] cdmc 結束, rc=$rc" >>"$LOG"

    if [ $rc -ne 0 ]; then
        echo
        echo "[ERR] 結束碼 $rc（詳見 $LOG）"
        echo "  10=pack 載入失敗  40=framebuffer 開不起來"
        echo "  41=資料夾問題  42=沒有 ffmpeg  43=全部檔案解碼失敗"
        read -rsn1 -p "按任意鍵回桌面..."
    fi
    chvt "${ORIG_VT:-2}" 2>/dev/null
    exit $rc
fi

# ---- 第一階段：檢查後跳進新 VT ----
exec >>"$LOG" 2>&1
echo "===== $(date) stage1 啟動  uid=$(id -u) ====="

[ "$(id -u)" -eq 0 ] || { echo "[ERR] 需要 root"; exit 1; }
cd "$WORK_DIR"     || { echo "[ERR] cd $WORK_DIR 失敗"; exit 1; }
[ -x ./cdmc ]      || { echo "[ERR] 找不到可執行檔 cdmc"; exit 1; }
[ -f "$PACK" ]     || { echo "[ERR] 找不到 $PACK，請先 --make-pack"; exit 1; }
[ -d "$PLAY_DIR" ] || { echo "[ERR] 找不到資料夾 $PLAY_DIR"; exit 1; }
command -v ffmpeg >/dev/null || { echo "[ERR] 需要 ffmpeg：apt install ffmpeg"; exit 1; }
command -v openvt >/dev/null || { echo "[ERR] 需要 openvt：apt install kbd"; exit 1; }

ORIG_VT=$(fgconsole 2>/dev/null || echo 2)
exec env CDMC_IN_VT=1 ORIG_VT="$ORIG_VT" openvt -c 7 -s -w -f -- "$0"

