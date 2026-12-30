#include "core.h"
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <shlobj.h>
#include <taskschd.h>
#include <sddl.h>
#include <oleauto.h>

static __declspec(thread) HRESULT task_error;
static __declspec(thread) const WCHAR *task_stage;

static void to_utf8(const WCHAR *w, char *out, size_t cap) {
    if (!w || !cap) {
        if (cap)
            out[0] = '\0';
        return;
    }
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL))
        out[0] = '\0';
    out[cap - 1] = '\0';
}

static int xml_escape(const WCHAR *s, WCHAR *out, size_t cap) {
    size_t used = 0;
    out[0] = 0;
    while (*s) {
        const WCHAR *piece = L"";
        WCHAR one[2] = {*s++, 0};
        switch (one[0]) {
        case L'&': piece = L"&amp;"; break;
        case L'<': piece = L"&lt;"; break;
        case L'>': piece = L"&gt;"; break;
        case L'"': piece = L"&quot;"; break;
        default: piece = one; break;
        }
        size_t len = wcslen(piece);
        if (used + len + 1 >= cap)
            return 0;
        wcscpy(out + used, piece);
        used += len;
    }
    return 1;
}

static int missing(HRESULT h) {
    return h == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || h == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
}

static int lookup_task(ITaskFolder *folder, const WCHAR *name) {
    BSTR task_name = SysAllocString(name);
    IRegisteredTask *task = NULL;
    HRESULT h = task_name ? ITaskFolder_GetTask(folder, task_name, &task) : E_OUTOFMEMORY;
    if (task)
        IRegisteredTask_Release(task);
    SysFreeString(task_name);
    if (FAILED(h) && !missing(h))
        task_error = h;
    return SUCCEEDED(h) ? 1 : (missing(h) ? 0 : -1);
}

static int remove_file(const WCHAR *path) {
    if (!DeleteFileW(path) && !missing(HRESULT_FROM_WIN32(GetLastError())))
        return 0;
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
        return 0;
    return missing(HRESULT_FROM_WIN32(GetLastError()));
}

static int verify_task(ITaskFolder *folder, BSTR name, const WCHAR *exe, int disabled) {
    IRegisteredTask *task = NULL;
    ITaskDefinition *definition = NULL;
    IActionCollection *actions = NULL;
    IAction *action = NULL;
    IExecAction *exec = NULL;
    ITriggerCollection *triggers = NULL;
    ITrigger *trigger = NULL;
    ITaskSettings *settings = NULL;
    BSTR path = NULL, arguments = NULL, limit = NULL;
    LONG count = 0;
    VARIANT_BOOL enabled = VARIANT_FALSE;
    int ok = 0, logon = 0, unlock = 0;
    HRESULT h = ITaskFolder_GetTask(folder, name, &task);
    if (FAILED(h))
        goto done;
    h = IRegisteredTask_get_Enabled(task, &enabled);
    if (FAILED(h) || (enabled != VARIANT_FALSE) == disabled)
        goto done;
    h = IRegisteredTask_get_Definition(task, &definition);
    if (FAILED(h))
        goto done;
    h = ITaskDefinition_get_Settings(definition, &settings);
    if (FAILED(h))
        goto done;
    h = ITaskSettings_get_ExecutionTimeLimit(settings, &limit);
    if (FAILED(h) || !limit || wcscmp(limit, L"PT0S"))
        goto done;
    h = ITaskDefinition_get_Actions(definition, &actions);
    if (FAILED(h))
        goto done;
    h = IActionCollection_get_Count(actions, &count);
    if (FAILED(h) || count != 1)
        goto done;
    h = IActionCollection_get_Item(actions, 1, &action);
    if (FAILED(h))
        goto done;
    h = IAction_QueryInterface(action, &IID_IExecAction, (void **)&exec);
    if (FAILED(h))
        goto done;
    h = IExecAction_get_Path(exec, &path);
    if (FAILED(h) || !path || _wcsicmp(path, exe))
        goto done;
    h = IExecAction_get_Arguments(exec, &arguments);
    if (FAILED(h) || !arguments || wcscmp(arguments, L"--startup"))
        goto done;
    h = ITaskDefinition_get_Triggers(definition, &triggers);
    if (FAILED(h))
        goto done;
    h = ITriggerCollection_get_Count(triggers, &count);
    if (FAILED(h) || count != 2)
        goto done;
    for (LONG i = 1; i <= count; i++) {
        TASK_TRIGGER_TYPE2 type;
        h = ITriggerCollection_get_Item(triggers, i, &trigger);
        if (FAILED(h))
            goto done;
        h = ITrigger_get_Type(trigger, &type);
        if (FAILED(h))
            goto done;
        if (type == TASK_TRIGGER_LOGON)
            logon = 1;
        if (type == TASK_TRIGGER_SESSION_STATE_CHANGE) {
            ISessionStateChangeTrigger *session = NULL;
            TASK_SESSION_STATE_CHANGE_TYPE change;
            h = ITrigger_QueryInterface(trigger, &IID_ISessionStateChangeTrigger, (void **)&session);
            if (FAILED(h))
                goto done;
            h = ISessionStateChangeTrigger_get_StateChange(session, &change);
            ISessionStateChangeTrigger_Release(session);
            if (FAILED(h))
                goto done;
            unlock = change == TASK_SESSION_UNLOCK;
        }
        ITrigger_Release(trigger);
        trigger = NULL;
    }
    ok = logon && unlock;
done:
    if (!ok)
        task_error = FAILED(h) ? h : E_FAIL;
    if (trigger) ITrigger_Release(trigger);
    if (triggers) ITriggerCollection_Release(triggers);
    if (exec) IExecAction_Release(exec);
    if (action) IAction_Release(action);
    if (actions) IActionCollection_Release(actions);
    if (definition) ITaskDefinition_Release(definition);
    if (settings) ITaskSettings_Release(settings);
    if (task) IRegisteredTask_Release(task);
    SysFreeString(path);
    SysFreeString(arguments);
    SysFreeString(limit);
    return ok;
}

