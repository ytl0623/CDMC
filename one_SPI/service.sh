#!/bin/bash

# ==============================================================================
#  service.sh — 系統與 CDMC 服務狀態檢查工具 (依運行狀態排序)
#
#  使用方式:
#    ./service.sh                # 檢查並顯示服務狀態表格 (預設依運行狀態排序)
#    ./service.sh -b             # 依開機順序排序顯示
#    ./service.sh -w             # 實時監看模式 (每 2 秒自動刷新)
#    ./service.sh -w -b          # 實時監看模式 (依開機順序排序)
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
    GRAY='\033[0;90m'
    BOLD='\033[1m'
    RESET='\033[0m'
else
    RED=''
    GREEN=''
    YELLOW=''
    BLUE=''
    CYAN=''
    GRAY=''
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
    "fd-gpio.service|CDMC/one_SPI/fd|After=network.target"
    "startup_OS_demura.service|vincent/CUDA/build_data|After=multi-user"
    "cdmc-recv.service|CDMC/one_SPI|Conflicts=cdmc.service"
)

# 格式化輸出單一服務表格列
print_service_line() {
    local svc="$1"
    local source="$2"
    local dep="$3"
    local installed="$4"
    local enabled="$5"
    local active_state="$6"
    local sub_state="$7"

    # 狀態字串著色
    local status_display
    if [ "$active_state" = "active" ] && [ "$sub_state" = "running" ]; then
        status_display="${YELLOW}● active (${sub_state})${RESET}"
    elif [ "$active_state" = "active" ]; then
        status_display="${GREEN}● active (${sub_state})${RESET}"
    elif [ "$active_state" = "activating" ] || [ "$active_state" = "reloading" ]; then
        status_display="${CYAN}▲ ${active_state} (${sub_state})${RESET}"
    elif [ "$active_state" = "failed" ]; then
        status_display="${RED}✖ failed (${sub_state})${RESET}"
    elif [ "$active_state" = "inactive" ] && [ "$installed" = "Yes" ]; then
        status_display="${GRAY}○ inactive (${sub_state})${RESET}"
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

    # 格式化輸出表格行 (running 整行以黃色高亮顯示)
    if [ "$active_state" = "active" ] && [ "$sub_state" = "running" ]; then
        printf " ${YELLOW}%-28s %-25s %-24s %-6s %-13s ● active (%s)${RESET}\n" \
               "${svc}" "${source}" "${dep}" "${installed}" "${enabled}" "${sub_state}"
    else
        printf " %-28s %-25s %-24s ${installed_color}%-6s${RESET} ${enabled_color}%-13s${RESET} %b\n" \
               "${svc}" "${source}" "${dep}" "${installed}" "${enabled}" "${status_display}"
    fi
}

# 取得單一服務狀態資訊並輸出 (保留向後相容介面)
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

    print_service_line "$svc" "$source" "$dep" "$installed" "$enabled" "$active_state" "$sub_state"
}

# 完整報告輸出
# 參數: $1: 排序方式 (預設 "status", 可選 "boot")
show_report() {
    local sort_mode="${1:-status}"
    clear 2>/dev/null || true
    echo "====================================================================================================================="
    printf " ${BOLD}%-32s %-29s %-30s %-8s %-17s %s${RESET}\n" \
           "服務名稱 (Service)" "來源模組" "開機相依關係 (Deps)" "安裝" "開機自啟" "運行狀態 (Status)"
    echo "---------------------------------------------------------------------------------------------------------------------"

    local records=()
    local idx=0
    for item in "${SERVICES[@]}"; do
        IFS='|' read -r svc source dep <<< "$item"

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

        # 4. 運行狀態排序權重 (Rank)
        # 1: active (running) (正在運行 -> 置頂)
        # 2: active (其他，如 exited)
        # 3: activating / reloading (啟動中)
        # 4: failed (異常)
        # 5: inactive (未運行 / 停止)
        # 6: not-installed / unknown (未安裝)
        local rank=6
        if [ "$active_state" = "active" ] && [ "$sub_state" = "running" ]; then
            rank=1
        elif [ "$active_state" = "active" ]; then
            rank=2
        elif [ "$active_state" = "activating" ] || [ "$active_state" = "reloading" ]; then
            rank=3
        elif [ "$active_state" = "failed" ]; then
            rank=4
        elif [ "$active_state" = "inactive" ] && [ "$installed" = "Yes" ]; then
            rank=5
        else
            rank=6
        fi

        local idx_str
        idx_str=$(printf "%03d" "$idx")
        records+=("${rank}|${idx_str}|${svc}|${source}|${dep}|${installed}|${enabled}|${active_state}|${sub_state}")
        idx=$((idx + 1))
    done

    if [ "$sort_mode" = "boot" ]; then
        # 依開機原始順序排序
        while IFS='|' read -r rank idx svc source dep installed enabled active_state sub_state; do
            print_service_line "$svc" "$source" "$dep" "$installed" "$enabled" "$active_state" "$sub_state"
        done < <(printf '%s\n' "${records[@]}" | sort -t'|' -k2,2n)
    else
        # 預設: 依運行狀態 (rank) 排序，同狀態保持開機順序 (idx)
        while IFS='|' read -r rank idx svc source dep installed enabled active_state sub_state; do
            print_service_line "$svc" "$source" "$dep" "$installed" "$enabled" "$active_state" "$sub_state"
        done < <(printf '%s\n' "${records[@]}" | sort -t'|' -k1,1n -k2,2n)
    fi

    echo "====================================================================================================================="
}

# 參數處理
WATCH_MODE=false
SORT_MODE="status"

while [ $# -gt 0 ]; do
    case "$1" in
        -w|--watch)
            WATCH_MODE=true
            shift
            ;;
        -b|--boot)
            SORT_MODE="boot"
            shift
            ;;
        -s|--status)
            SORT_MODE="status"
            shift
            ;;
        -l|--log)
            if [ -z "$2" ]; then
                echo "用法: $0 -l <服務名稱>"
                echo "範例: $0 -l init.service"
                exit 1
            fi
            echo "=== 正在讀取 $2 最新 50 行日誌 ==="
            journalctl -u "$2" -n 50 --no-pager -l
            exit 0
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
            exit 0
            ;;
        -h|--help)
            echo "service.sh 開機流程與 CDMC 服務狀態檢查工具 (依運行狀態排序)"
            echo "用法:"
            echo "  $0                  檢查並顯示服務狀態表格 (預設依運行狀態排序)"
            echo "  $0 -b | --boot      依開機順序排序顯示"
            echo "  $0 -w | --watch     實時監看模式 (每 2 秒自動刷新)"
            echo "  $0 -w -b            實時監看模式 (依開機順序排序)"
            echo "  $0 -l | --log <svc> 查看指定服務的最新日誌"
            echo "  $0 -r | --restart <svc> 重啟指定服務"
            echo "  $0 -h | --help      顯示本說明"
            exit 0
            ;;
        *)
            echo "未知參數: $1"
            echo "請輸入 $0 -h 查看說明"
            exit 1
            ;;
    esac
done

if [ "$WATCH_MODE" = true ]; then
    echo "啟動服務狀態實時監看模式 (每 2 秒更新一次，按 Ctrl+C 結束)..."
    while true; do
        show_report "$SORT_MODE"
        sleep 2
    done
else
    show_report "$SORT_MODE"
fi
