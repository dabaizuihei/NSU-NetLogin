/*
 * NSU-NetLogin cross-platform core library (pure C, no GUI dependency).
 * Original Windows implementation: L1Xu4n (https://github.com/L1Xu4n/NSU-net-autologin)
 * Cross-platform refactor: dabaizuihei (https://github.com/dabaizuihei/NSU-NetLogin)
 */
#ifndef NSU_H
#define NSU_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef NSU_VERSION
#define NSU_VERSION "2.1.3"
#endif
#define NSU_REPOSITORY_URL "https://github.com/dabaizuihei/NSU-NetLogin"
#define NSU_ORIGINAL_URL "https://github.com/L1Xu4n/NSU-net-autologin"
#define NSU_PORTAL_URL "http://2.2.2.2/"

#define NSU_ERROR_CAP 1024

/* Shared last-operation message. Written by the operation that produced it; GUI copies it
 * before crossing back to the UI thread. */
extern char nsu_error[NSU_ERROR_CAP];
void nsu_set_error(const char *fmt, ...);
const char *nsu_version(void);

/* ------------------------------------------------------------------ config */

#define NSU_CONFIG_VERSION 1

typedef struct {
    uint32_t version;
    char account[256];
    char password[256];
    char provider[16];
    char package[512];
} NsuConfig;

/* 1 = loaded and valid, 0 = missing, corrupt or unreadable. Never overwrites on failure. */
int nsu_config_load(NsuConfig *c);
int nsu_config_save(const NsuConfig *c);
int nsu_config_remove(void);
/* Named profile files in the data directory (same encryption as config.native).
 * name: 1..80 chars from [A-Za-z0-9_.], must not start with '.' or contain "..". */
int nsu_config_load_named(const char *name, NsuConfig *c);
int nsu_config_save_named(const char *name, const NsuConfig *c);
int nsu_config_remove_named(const char *name);

/* Atomic file replace using a unique per-process temp file + rename (0600 on POSIX). */
int nsu_write_file_atomic(const char *path, const void *data, size_t len);
/* Merge-save accounts_index.ini atomically: union caller slots with on-disk slots whose acct_*.native
 * still exists (deleted slots are never resurrected), merge name caches, and remove stale orphan
 * acct_*.native files older than 60 seconds. Returns 1 on success. */
int nsu_vault_save_index(const char *active_slot,
                         const char *const *slot_ids, int slot_count,
                         const char *const *name_accounts, const char *const *name_values, int name_count);
void nsu_secure_zero(void *p, size_t n);

/* App data directory (override with NSU_DATA_DIR for tests or portable runs). */
const char *nsu_data_dir(void);
void nsu_data_path(const char *name, char *out, size_t cap);
void nsu_set_data_dir(const char *dir); /* NULL restores the default; isolated tests only */
void nsu_log_write(const char *message);

/* ---------------------------------------------------------------- adapters */

typedef struct {
    int index;       /* interface index (Linux/macOS) or ifindex/luid index (Windows) */
    char name[64];   /* system interface name (en0, eth0, ...) */
    char ip[48];     /* dotted IPv4 address */
    char mac[16];    /* 12 lowercase hex digits without separators */
} NsuAdapter;

typedef struct {
    NsuAdapter wired;
    NsuAdapter wifi;
    int wired_connected; /* physical link/carrier is up even when IPv4 is not ready yet */
    int wifi_connected;
} NsuLinks;

typedef struct {
    int selected; /* 1 online, 0 offline, -1 unknown */
    int other;
    char name[128]; /* UTF-8 user name (Data.XM) from portal GetInfo; empty when unavailable */
    char package[512]; /* active package name (OIA[].Package.套餐名称) for current IP session */
    char group[64]; /* user group (Data.UG) */
    int fresh_login; /* 1 only when this call authenticated a new Login for the target account */
} NsuSessionState;

#define NSU_WIRED 1
#define NSU_WIFI 2

int nsu_network_links(NsuLinks *links);
int nsu_pick_route_adapter(const NsuLinks *links, NsuAdapter *out);
int nsu_same_adapter(const NsuAdapter *a, const NsuAdapter *b);
int nsu_mac_matches(const char *portal_mac, const char *local_mac);

/* ------------------------------------------------------------ portal protocol */

#define NSU_ACTION_CONNECT 0
#define NSU_ACTION_CHECK_ONLY 1
#define NSU_ACTION_DISCONNECT 2
#define NSU_ACTION_INSPECT 3
#define NSU_ACTION_RELOGIN 4
/* Phone-verification pending retry: probe + OpenNet only, never resend password Login. */
#define NSU_ACTION_PHONE_RETRY 5

#define NSU_STAGE_CHECKING 0
#define NSU_STAGE_WAITING 1
#define NSU_STAGE_READY 2

#define NSU_RESULT_OK 0
#define NSU_RESULT_FAILED 1
#define NSU_RESULT_CONFIG 2
#define NSU_RESULT_PHONE 3
#define NSU_RESULT_BUSY 6

#define NSU_PHONE_GUIDANCE                                                                    \
    "校园网要求电话验证，自动登录已暂停\r\n\r\n"                                              \
    "请打开验证网页，按提示完成拨号或验证码验证，再点击“上线”\r\n\r\n"                           \
    "建议在校园网网页中将本机设为常用设备，可减少后续电话验证"
#define NSU_WAIT_GUIDANCE                                                                     \
    "正在等待 Wi-Fi 或网线连接后自动登录\r\n"                                                \
    "请连接校园网 NSU-SDN，程序会在网络就绪后继续\r\n"                                         \
    "最多等待约 3 分钟；关闭此提示不影响后台等待"

