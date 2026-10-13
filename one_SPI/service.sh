#!/bin/bash

# ==============================================================================
#    chmod +x service.sh
#    sudo ./service.sh                # 依開機流程檢查並顯示完整報表
#    sudo ./service.sh -w             # 實時監看模式 (每 2 秒自動刷新)
#    sudo ./service.sh -l <服務名稱>   # 查看特定服務最新日誌 (journalctl)
#    sudo ./service.sh -r <服務名稱>   # 快速重啟特定服務
# ==============================================================================

# 顏色定義 (支援彩色終端)
if [ -t 1 ]; then
    RED='\033[0;31m'
    GREEN='\033[0;32m'
    YELLOW='\033[1;33m'
    BLUE='\033[0;34m'
    CYAN='\033[0;36m'
    MAGENTA='\033[0;35m'
    BOLD='\033[1m'
    RESET='\033[0m'
else
    RED=''
    GREEN=''
    YELLOW=''
    BLUE=''
    CYAN=''
    MAGENTA=''
    BOLD=''
    RESET=''
fi

# 依開機階段定義服務
# 欄位格式: "開機順序|服務名稱|來源模組|開機相依關係|功能說明"

PHASE1_SERVICES=(
    "[01]|force-max-clocks.service|vincent/CUDA/build_data|After=nvpmodel|鎖定 Jetson GPU/CPU 最高時脈效能"
    "[02]|nvidia-drm-modeset.service|vincent/CUDA/build_data|After=multi-user|啟用 NVIDIA DRM modeset=1 顯示管線"
)

PHASE2_SERVICES=(
    "[03]|init.service|CDMC/one_SPI|Before=dbv,cdmc,auto|面板 I2C 硬體初始化 (I2C_Write fd) [關鍵前置]"
)

PHASE3_SERVICES=(
    "[04]|dbv.service|CDMC/one_SPI|After=init.service|面板旋鈕亮度即時監看與套用"
    "[05]|cdmc.service|CDMC/one_SPI|After=init.service|CDMC 主控常駐 Daemon (監聽 UART 57600)"
)

PHASE4_SERVICES=(
    "[06]|auto_pipeline.service|CDMC/one_SPI|After=init.service|自動回讀 Flash、產 Demura BMP/DG.csv 並啟動畫面"
    "[備]|startup_OS_demura.service|vincent/CUDA/build_data|After=multi-user|開機直接啟動 run_demo.sh (備援模式，有 auto 應停用)"
)

PHASE5_SERVICES=(
    "[更]|cdmc-recv.service|CDMC/one_SPI|Conflicts=cdmc.service|線上韌體更新接收器 (僅 0x0B 指令接管，平時不自啟)"
)

# 取得單一服務狀態資訊
check_service_line() {
    local order="$1"
    local svc="$2"
    local source="$3"
    local dep="$4"
    local desc="$5"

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
    local active_state sub_state pid
    active_state=$(systemctl show "${svc}" --property=ActiveState --value 2>/dev/null || echo "unknown")
    sub_state=$(systemctl show "${svc}" --property=SubState --value 2>/dev/null || echo "unknown")
    pid=$(systemctl show "${svc}" --property=MainPID --value 2>/dev/null || echo "0")
    [ "$pid" = "0" ] && pid="-"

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

    local enabled_display
    if [ "$enabled" = "enabled" ]; then
        enabled_display="${GREEN}enabled${RESET}"
    elif [ "$enabled" = "disabled" ]; then
        enabled_display="${YELLOW}disabled${RESET}"
    elif [ "$enabled" = "static" ]; then
        enabled_display="${CYAN}static${RESET}"
    elif [ "$enabled" = "masked" ]; then
        enabled_display="${RED}masked${RESET}"
    else
        enabled_display="${RED}uninstalled${RESET}"
    fi

    local installed_display
    if [ "$installed" = "Yes" ]; then
        installed_display="${GREEN}Yes${RESET}"
    else
        installed_display="${RED}No ${RESET}"
    fi

    # 格式化輸出表格行
    printf " %-5s %-27s %-20s %-21s %-5b %-16b %-27b %-6s %s\n" \
           "${order}" "${svc}" "${source}" "${dep}" "${installed_display}" "${enabled_display}" "${status_display}" "${pid}" "${desc}"
}

