#include "core.h"
#include <errno.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <limits.h>
#endif

int nsu_executable_path(char *out, size_t cap) {
#ifdef __APPLE__
    char raw[PATH_MAX], resolved[PATH_MAX];
    uint32_t size = sizeof(raw);
    if (_NSGetExecutablePath(raw, &size) != 0)
        return 0;
    if (!realpath(raw, resolved))
        nsu_strlcpy(resolved, raw, sizeof(resolved));
    nsu_strlcpy(out, resolved, cap);
    return 1;
#else
    ssize_t n;
    const char *appimage = getenv("APPIMAGE");
    if (appimage && *appimage) {
        nsu_strlcpy(out, appimage, cap);
        return 1;
    }
    n = readlink("/proc/self/exe", out, cap - 1);
    if (n <= 0)
        return 0;
    out[n] = '\0';
    return 1;
#endif
}

#ifdef __APPLE__

static void autostart_path(char *out, size_t cap) {
    const char *home = getenv("HOME");
    snprintf(out, cap, "%s/Library/LaunchAgents/com.nsu.netlogin.plist", home && *home ? home : ".");
}

static void xml_escape(const char *s, char *out, size_t cap) {
    size_t used = 0;
    while (*s && used + 7 < cap) {
        const char *piece = NULL;
        switch (*s) {
        case '&': piece = "&amp;"; break;
        case '<': piece = "&lt;"; break;
        case '>': piece = "&gt;"; break;
        default: break;
        }
        if (piece) {
            size_t n = strlen(piece);
            memcpy(out + used, piece, n);
            used += n;
        } else {
            out[used++] = *s;
        }
        s++;
    }
    out[used] = '\0';
}

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>

static void launchctl_run(char **argv) {
    pid_t pid = fork();
    if (pid != 0) {
        int status = 0;
        if (pid > 0) {
            for (;;) {
                pid_t w = waitpid(pid, &status, 0);
                if (w == pid || (w < 0 && errno != EINTR)) break;
            }
        }
        return;
    }
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
        dup2(devnull, STDOUT_FILENO);
        dup2(devnull, STDERR_FILENO);
        if (devnull > 2) close(devnull);
    }
    execv("/bin/launchctl", argv);
    _exit(127);
}

static void autostart_label_target(char *out, size_t cap) {
    snprintf(out, cap, "gui/%u/com.nsu.netlogin", (unsigned)getuid());
}

static void autostart_gui_target(char *out, size_t cap) {
    snprintf(out, cap, "gui/%u", (unsigned)getuid());
}

int nsu_autostart_status(void) {
    char path[1200], exe[1024], escaped[2048], content[8192];
    size_t len = 0;
    autostart_path(path, sizeof(path));
    if (!nsu_file_exists(path)) return 0;
    if (!nsu_executable_path(exe, sizeof(exe))) return 0;
    if (!nsu_read_file(path, content, sizeof(content) - 1, &len) || len == 0) return 0;
    content[len < sizeof(content) ? len : sizeof(content) - 1] = '\0';
    xml_escape(exe, escaped, sizeof(escaped));
    return (strstr(content, escaped) || strstr(content, exe)) ? 1 : 0;
}

