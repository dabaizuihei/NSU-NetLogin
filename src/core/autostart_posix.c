#include "core.h"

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

int nsu_autostart_status(void) {
    char path[1200];
    autostart_path(path, sizeof(path));
    return nsu_file_exists(path) ? 1 : 0;
}

int nsu_autostart_set(int install) {
    char path[1200], exe[1024], escaped[2048], xml[4096], dir[1200], *slash;
    autostart_path(path, sizeof(path));
    if (!install) {
        remove(path);
        if (nsu_file_exists(path)) {
            nsu_strlcpy(nsu_error, "无法移除开机自启配置，请检查文件权限。", NSU_ERROR_CAP);
            return 0;
        }
        return 1;
    }
    if (!nsu_executable_path(exe, sizeof(exe))) {
        nsu_strlcpy(nsu_error, "无法确定程序路径，不能注册开机自启。", NSU_ERROR_CAP);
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
        nsu_strlcpy(nsu_error, "开机自启配置写入失败，请检查用户目录权限。", NSU_ERROR_CAP);
        return 0;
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
    char path[1200];
    autostart_path(path, sizeof(path));
    return nsu_file_exists(path) ? 1 : 0;
}

int nsu_autostart_set(int install) {
    char path[1200], exe[1024], escaped[2400], content[4096], dir[1200], *slash;
    autostart_path(path, sizeof(path));
    if (!install) {
        remove(path);
        if (nsu_file_exists(path)) {
            nsu_strlcpy(nsu_error, "无法移除开机自启配置，请检查文件权限。", NSU_ERROR_CAP);
            return 0;
        }
        return 1;
    }
    if (!nsu_executable_path(exe, sizeof(exe))) {
        nsu_strlcpy(nsu_error, "无法确定程序路径，不能注册开机自启。", NSU_ERROR_CAP);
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
             "Name=NSU 校园网自动登录\n"
             "Comment=成都东软学院校园网自动登录\n"
             "Exec=%s --startup\n"
             "Icon=nsu-netlogin\n"
             "Terminal=false\n"
             "Categories=Network;\n"
             "X-GNOME-Autostart-enabled=true\n",
             escaped);
    if (!nsu_write_file_atomic(path, content, strlen(content)) || !nsu_file_exists(path)) {
        nsu_strlcpy(nsu_error, "开机自启配置写入失败，请检查用户目录权限。", NSU_ERROR_CAP);
        return 0;
    }
    return 1;
}

#endif
