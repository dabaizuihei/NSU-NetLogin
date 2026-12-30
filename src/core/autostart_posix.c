#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>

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

static int launchctl_run(char **argv) {
    pid_t pid = fork();
    if (pid != 0) {
        int status = 0;
        if (pid < 0) return -1;
        for (;;) {
            pid_t w = waitpid(pid, &status, 0);
            if (w == pid || (w < 0 && errno != EINTR)) break;
        }
        return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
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

static int resolve_autostart_exe(char *exe, size_t cap) {
    if (!nsu_executable_path(exe, cap)) return 0;
    const char *slash = strrchr(exe, '/');
    const char *base = slash ? slash + 1 : exe;
    if (strcmp(base, "nsu") != 0) return 1;
    char candidate[1200];
    size_t dir_len = slash ? (size_t)(slash - exe) : 1u;
    if (dir_len + 32u < sizeof(candidate)) {
        snprintf(candidate, sizeof(candidate), "%.*s/NSU-NetLogin", (int)dir_len, exe);
        if (nsu_file_exists(candidate) && access(candidate, X_OK) == 0) {
            nsu_strlcpy(exe, candidate, cap);
            return 1;
        }
    }
    if (dir_len + 64u < sizeof(candidate)) {
        snprintf(candidate, sizeof(candidate), "%.*s/NSU-NetLogin.app/Contents/MacOS/NSU-NetLogin",
                 (int)dir_len, exe);
        if (nsu_file_exists(candidate) && access(candidate, X_OK) == 0) {
            nsu_strlcpy(exe, candidate, cap);
            return 1;
        }
    }
    const char *installed = "/Applications/NSU-NetLogin.app/Contents/MacOS/NSU-NetLogin";
    if (nsu_file_exists(installed) && access(installed, X_OK) == 0) {
        nsu_strlcpy(exe, installed, cap);
        return 1;
    }
    return 0;
}

static void autostart_label_target(char *out, size_t cap) {
    snprintf(out, cap, "gui/%u/com.nsu.netlogin", (unsigned)getuid());
}

static void autostart_gui_target(char *out, size_t cap) {
    snprintf(out, cap, "gui/%u", (unsigned)getuid());
}

static int launchctl_service_loaded(void) {
    char target[128];
    char *args[4];
    autostart_label_target(target, sizeof(target));
    args[0] = (char *)"launchctl"; args[1] = (char *)"print"; args[2] = target; args[3] = NULL;
    return launchctl_run(args) == 0;
}

int nsu_autostart_status(void) {
    char path[1200], exe[1024], escaped[2048], content[8192];
    size_t len = 0;
    autostart_path(path, sizeof(path));
    if (!nsu_file_exists(path)) return 0;
    if (!resolve_autostart_exe(exe, sizeof(exe))) return 0;
    if (!nsu_read_file(path, content, sizeof(content) - 1, &len) || len == 0) return 0;
    content[len < sizeof(content) ? len : sizeof(content) - 1] = '\0';
    xml_escape(exe, escaped, sizeof(escaped));
    if (!strstr(content, escaped) && !strstr(content, exe)) return 0;
    /* Plist text alone is not enough: the LaunchAgent must actually be loaded in launchd. */
    return launchctl_service_loaded() ? 1 : 0;
}

int nsu_autostart_set(int install) {
    char path[1200], exe[1024], escaped[2048], xml[4096], dir[1200], *slash;
    autostart_path(path, sizeof(path));
    if (!install) {
        char target[128];
        char *args[4];
        autostart_label_target(target, sizeof(target));
        args[0] = (char *)"launchctl"; args[1] = (char *)"bootout"; args[2] = target; args[3] = NULL;
        launchctl_run(args);
        remove(path);
        if (nsu_file_exists(path)) {
            nsu_strlcpy(nsu_error, "无法移除开机自启配置，请检查文件权限", NSU_ERROR_CAP);
            return 0;
        }
        return 1;
    }
    if (!resolve_autostart_exe(exe, sizeof(exe))) {
        nsu_strlcpy(nsu_error, "未找到图形程序，请通过图形客户端开启开机自启", NSU_ERROR_CAP);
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
        bootout_args[0] = (char *)"launchctl"; bootout_args[1] = (char *)"bootout"; bootout_args[2] = label; bootout_args[3] = NULL;
        launchctl_run(bootout_args);
        usleep(200000);
        autostart_gui_target(guid, sizeof(guid));
        bootstrap_args[0] = (char *)"launchctl"; bootstrap_args[1] = (char *)"bootstrap"; bootstrap_args[2] = guid;
        bootstrap_args[3] = path; bootstrap_args[4] = NULL;
        int rc = launchctl_run(bootstrap_args);
        if (rc != 0 && !launchctl_service_loaded()) {
            nsu_strlcpy(nsu_error, "开机自启注册失败：系统未加载自启服务，请检查系统设置中的登录项权限", NSU_ERROR_CAP);
            return 0;
        }
    }
    return launchctl_service_loaded() ? 1 : 0;
}

#else /* Linux */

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

static void autostart_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg)
        snprintf(out, cap, "%s/autostart/nsu-netlogin.desktop", xdg);
    else
        snprintf(out, cap, "%s/.config/autostart/nsu-netlogin.desktop", home && *home ? home : ".");
}