typedef void (*NsuProgress)(int stage);

void nsu_reset_session(void);
/* Ask an in-flight NSU_ACTION_INSPECT in another thread to abort promptly. */
void nsu_cancel_inspect(void);
/* Abort an in-flight nsu_connect retry/wait loop from another thread (e.g. app quit).
 * Remains set until nsu_reset_connect_cancel() is called before launching the next operation. */
void nsu_cancel_connect(void);
void nsu_reset_connect_cancel(void);
/*
 * Direct socket probe (no proxy) to http://2.2.2.2/ verifying HTTP 200 and the WebCC login page.
 * Returns 1 when inside the NSU campus portal environment, 0 otherwise.
 */
int nsu_campus_probe(const NsuAdapter *adapter);
/*
 * Runs the same bounded portal protocol as the original Windows version.
 * action: NSU_ACTION_CONNECT / CHECK_ONLY / DISCONNECT / INSPECT / RELOGIN (re-authenticate target account)
 *         / PHONE_RETRY (reuse authenticated session, retry OpenNet without repeating Login).
 * selected: adapter to bind (NULL lets the function discover one from physical links).
 * old_wifi: the other adapter whose matching local session should be closed before switching.
 * status: optional session state output.
 * Returns NSU_RESULT_OK, NSU_RESULT_FAILED or NSU_RESULT_PHONE; nsu_error carries details.
 */
int nsu_connect(const NsuConfig *c, int action, NsuProgress progress, const NsuAdapter *selected,
                const NsuAdapter *old_wifi, NsuSessionState *status);
/* 1 = when max online devices (MOC) are occupied, kick one OIA session offline before going online;
 * 0 = never kick other online devices (default). Process-wide setting; set before nsu_connect. */
void nsu_set_kick_on_full(int enabled);
/* Authenticate account/password with a fresh Login and return the target account's KXTC package names
 * plus its verified display name (status->name, with status->fresh_login = 1 and status->package empty).
 * Portal GetInfo describes the IP's live online session while this IP itself is online: when
 * allow_session_switch is non-zero and nsu_online(j) == 1, the old online session on this IP is closed
 * (CloseNet on Data.IP, never OpenNet here) so KXTC/XM belong to the requested account, not that user.
 * When allow_session_switch is zero, never sends CloseNet (caller knows session already belongs to c). */
int nsu_login_list_packages(const NsuConfig *c, char packages[][512], int max_count, int *count,
                            NsuSessionState *status, int allow_session_switch);

/* --------------------------------------------------------- software update (GitHub Releases) */

typedef struct NsuUpdateInfo {
    int available;              /* 1 when release tag version is newer than NSU_VERSION */
    char version[32];           /* numeric version e.g. "2.1.0" */
    char tag[64];               /* release tag_name e.g. "v2.1.0" */
    char asset_name[128];       /* matched update package filename for current platform/arch */
    char asset_url[1024];       /* browser_download_url in NSU-NetLogin GitHub Releases */
    char sums_url[1024];        /* browser_download_url of SHA256SUMS.txt in same release */
} NsuUpdateInfo;

/* Semver core compare (ignores leading v and prerelease suffix): 1 if a>b, -1 if a<b, 0 if equal. */
int nsu_version_compare(const char *a, const char *b);
/* Parse GitHub latest-release JSON offline. Requires tag version match for package asset filename.
 * Returns 1 on valid release metadata (inspect info->available), 0 on invalid metadata/error. */
int nsu_update_parse_release(const char *json_text, const char *asset_key, NsuUpdateInfo *info);
/* Query https://api.github.com/repos/dabaizuihei/NSU-NetLogin/releases/latest via HTTPS. */
int nsu_update_check(NsuUpdateInfo *info);
/* Download matched package from repo release + verify SHA256 from release SHA256SUMS.txt.
 * Writes verified local file path into out_path. cancel_flag optional (nonzero aborts). */
int nsu_update_download(const NsuUpdateInfo *info, char *out_path, size_t out_cap, volatile int *cancel_flag);
/* Launch installer / open DMG / replace AppImage after verification.
 * Returns 1 = NSIS installer started (caller should quit app so files can be replaced);
 *         2 = macOS DMG opened; 3 = AppImage replaced in place; 4 = saved only (non-AppImage);
 *         0 = failed (nsu_error set). */
int nsu_update_apply(const char *pkg_path);

/* ----------------------------------------------------------------- autostart */

/* 1 = startup entry present, 0 = absent, -1 = unknown/read error. */
int nsu_autostart_status(void);
/* install: 1 install/update, 0 uninstall. Returns 1 on verified success. nsu_error on failure. */
int nsu_autostart_set(int install);
/* Current executable path (resolves AppImage/self-contained paths for autostart entries). */
int nsu_executable_path(char *out, size_t cap);

/* ----------------------------------------------------------- single instance */

/* Returns 1 when this process owns the instance lock, 0 when another instance is running. */
int nsu_instance_claim(const char *key);
/* Secondary instance asks the primary to show its window ("show") or recheck ("startup"). */
int nsu_instance_notify(const char *key, const char *message);
/* Non-blocking poll on the primary instance; returns 1 and fills message when one arrived. */
int nsu_instance_poll(char *message, size_t cap);
void nsu_instance_release(void);

/* --------------------------------------------------------------------- misc */

uint64_t nsu_tick_ms(void);
void nsu_sleep_ms(unsigned ms);

/* Offline self-tests (no network, isolated temp data dir). Returns 0 when all pass. */
int nsu_core_tests(void);
/* Prints the DES vector for compatibility with the original test vector; returns 0 on success. */
int nsu_print_des_vector(void);

#ifdef __cplusplus
}
#endif

#endif