# 印出單一開機階段
print_phase() {
    local phase_title="$1"
    shift
    local services=("$@")

    echo -e "${BOLD}${BLUE}${phase_title}${RESET}"
    for item in "${services[@]}"; do
        IFS='|' read -r order svc source dep desc <<< "$item"
        check_service_line "$order" "$svc" "$source" "$dep" "$desc"
    done
    echo
}

# 流程分析與相依性提醒
print_boot_flow_hints() {
    echo -e "${BOLD}${CYAN}=== 開機相依性檢查與系統健康診斷 ===${RESET}"

    # 檢查 init.service 是否正常開機自啟
    local init_enabled init_active
    init_enabled=$(systemctl is-enabled init.service 2>/dev/null || echo "disabled")
    init_active=$(systemctl is-active init.service 2>/dev/null || echo "inactive")

    if [ "$init_enabled" != "enabled" ]; then
        echo -e "  [!] ${YELLOW}警告: init.service 未設為開機自啟！${RESET}"
        echo -e "      (此服務為面板硬體初始化核心，若未啟動將導致 dbv/cdmc/auto_pipeline 後續失敗)"
        echo -e "      建議啟用: ${CYAN}sudo systemctl enable init.service${RESET}"
    else
        echo -e "  [✔] ${GREEN}init.service 開機自啟已設定${RESET} (開機硬體 I2C 初始化正常就緒)"
    fi

    # 檢查 auto_pipeline.service 與 startup_OS_demura.service 衝突
    local auto_pipe_enabled demo_enabled
    auto_pipe_enabled=$(systemctl is-enabled auto_pipeline.service 2>/dev/null || echo "disabled")
    demo_enabled=$(systemctl is-enabled startup_OS_demura.service 2>/dev/null || echo "disabled")

    if [ "$auto_pipe_enabled" = "enabled" ] && [ "$demo_enabled" = "enabled" ]; then
        echo -e "  [!] ${YELLOW}衝突警告: auto_pipeline.service 與 startup_OS_demura.service 同時為開機自啟！${RESET}"
        echo -e "      兩者皆會在階段四啟動 run_demo.sh，將造成視窗重複爭搶。建議停用 startup_OS_demura.service:"
        echo -e "      ${CYAN}sudo systemctl disable startup_OS_demura.service${RESET}"
    elif [ "$auto_pipe_enabled" = "enabled" ]; then
        echo -e "  [✔] ${GREEN}使用 auto_pipeline.service 作為主要開機自動流程${RESET} (startup_OS_demura.service 未衝突)"
    fi

    # 檢查 cdmc.service 與 cdmc-recv.service
    local cdmc_active cdmc_recv_active
    cdmc_active=$(systemctl is-active cdmc.service 2>/dev/null || echo "inactive")
    cdmc_recv_active=$(systemctl is-active cdmc-recv.service 2>/dev/null || echo "inactive")

    if [ "$cdmc_active" = "active" ]; then
        echo -e "  [✔] ${GREEN}cdmc.service 正常運行中${RESET} (CDMC 控制 Daemon 正在監聽 UART 57600 指令)"
    elif [ "$cdmc_recv_active" = "active" ]; then
        echo -e "  [i] ${YELLOW}cdmc-recv.service 運行中${RESET} (系統處於韌體更新模式，已主動接管 UART 3000000)"
    else
        echo -e "  [!] ${YELLOW}cdmc.service 目前未運行${RESET} (上位機可能無法經由 UART 進行即時控制)"
    fi

    # 檢查是否有 failed 服務
    local failed_list
    failed_list=$(systemctl list-units --state=failed --no-legend 2>/dev/null | grep -E "cdmc|init|dbv|demura|drm|clocks" | awk '{print $1}')
    if [ -n "$failed_list" ]; then
        echo -e "  [✖] ${RED}偵測到開機異常失敗服務 (Failed Units):${RESET}"
        for f in $failed_list; do
            echo -e "      - ${RED}${f}${RESET} (查看錯誤日誌: ${CYAN}journalctl -u ${f} -n 20 --no-pager${RESET})"
        done
    else
        echo -e "  [✔] ${GREEN}無任何服務發生開機失敗錯誤 (No failed units)${RESET}"
    fi
    echo
}

