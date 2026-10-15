#!/bin/bash

# ==============================================================================
#  service.sh — 系統與 CDMC 服務狀態檢查工具 (依開機順序排序)
#
#  使用方式:
#    ./service.sh                # 檢查並顯示服務狀態表格
#    ./service.sh -w             # 實時監看模式 (每 2 秒自動刷新)
#    ./service.sh -l <服務名稱>   # 查看特定服務最新日誌 (journalctl)
#    ./service.sh -r <服務名稱>   # 快速重啟特定服務
# ==============================================================================

# 顏色定義 (支援彩色終端)
if [ -t 1 ]; then
    RED='\033[0;31m'
    GREEN='\033[0;32m'
    YELLOW='\033[1;33m'
    BLUE='\033[0;34m'
    CYAN='\033[0;36m'
    BOLD='\033[1m'
    RESET='\033[0m'
else
    RED=''
    GREEN=''
    YELLOW=''
    BLUE=''
    CYAN=''
    BOLD=''
    RESET=''
fi

# 定義檢查服務清單 (依開機流程順序排列)
# 欄位格式: "服務名稱|來源模組|開機相依關係"
SERVICES=(
    "force-max-clocks.service|vincent/CUDA/build_data|After=nvpmodel"
    "nvidia-drm-modeset.service|vincent/CUDA/build_data|After=multi-user"
    "init.service|CDMC/one_SPI|Before=dbv,cdmc,auto"
    "dbv.service|CDMC/one_SPI|After=init.service"
    "cdmc.service|CDMC/one_SPI|After=init.service"
    "auto_pipeline.service|CDMC/one_SPI|After=init.service"
    "fd.service|CDMC/one_SPI/fd|After=auto_pipeline"
    "startup_OS_demura.service|vincent/CUDA/build_data|After=multi-user"
    "cdmc-recv.service|CDMC/one_SPI|Conflicts=cdmc.service"
)

# 取得單一服務狀態資訊並輸出表格列
check_service_line() {
    local svc="$1"
    local source="$2"
    local dep="$3"

    # 1. 檢查檔案是否已安裝至系統目錄
    local installed="No"
    if [ -f "/etc/systemd/system/${svc}" ] || [ -f "/lib/systemd/system/${svc}" ] || [ -f "/etc/systemd/system/multi-user.target.wants/${svc}" ]; then
        installed="Yes"
    elif systemctl list-unit-files "${svc}" 2>/dev/null | grep -q "${svc}"; then
        installed="Yes"
    fi

    # 2. 開機啟用狀態 (is-enabled)
    local enabled
    enabled=$(systemctl is-enabled "${svc}" 2>/dev/null || echo "not-found")
    if [ "$enabled" = "not-found" ] && [ "$installed" = "No" ]; then
        enabled="uninstalled"
    fi

    # 3. 運行狀態 (ActiveState / SubState)
    local active_state sub_state
    active_state=$(systemctl show "${svc}" --property=ActiveState --value 2>/dev/null || echo "unknown")
    sub_state=$(systemctl show "${svc}" --property=SubState --value 2>/dev/null || echo "unknown")

    # 狀態字串著色
    local status_display
    if [ "$active_state" = "active" ]; then
        status_display="${GREEN}● active (${sub_state})${RESET}"
    elif [ "$active_state" = "activating" ] || [ "$active_state" = "reloading" ]; then
        status_display="${YELLOW}▲ ${active_state} (${sub_state})${RESET}"
    elif [ "$active_state" = "failed" ]; then
        status_display="${RED}✖ failed (${sub_state})${RESET}"
    elif [ "$active_state" = "inactive" ]; then
        status_display="${YELLOW}○ inactive (${sub_state})${RESET}"
    else
        status_display="${RED}? not-installed${RESET}"
    fi

    # 安裝狀態顏色
    local installed_color="${RED}"
    [ "$installed" = "Yes" ] && installed_color="${GREEN}"

    # 開機自啟顏色
    local enabled_color="${RED}"
    if [ "$enabled" = "enabled" ]; then
        enabled_color="${GREEN}"
    elif [ "$enabled" = "disabled" ]; then
        enabled_color="${YELLOW}"
    elif [ "$enabled" = "static" ]; then
        enabled_color="${CYAN}"
    elif [ "$enabled" = "masked" ]; then
        enabled_color="${RED}"
    fi

    # 格式化輸出表格行
    printf " %-28s %-25s %-24s ${installed_color}%-6s${RESET} ${enabled_color}%-13s${RESET} %b\n" \
           "${svc}" "${source}" "${dep}" "${installed}" "${enabled}" "${status_display}"
}

# 完整報告輸出
show_report() {
    clear 2>/dev/null || true
    echo "====================================================================================================================="
    printf " ${BOLD}%-32s %-29s %-30s %-8s %-17s %s${RESET}\n" \
           "服務名稱 (Service)" "來源模組" "開機相依關係 (Deps)" "安裝" "開機自啟" "運行狀態 (Status)"
    echo "---------------------------------------------------------------------------------------------------------------------"

    for item in "${SERVICES[@]}"; do
        IFS='|' read -r svc source dep <<< "$item"
        check_service_line "$svc" "$source" "$dep"
    done

    echo "====================================================================================================================="
}

# 參數處理
case "$1" in
    -w|--watch)
        echo "啟動服務狀態實時監看模式 (每 2 秒更新一次，按 Ctrl+C 結束)..."
        while true; do
            show_report
            sleep 2
        done
        ;;
    -l|--log)
        if [ -z "$2" ]; then
            echo "用法: $0 -l <服務名稱>"
            echo "範例: $0 -l init.service"
            exit 1
        fi
        echo "=== 正在讀取 $2 最新 50 行日誌 ==="
        journalctl -u "$2" -n 50 --no-pager -l
        ;;
    -r|--restart)
        if [ -z "$2" ]; then
            echo "用法: $0 -r <服務名稱>"
            echo "範例: sudo $0 -r cdmc.service"
            exit 1
        fi
        echo "正在重啟 $2 ..."
        sudo systemctl restart "$2"
        echo "重啟完成，當前狀態:"
        systemctl status "$2" --no-pager -l | head -n 10
        ;;
    -h|--help)
        echo "service.sh 開機流程服務狀態檢查工具"
        echo "用法:"
        echo "  $0                  檢查並顯示服務狀態表格"
        echo "  $0 -w | --watch     實時監看模式 (每 2 秒自動刷新)"
        echo "  $0 -l | --log <svc> 查看指定服務的最新日誌"
        echo "  $0 -r | --restart <svc> 重啟指定服務"
        echo "  $0 -h | --help      顯示本說明"
        ;;
    *)
        show_report
        ;;
esac