/* Resolve GUI binary for autostart: when invoked from CLI nsu.exe, redirect to sibling
 * NSU-NetLogin.exe so logon tasks do not run the CLI with --startup and exit immediately. */
static int resolve_autostart_exe_w(WCHAR *out, size_t cap) {
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    if (!n || n >= cap) return 0;
    WCHAR *slash = wcsrchr(out, L'\\');
    const WCHAR *base = slash ? slash + 1 : out;
    if (_wcsicmp(base, L"nsu.exe") != 0) return 1;
    if (!slash) return 0;
    size_t dir_len = (size_t)(slash - out);
    static const WCHAR leaf[] = L"\\NSU-NetLogin.exe";
    if (dir_len + sizeof(leaf) / sizeof(leaf[0]) >= cap) return 0;
    WCHAR candidate[MAX_PATH];
    wcsncpy(candidate, out, dir_len);
    candidate[dir_len] = L'\0';
    wcscat(candidate, leaf);
    DWORD attr = GetFileAttributesW(candidate);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    wcscpy(out, candidate);
    return 1;
}

/* mode 3 queries, mode 2 validates XML, mode 1 installs, mode 0 uninstalls. */
static int task_operation(int install, const WCHAR *test_name) {
    ITaskService *service = NULL;
    ITaskFolder *folder = NULL;
    IRegisteredTask *registered = NULL;
    VARIANT empty, user;
    HRESULT h = E_FAIL;
    HANDLE token = NULL;
    BYTE buf[512];
    DWORD size = 0, length;
    LPWSTR sid = NULL;
    BSTR root = NULL, task_name = NULL, task_xml = NULL;
    WCHAR name[160], exe[MAX_PATH], escaped[1600], xml[8192], link[MAX_PATH];
    int ok = install == 3 ? -1 : 0;
    int com = 0;
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(init))
        com = 1;
    VariantInit(&empty);
    VariantInit(&user);
    task_error = S_OK;
    task_stage = L"读取当前用户";
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) ||
        !GetTokenInformation(token, TokenUser, buf, sizeof(buf), &size) ||
        !ConvertSidToStringSidW(((TOKEN_USER *)buf)->User.Sid, &sid)) {
        h = HRESULT_FROM_WIN32(GetLastError());
        goto done;
    }
    swprintf(name, 160, L"NSU-net-autologin-%s", sid);
    if (test_name)
        wcsncpy(name, test_name, 159), name[159] = 0;
    root = SysAllocString(L"\\");
    task_name = SysAllocString(name);
    user.vt = VT_BSTR;
    user.bstrVal = SysAllocString(sid);
    if (!root || !task_name || !user.bstrVal) {
        h = E_OUTOFMEMORY;
        goto done;
    }
    task_stage = L"连接任务计划程序";
    h = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (void **)&service);
    if (FAILED(h))
        goto done;
    h = ITaskService_Connect(service, empty, empty, empty, empty);
    if (FAILED(h))
        goto done;
    h = ITaskService_GetFolder(service, root, &folder);
    if (FAILED(h))
        goto done;
    task_stage = L"读取自启动任务";
    if (install == 3) {
        ok = lookup_task(folder, name);
        if (ok >= 0 && !test_name) {
            h = SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, 0, link);
            if (FAILED(h)) {
                ok = -1;
                goto done;
            }
            wcscat(link, L"\\CampusNetworkLogin.lnk");
            if (GetFileAttributesW(link) != INVALID_FILE_ATTRIBUTES)
                ok = 1;
            else {
                h = HRESULT_FROM_WIN32(GetLastError());
                if (!missing(h))
                    ok = -1;
                else
                    h = S_OK;
            }
        }
    } else if (!install) {
        int state = lookup_task(folder, name);
        if (state < 0) {
            h = task_error;
            goto done;
        }
        task_stage = L"删除自启动任务";
        if (state == 1) {
            h = ITaskFolder_DeleteTask(folder, task_name, 0);
            if (FAILED(h) && !missing(h))
                goto done;
        }
        task_stage = L"核对卸载结果";
        ok = lookup_task(folder, name) == 0;
    } else {
        task_stage = L"准备自启动任务";
        length = resolve_autostart_exe_w(exe, MAX_PATH) ? (DWORD)wcslen(exe) : 0;
        if (!length) {
            h = HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
            goto done;
        }
        if (!xml_escape(exe, escaped, 1600)) {
            h = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
            goto done;
        }
        swprintf(xml, 8192,
                 L"<?xml version=\"1.0\"?><Task version=\"1.2\" "
                 L"xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\"><Triggers><LogonTrigger>"
                 L"<Enabled>true</Enabled><UserId>%s</UserId></LogonTrigger><SessionStateChangeTrigger>"
                 L"<Enabled>true</Enabled><StateChange>SessionUnlock</StateChange><UserId>%s</UserId>"
                 L"</SessionStateChangeTrigger></Triggers><Principals><Principal id=\"Author\"><UserId>%s"
                 L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel>"
                 L"</Principal></Principals><Settings><MultipleInstancesPolicy>IgnoreNew</"
                 L"MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
                 L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><StartWhenAvailable>true</"
                 L"StartWhenAvailable><ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings><Actions "
                 L"Context=\"Author\"><Exec><Command>%s</Command><Arguments>--startup</Arguments></Exec>"
                 L"</Actions></Task>",
                 sid, sid, sid, escaped);
        task_xml = SysAllocString(xml);
        if (!task_xml) {
            h = E_OUTOFMEMORY;
            goto done;
        }
        task_stage = install == 2 ? L"校验自启动任务" : L"注册自启动任务";
        h = ITaskFolder_RegisterTask(folder, task_name, task_xml,
                                     install == 2 ? TASK_VALIDATE_ONLY
                                                  : (TASK_CREATE_OR_UPDATE | (test_name ? TASK_DISABLE : 0)),
                                     user, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, &registered);
        if (FAILED(h))
            goto done;
        ok = 1;
        if (install != 2) {
            task_stage = L"核对注册结果";
            ok = verify_task(folder, task_name, exe, test_name != NULL);
        }
    }
    if (ok > 0 && install != 2 && install != 3 && !test_name) {
        task_stage = L"清理旧版启动快捷方式";
        h = SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, 0, link);
        if (FAILED(h)) {
            ok = 0;
            goto done;
        }
        wcscat(link, L"\\CampusNetworkLogin.lnk");
        if (!remove_file(link)) {
            ok = 0;
            h = HRESULT_FROM_WIN32(GetLastError());
        }
    }