static void menu_entry_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg)
        snprintf(out, cap, "%s/applications/nsu-netlogin.desktop", xdg);
    else
        snprintf(out, cap, "%s/.local/share/applications/nsu-netlogin.desktop", home && *home ? home : ".");
}

/* Copy the AppImage icon PNG into the user's icon directories so desktop/menu icons
 * resolve even without an external AppImage integration daemon installed. */
static int install_menu_icon_png(char *out_dst, size_t cap) {
    const char *appdir = getenv("APPDIR");
    const char *home = getenv("HOME");
    if (!appdir || !*appdir || !home || !*home) return 0;
    char src[1200], dst[1400], flat_dst[1400], dir[1400];
    snprintf(src, sizeof(src), "%s/usr/share/icons/hicolor/256x256/apps/nsu-netlogin.png", appdir);
    if (!nsu_file_exists(src)) snprintf(src, sizeof(src), "%s/nsu-netlogin.png", appdir);
    if (!nsu_file_exists(src)) return 0;

    FILE *f = fopen(src, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); return 0; }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return 0; }

    snprintf(dst, sizeof(dst), "%s/.local/share/icons/hicolor/256x256/apps/nsu-netlogin.png", home);
    snprintf(dir, sizeof(dir), "%s", dst);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; nsu_mkdir_p(dir); }
    int ok = nsu_write_file_atomic(dst, buf, (size_t)sz) != 0;
    if (ok) chmod(dst, 0644);

    /* Also copy flat icon dir path for unthemed icon lookup */
    snprintf(flat_dst, sizeof(flat_dst), "%s/.local/share/icons/nsu-netlogin.png", home);
    snprintf(dir, sizeof(dir), "%s", flat_dst);
    slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; nsu_mkdir_p(dir); }
    if (nsu_write_file_atomic(flat_dst, buf, (size_t)sz)) chmod(flat_dst, 0644);

    free(buf);
    if (ok && out_dst && cap > 0) nsu_strlcpy(out_dst, dst, cap);
    return ok;
}

static void write_desktop_entry(const char *path, const char *exe, int with_startup, const char *icon_ref) {
    char escaped[2400], content[4096], dir[1200], *slash;
    exec_escape(exe, escaped, sizeof(escaped));
    if (!icon_ref || !*icon_ref) icon_ref = "nsu-netlogin";
    snprintf(content, sizeof(content),
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Version=1.0\n"
             "Name=NSU-NetLogin\n"
             "Comment=Campus network login client\n"
             "Exec=%s%s\n"
             "Icon=%s\n"
             "Terminal=false\n"
             "StartupNotify=false\n"
             "StartupWMClass=NSU-NetLogin\n"
             "Categories=Network;\n"
             "X-GNOME-Autostart-enabled=true\n",
             escaped, with_startup ? " --startup" : "", icon_ref);
    nsu_strlcpy(dir, path, sizeof(dir));
    slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        nsu_mkdir_p(dir);
    }
    if (nsu_write_file_atomic(path, content, strlen(content))) {
        /* Standard desktop entry permissions (atomic helper defaults to 0600). */
        chmod(path, 0644);
    }
}