int nsu_autostart_set(int install) {
    char path[1200], exe[1024], escaped[2048], xml[4096], dir[1200], *slash;
    autostart_path(path, sizeof(path));
    if (!install) {
        char target[128];
        char *args[4];
        autostart_label_target(target, sizeof(target));
        args[0] = "launchctl"; args[1] = "bootout"; args[2] = target; args[3] = NULL;
        launchctl_run(args);
        remove(path);
        if (nsu_file_exists(path)) {
            nsu_strlcpy(nsu_error, "无法移除开机自启配置，请检查文件权限", NSU_ERROR_CAP);
            return 0;
        }
        return 1;
    }
    if (!nsu_executable_path(exe, sizeof(exe))) {
        nsu_strlcpy(nsu_error, "无法确定程序路径，不能注册开机自启", NSU_ERROR_CAP);
        return 0;
    }
    nsu_strlcpy(dir, path, sizeof(dir));
    slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        nsu_mkdir_p(dir);
    }
    xml_escape(exe, escaped, sizeof(escaped));
    snprintf(xml, sizeof(xml),
             "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
             "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
             "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
             "<plist version=\"1.0\">\n"
             "<dict>\n"
             "  <key>Label</key><string>com.nsu.netlogin</string>\n"
             "  <key>ProgramArguments</key><array><string>%s</string><string>--startup</string></array>\n"
             "  <key>RunAtLoad</key><true/>\n"
             "  <key>KeepAlive</key><false/>\n"
             "  <key>ProcessType</key><string>Interactive</string>\n"
             "  <key>LimitLoadToSessionType</key><string>Aqua</string>\n"
             "</dict>\n"
             "</plist>\n",
             escaped);
    if (!nsu_write_file_atomic(path, xml, strlen(xml)) || !nsu_file_exists(path)) {
        nsu_strlcpy(nsu_error, "开机自启配置写入失败，请检查用户目录权限", NSU_ERROR_CAP);
        return 0;
    }
    {
        char label[160], guid[64];
        char *bootout_args[4], *bootstrap_args[5];
        autostart_label_target(label, sizeof(label));
        bootout_args[0] = "launchctl"; bootout_args[1] = "bootout"; bootout_args[2] = label; bootout_args[3] = NULL;
        launchctl_run(bootout_args);
        autostart_gui_target(guid, sizeof(guid));
        bootstrap_args[0] = "launchctl"; bootstrap_args[1] = "bootstrap"; bootstrap_args[2] = guid;
        bootstrap_args[3] = path; bootstrap_args[4] = NULL;
        launchctl_run(bootstrap_args);
    }
    return 1;
}

#else /* Linux */

static void autostart_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg)
        snprintf(out, cap, "%s/autostart/nsu-netlogin.desktop", xdg);
    else
        snprintf(out, cap, "%s/.config/autostart/nsu-netlogin.desktop", home && *home ? home : ".");
}

static void exec_escape(const char *in, char *out, size_t cap) {
    size_t used = 0;
    if (used + 2 < cap)
        out[used++] = '"';
    for (; *in && used + 4 < cap; in++) {
        if (*in == '"' || *in == '\\' || *in == '$' || *in == '`') {
            out[used++] = '\\';
            out[used++] = *in;
        } else if (*in == '%') {
            out[used++] = '%';
            out[used++] = '%';
        } else {
            out[used++] = *in;
        }
    }
    if (used + 2 < cap)
        out[used++] = '"';
    out[used] = '\0';
}

int nsu_autostart_status(void) {
    char path[1200], exe[1024], escaped[2400], content[8192];
    size_t len = 0;
    autostart_path(path, sizeof(path));
    if (!nsu_file_exists(path)) return 0;
    if (!nsu_executable_path(exe, sizeof(exe))) return 0;
    if (!nsu_read_file(path, content, sizeof(content) - 1, &len) || len == 0) return 0;
    content[len < sizeof(content) ? len : sizeof(content) - 1] = '\0';
    exec_escape(exe, escaped, sizeof(escaped));
    return (strstr(content, escaped) || strstr(content, exe)) ? 1 : 0;
}

int nsu_autostart_set(int install) {
    char path[1200], exe[1024], escaped[2400], content[4096], dir[1200], *slash;
    autostart_path(path, sizeof(path));
    if (!install) {
        remove(path);
        if (nsu_file_exists(path)) {
            nsu_strlcpy(nsu_error, "无法移除开机自启配置，请检查文件权限", NSU_ERROR_CAP);
            return 0;
        }
        return 1;
    }
    if (!nsu_executable_path(exe, sizeof(exe))) {
        nsu_strlcpy(nsu_error, "无法确定程序路径，不能注册开机自启", NSU_ERROR_CAP);
        return 0;
    }
    nsu_strlcpy(dir, path, sizeof(dir));
    slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        nsu_mkdir_p(dir);
    }
    exec_escape(exe, escaped, sizeof(escaped));
    snprintf(content, sizeof(content),
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Version=1.0\n"
             "Name=NSU-NetLogin\n"
             "Comment=成都东软学院校园网自动登录\n"
             "Exec=%s --startup\n"
             "Icon=nsu-netlogin\n"
             "Terminal=false\n"
             "Categories=Network;\n"
             "X-GNOME-Autostart-enabled=true\n",
             escaped);
    if (!nsu_write_file_atomic(path, content, strlen(content)) || !nsu_file_exists(path)) {
        nsu_strlcpy(nsu_error, "开机自启配置写入失败，请检查用户目录权限", NSU_ERROR_CAP);
        return 0;
    }
    return 1;
}

#endif
