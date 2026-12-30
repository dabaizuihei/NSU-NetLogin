#include "core.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int nsu_https_download_file(const char *url, const char *dest_path, unsigned timeout_sec, volatile int *cancel_flag, char *final_url, size_t final_url_cap) {
    char url_tmp[1200];
    if (final_url && final_url_cap) final_url[0] = 0;
    nsu_set_error("");
    if (!url || strncmp(url, "https://", 8) != 0 || !dest_path) {
        nsu_set_error("非法的下载地址");
        return 0;
    }
    if (timeout_sec == 0 || timeout_sec > 600) timeout_sec = 60;
    char tstr[16], tconn[8] = "10";
    snprintf(tstr, sizeof(tstr), "%u", timeout_sec);
    snprintf(url_tmp, sizeof(url_tmp), "%s.url", dest_path);
    remove(url_tmp);

    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        int urlfd = open(url_tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (devnull >= 0) { (void)dup2(devnull, 2); if (devnull > 2) close(devnull); }
        if (urlfd >= 0) { (void)dup2(urlfd, 1); if (urlfd > 2) close(urlfd); }
        execlp("curl", "curl", "-fSL", "--connect-timeout", tconn, "--max-time", tstr,
               "-A", "NSU-NetLogin/" NSU_VERSION, "-w", "%{url_effective}", "-o", dest_path, "--", url, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        nsu_set_error("无法启动下载进程");
        return 0;
    }

    uint64_t deadline = nsu_tick_ms() + (uint64_t)(timeout_sec + 10) * 1000u;
    int status = 0, done = 0, killed = 0;
    while (!done) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) { done = 1; break; }
        if (w < 0 && errno != EINTR) break;
        int cancel_now = cancel_flag && *cancel_flag;
        if (!killed && (cancel_now || nsu_tick_ms() >= deadline)) {
            kill(pid, SIGTERM);
            killed = 1;
        }
        if (killed && nsu_tick_ms() >= deadline - 1000u) {
            kill(pid, SIGKILL);
        }
        nsu_sleep_ms(100);
    }
    if (final_url && final_url_cap) {
        FILE *uf = fopen(url_tmp, "rb");
        if (uf) {
            size_t n = fread(final_url, 1, final_url_cap - 1, uf);
            final_url[n] = 0;
            fclose(uf);
        }
    }
    remove(url_tmp);
    if (killed || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        remove(dest_path);
        nsu_set_error(cancel_flag && *cancel_flag ? "下载已取消" : "curl 下载失败");
        return 0;
    }
    struct stat st;
    if (stat(dest_path, &st) != 0 || st.st_size <= 0) {
        remove(dest_path);
        nsu_set_error("下载文件为空");
        return 0;
    }
    return 1;
}