/* Resolve GUI binary for autostart: prefer $APPIMAGE (handled by nsu_executable_path) or the
 * current GUI executable; when invoked from bare `nsu` CLI use sibling GUI NSU-NetLogin. */
static int resolve_autostart_exe(char *exe, size_t cap, int quiet) {
    if (!nsu_executable_path(exe, cap)) return 0;
    const char *slash = strrchr(exe, '/');
    const char *base = slash ? slash + 1 : exe;
    if (strcmp(base, "nsu") != 0) return 1;
    char candidate[1200];
    size_t dir_len = slash ? (size_t)(slash - exe) : 1u;
    if (dir_len + 32u < sizeof(candidate)) {
        snprintf(candidate, sizeof(candidate), "%.*s/NSU-NetLogin", (int)dir_len, exe);
        if (!nsu_file_exists(candidate) || access(candidate, X_OK) != 0) {
            if (!quiet) nsu_strlcpy(nsu_error, "未找到图形程序，请通过图形客户端开启开机自启", NSU_ERROR_CAP);
            return 0;
        }
        nsu_strlcpy(exe, candidate, cap);
        return 1;
    }
    if (!quiet) nsu_strlcpy(nsu_error, "未找到图形程序，请通过图形客户端开启开机自启", NSU_ERROR_CAP);
    return 0;
}

