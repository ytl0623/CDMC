#!/bin/bash
# 換片重啟腳本 (依序重啟 init -> auto_pipeline -> fd.service)
set -e

LOG_PREFIX="[Reload $(date +'%Y-%m-%d %T')]"
echo "${LOG_PREFIX} === 啟動換片重啟流程 ==="

echo "${LOG_PREFIX} 1. 重新執行 init.service (Panel Init) ..."
systemctl restart init.service

echo "${LOG_PREFIX} 2. 重新執行 auto_pipeline.service (Auto Pipeline & Demura) ..."
systemctl restart auto_pipeline.service

echo "${LOG_PREFIX} 3. 重新執行 fd.service (FD Viewer) ..."
systemctl restart fd.service

echo "${LOG_PREFIX} === 換片重啟流程全部完成！ ==="