# 完整報告輸出
show_report() {
    clear 2>/dev/null || true
    echo "=================================================================================================================================================="
    echo -e "                         ${BOLD}系統開機流程服務狀態檢查報表 (service.sh)${RESET}  -  $(date '+%Y-%m-%d %H:%M:%S')"
    echo "=================================================================================================================================================="
    printf " ${BOLD}%-5s %-27s %-20s %-21s %-5s %-10s %-19s %-6s %s${RESET}\n" \
           "順序" "服務名稱 (Service)" "來源模組" "開機相依關係 (Deps)" "安裝" "開機自啟" "運行狀態 (Status)" "PID" "功能說明"
    echo "--------------------------------------------------------------------------------------------------------------------------------------------------"

    print_phase "▶ 階段一：底層效能與核心顯示設定 (Kernel & System Clocks)" "${PHASE1_SERVICES[@]}"
    print_phase "▶ 階段二：面板底層硬體初始化 (Panel Hardware Initialization - 必須最先就緒)" "${PHASE2_SERVICES[@]}"
    print_phase "▶ 階段三：常駐監控與通訊常駐程式 (Daemons & Hardware Monitors - 相依於階段二)" "${PHASE3_SERVICES[@]}"
    print_phase "▶ 階段四：補償校正與主畫面啟動 (Display Application & Demura Pipeline)" "${PHASE4_SERVICES[@]}"
    print_phase "▶ 階段五：線上更新模式 (On-Demand Maintenance - 互斥接管，非開機預設)" "${PHASE5_SERVICES[@]}"

    print_boot_flow_hints

    echo "=================================================================================================================================================="
    echo "  開機先後關係示意:"
    echo "    nvpmodel ─▶ [01] force-max-clocks"
    echo "    multi-user ─▶ [02] nvidia-drm-modeset"
    echo "    udev-settle ─▶ [03] init.service (I2C_Write fd) ──┬──▶ [04] dbv.service"
    echo "                                                      ├──▶ [05] cdmc.service (UART 57600)"
    echo "                                                      └──▶ [06] auto_pipeline.service ──▶ run_demo.sh"
    echo "=================================================================================================================================================="
    echo "  快捷維護命令:"
    echo "    查看日誌:   journalctl -u <服務名稱> -f"
    echo "    重啟服務:   sudo systemctl restart <服務名稱>"
    echo "    自啟/停用:  sudo systemctl enable/disable <服務名稱>"
    echo "=================================================================================================================================================="
}

# 參數處理
case "$1" in
    -w|--watch)
        echo "啟動開機流程實時監看模式 (每 2 秒更新一次，按 Ctrl+C 結束)..."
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
        echo "  $0                  依開機階段檢查並顯示所有服務狀態表格"
        echo "  $0 -w | --watch     實時監看模式 (每 2 秒自動刷新)"
        echo "  $0 -l | --log <svc> 查看指定服務的最新日誌"
        echo "  $0 -r | --restart <svc> 重啟指定服務"
        echo "  $0 -h | --help      顯示本說明"
        ;;
    *)
        show_report
        ;;
esac