int nsu_autostart_status(void) {
    char path[1200], exe[1024], escaped[2400], expected_exec[2800], content[8192];
    size_t len = 0;
    autostart_path(path, sizeof(path));
    if (!nsu_file_exists(path)) return 0;
    if (!resolve_autostart_exe(exe, sizeof(exe), 1)) return 0;
    if (access(exe, X_OK) != 0) return 0;
    if (!nsu_read_file(path, content, sizeof(content) - 1, &len) || len == 0) return 0;
    content[len < sizeof(content) ? len : sizeof(content) - 1] = '\0';
    if (strstr(content, "Hidden=true") || strstr(content, "X-GNOME-Autostart-enabled=false")) return 0;
    exec_escape(exe, escaped, sizeof(escaped));
    snprintf(expected_exec, sizeof(expected_exec), "Exec=%s --startup", escaped);
    size_t elen = strlen(expected_exec);
    /* Match the exact Exec= line and target executable, never the Name=NSU-NetLogin line. */
    const char *p = content;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t ll = nl ? (size_t)(nl - p) : strlen(p);
        while (ll > 0 && (p[ll - 1] == '\r' || p[ll - 1] == ' ')) ll--;
        if (ll == elen && strncmp(p, expected_exec, elen) == 0) return 1;
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

int nsu_autostart_set(int install) {
    char path[1200], menu_path[1200], exe[1024];
    autostart_path(path, sizeof(path));
    if (!install) {
        remove(path);
        if (nsu_file_exists(path)) {
            nsu_strlcpy(nsu_error, "无法移除开机自启配置，请检查文件权限", NSU_ERROR_CAP);
            return 0;
        }
        return 1;
    }
    if (!resolve_autostart_exe(exe, sizeof(exe), 0)) {
        if (!nsu_error[0])
            nsu_strlcpy(nsu_error, "无法确定程序路径，不能注册开机自启", NSU_ERROR_CAP);
        return 0;
    }
    write_desktop_entry(path, exe, 1, "nsu-netlogin");
    if (!nsu_file_exists(path) || nsu_autostart_status() != 1) {
        nsu_strlcpy(nsu_error, "开机自启配置写入失败，请检查用户目录权限", NSU_ERROR_CAP);
        return 0;
    }
    /* Also write an app-menu entry so GNOME users (no legacy tray icon) can relaunch from the
     * app list to show the hidden background window via single-instance activation. */
    char icon_dst[1400] = {0};
    install_menu_icon_png(icon_dst, sizeof(icon_dst));
    menu_entry_path(menu_path, sizeof(menu_path));
    write_desktop_entry(menu_path, exe, 0, icon_dst[0] ? icon_dst : "nsu-netlogin");
    return 1;
}

#endif

int nsu_autostart_tests(void) {
#ifdef __APPLE__
    return 1;
#else
    char tmp[512], home[600], cfg_home[700], data_home[700], path[1200], menu_path[1200];
    snprintf(tmp, sizeof(tmp), "/tmp/nsu-autostart-test-%ld", (long)getpid());
    if (snprintf(home, sizeof(home), "%s/home", tmp) >= (int)sizeof(home)) return 0;
    if (snprintf(cfg_home, sizeof(cfg_home), "%s/.config", home) >= (int)sizeof(cfg_home)) return 0;
    if (snprintf(data_home, sizeof(data_home), "%s/.local/share", home) >= (int)sizeof(data_home)) return 0;
    nsu_mkdir_p(cfg_home);
    nsu_mkdir_p(data_home);

    const char *old_xdg_cfg = getenv("XDG_CONFIG_HOME");
    const char *old_xdg_data = getenv("XDG_DATA_HOME");
    const char *old_home = getenv("HOME");
    char saved_cfg[1200] = {0}, saved_data[1200] = {0}, saved_home[1200] = {0};
    if (old_xdg_cfg) nsu_strlcpy(saved_cfg, old_xdg_cfg, sizeof(saved_cfg));
    if (old_xdg_data) nsu_strlcpy(saved_data, old_xdg_data, sizeof(saved_data));
    if (old_home) nsu_strlcpy(saved_home, old_home, sizeof(saved_home));

    setenv("HOME", home, 1);
    setenv("XDG_CONFIG_HOME", cfg_home, 1);
    setenv("XDG_DATA_HOME", data_home, 1);

    int ok = nsu_autostart_set(1) == 1 && nsu_autostart_status() == 1;
    autostart_path(path, sizeof(path));
    menu_entry_path(menu_path, sizeof(menu_path));
    struct stat st;
    if (stat(path, &st) != 0 || (st.st_mode & 0777) != 0644) ok = 0;
    if (!nsu_file_exists(menu_path)) ok = 0;

    char content[4096];
    char sub[1200];
    size_t len = 0;
    if (ok && nsu_read_file(menu_path, content, sizeof(content) - 1, &len)) {
        content[len] = '\0';
        if (strstr(content, "--startup")) ok = 0;
    }
    /* Item 6 regression: Name=NSU-NetLogin alone must not count as enabled when Exec is wrong. */
    {
        const char *fake = "[Desktop Entry]\nType=Application\nName=NSU-NetLogin\n"
                           "Exec=\"/nonexistent/nsu-netlogin\" --startup\n";
        if (nsu_write_file_atomic(path, fake, strlen(fake))) {
            if (nsu_autostart_status() != 0) ok = 0;
            remove(path);
        } else ok = 0;
    }
    if (nsu_autostart_set(0) != 1 || nsu_autostart_status() != 0 || nsu_file_exists(path)) ok = 0;
    if (!nsu_file_exists(menu_path)) ok = 0;

    remove(path);
    remove(menu_path);
    snprintf(sub, sizeof(sub), "%s/.local/share/icons/hicolor/256x256/apps/nsu-netlogin.png", home); remove(sub);
    snprintf(sub, sizeof(sub), "%s/.local/share/icons/hicolor/256x256/apps", home); rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/.local/share/icons/hicolor/256x256", home); rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/.local/share/icons/hicolor", home); rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/.local/share/icons/nsu-netlogin.png", home); remove(sub);
    snprintf(sub, sizeof(sub), "%s/.local/share/icons", home); rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/autostart", cfg_home); rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/applications", data_home); rmdir(sub);
    rmdir(cfg_home);
    rmdir(data_home);
    snprintf(sub, sizeof(sub), "%s/.local", home); rmdir(sub);
    rmdir(home);
    rmdir(tmp);

    if (saved_cfg[0]) setenv("XDG_CONFIG_HOME", saved_cfg, 1); else unsetenv("XDG_CONFIG_HOME");
    if (saved_data[0]) setenv("XDG_DATA_HOME", saved_data, 1); else unsetenv("XDG_DATA_HOME");
    if (saved_home[0]) setenv("HOME", saved_home, 1); else unsetenv("HOME");
    return ok;
#endif
}

