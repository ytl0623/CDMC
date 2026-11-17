#ifndef FT4222_LOCK_H
#define FT4222_LOCK_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define FT4222_LOCK_PATH "/tmp/ft4222.lock"
#define FT4222_LOCK_ENV  "FT4222_LOCK_HELD"

/*
 * 取得全域 FT4222 互斥鎖 (/tmp/ft4222.lock)，避免多個服務或工具同時存取 FT4222。
 * 回傳值:
 *   >= 0 : 成功取得之 lock fd (結束後須呼叫 ft4222_lock_release)
 *   -2   : 父行程已持有鎖 (FT4222_LOCK_HELD=1)，不需重複上鎖
 *   -1   : 開啟或上鎖失敗 (不阻塞原本流程)
 */
static inline int ft4222_lock_acquire(const char *caller)
{
    const char *held = getenv(FT4222_LOCK_ENV);
    int flags = O_CREAT | O_RDWR;
    int fd;

    if (held && strcmp(held, "1") == 0)
        return -2;

#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif

    fd = open(FT4222_LOCK_PATH, flags, 0666);
    if (fd < 0) {
        fprintf(stderr, "[WARN] (%s) 無法開啟 FT4222 鎖檔 %s: %s\n",
                caller ? caller : "ft4222", FT4222_LOCK_PATH, strerror(errno));
        return -1;
    }

#ifndef O_CLOEXEC
    fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif

    /* 確保非 root 使用者 (如桌面使用者執行 main.py) 也能共用同一個鎖檔 */
    if (fchmod(fd, 0666) != 0) {
        /* 若非擁有者可能出現 EPERM，忽略即可 */
    }

    if (flock(fd, LOCK_EX | LOCK_NB) == 0)
        return fd;

    if (errno == EWOULDBLOCK) {
        fprintf(stderr, "[LOCK] (%s) 等待其他 FT4222 作業完成...\n",
                caller ? caller : "ft4222");
        while (flock(fd, LOCK_EX) != 0) {
            if (errno == EINTR)
                continue;
            fprintf(stderr, "[WARN] (%s) flock 失敗: %s\n",
                    caller ? caller : "ft4222", strerror(errno));
            close(fd);
            return -1;
        }
        fprintf(stderr, "[LOCK] (%s) 已取得 FT4222 存取權\n",
                caller ? caller : "ft4222");
        return fd;
    }

    fprintf(stderr, "[WARN] (%s) flock(LOCK_NB) 失敗: %s\n",
            caller ? caller : "ft4222", strerror(errno));
    close(fd);
    return -1;
}

static inline void ft4222_lock_release(int fd)
{
    if (fd >= 0) {
        flock(fd, LOCK_UN);
        close(fd);
    }
}

#endif /* FT4222_LOCK_H */