done:
    if (install == 3 ? ok < 0 : !ok) {
        if (FAILED(h))
            task_error = h;
        else if (SUCCEEDED(task_error))
            task_error = E_FAIL;
    }
    if (registered) IRegisteredTask_Release(registered);
    if (folder) ITaskFolder_Release(folder);
    if (service) ITaskService_Release(service);
    VariantClear(&user);
    SysFreeString(root);
    SysFreeString(task_name);
    SysFreeString(task_xml);
    if (sid) LocalFree(sid);
    if (token) CloseHandle(token);
    if (com) CoUninitialize();
    return ok;
}

int nsu_autostart_status(void) { return task_operation(3, NULL); }

int nsu_autostart_set(int install) {
    int ok = task_operation(install ? 1 : 0, NULL) != 0;
    if (!ok) {
        char stage[256];
        to_utf8(task_stage ? task_stage : L"未知阶段", stage, sizeof(stage));
        snprintf(nsu_error, NSU_ERROR_CAP,
                 "自启动操作失败：%s（0x%08lX），请检查任务计划程序或安全软件的拦截记录", stage,
                 (unsigned long)task_error);
    }
    return ok;
}

int nsu_executable_path(char *out, size_t cap) {
    WCHAR exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, exe, -1, out, (int)cap, NULL, NULL))
        return 0;
    out[cap - 1] = '\0';
    return 1;
}

/* Optional isolated lifecycle test; exposed for Windows self-test parity. */
int nsu_autostart_tests(void) {
    GUID id;
    WCHAR guid[40], name[160];
    int ok;
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(&id, guid, 40))
        return 0;
    swprintf(name, 160, L"NSU-native-test-%s", guid);
    if (task_operation(3, name) != 0)
        return 0;
    ok = task_operation(1, name) == 1;
    if (ok)
        ok = task_operation(3, name) == 1;
    if (ok)
        ok = task_operation(1, name) == 1;
    if (!task_operation(0, name))
        return 0;
    return task_operation(3, name) == 0 && task_operation(0, name) == 1 && ok;
}
