#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef UNICODE
#define UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string>

namespace {

constexpr int ID_RELEASE = 1001;
constexpr int ID_RESTORE = 1002;
constexpr int ID_CLEAR = 1003;
constexpr int ID_LOG = 1004;
constexpr UINT WM_LOG = WM_APP + 1;
constexpr UINT WM_DONE = WM_APP + 2;
constexpr UINT WM_STATUS = WM_APP + 3;

const wchar_t* kIfeoPath =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\StudentMain.exe";
const wchar_t* kNetFilterPath =
    L"SYSTEM\\CurrentControlSet\\Services\\TDNetFilter";

HWND g_window = nullptr;
HWND g_log = nullptr;
HWND g_releaseButton = nullptr;
HWND g_restoreButton = nullptr;
HWND g_clearButton = nullptr;
HWND g_status = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_normalFont = nullptr;
HFONT g_monoFont = nullptr;
HBRUSH g_background = nullptr;
bool g_busy = false;

void AppendLog(const std::wstring& text) {
    if (!g_log) return;
    int length = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, length, length);
    std::wstring line = text + L"\r\n";
    SendMessageW(g_log, EM_REPLACESEL, FALSE,
                 reinterpret_cast<LPARAM>(line.c_str()));
}

void Log(const std::wstring& text) {
    if (g_window) {
        PostMessageW(g_window, WM_LOG, 0,
                     reinterpret_cast<LPARAM>(new std::wstring(text)));
    }
}

void SetStatus(const std::wstring& text) {
    if (g_window) {
        PostMessageW(g_window, WM_STATUS, 0,
                     reinterpret_cast<LPARAM>(new std::wstring(text)));
    }
}

std::wstring ErrorText(DWORD error) {
    wchar_t* buffer = nullptr;
    DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring text = length && buffer ? std::wstring(buffer, length)
                                         : L"错误代码 " + std::to_wstring(error);
    if (buffer) LocalFree(buffer);
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' ||
                             text.back() == L' ')) {
        text.pop_back();
    }
    return text;
}

void Fail(const std::wstring& action, DWORD error, bool& hadError) {
    hadError = true;
    Log(L"[失败] " + action + L"：" + ErrorText(error));
}

struct ServiceHandle {
    SC_HANDLE handle = nullptr;
    ~ServiceHandle() {
        if (handle) CloseServiceHandle(handle);
    }
};

bool ServiceExists(const wchar_t* name) {
    ServiceHandle manager{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!manager.handle) return false;
    ServiceHandle service{
        OpenServiceW(manager.handle, name, SERVICE_QUERY_STATUS)};
    return service.handle != nullptr;
}

bool ConfigureService(const wchar_t* name, DWORD startType, bool& hadError) {
    ServiceHandle manager{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!manager.handle) {
        Fail(L"打开服务管理器", GetLastError(), hadError);
        return false;
    }
    ServiceHandle service{OpenServiceW(manager.handle, name,
                                       SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS)};
    if (!service.handle) {
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            Log(std::wstring(L"[跳过] 服务不存在：") + name);
            return true;
        }
        Fail(std::wstring(L"打开服务 ") + name, error, hadError);
        return false;
    }
    if (!ChangeServiceConfigW(service.handle, SERVICE_NO_CHANGE, startType,
                              SERVICE_NO_CHANGE, nullptr, nullptr, nullptr,
                              nullptr, nullptr, nullptr, nullptr)) {
        Fail(std::wstring(L"配置服务 ") + name, GetLastError(), hadError);
        return false;
    }
    Log(std::wstring(L"[完成] 已配置服务：") + name +
        (startType == SERVICE_DISABLED ? L"（禁用）" : L"（手动）"));
    return true;
}

bool StopService(const wchar_t* name, bool& hadError) {
    ServiceHandle manager{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!manager.handle) {
        Fail(L"打开服务管理器", GetLastError(), hadError);
        return false;
    }
    ServiceHandle service{OpenServiceW(manager.handle, name,
                                       SERVICE_STOP | SERVICE_QUERY_STATUS)};
    if (!service.handle) {
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            Log(std::wstring(L"[跳过] 服务不存在：") + name);
            return true;
        }
        Fail(std::wstring(L"打开服务 ") + name, error, hadError);
        return false;
    }

    SERVICE_STATUS status{};
    if (!ControlService(service.handle, SERVICE_CONTROL_STOP, &status)) {
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_NOT_ACTIVE) {
            Log(std::wstring(L"[信息] 服务已停止：") + name);
            return true;
        }
        Fail(std::wstring(L"停止服务 ") + name, error, hadError);
        return false;
    }

    for (int i = 0; i < 20; ++i) {
        SERVICE_STATUS_PROCESS statusProcess{};
        DWORD bytesNeeded = 0;
        if (QueryServiceStatusEx(service.handle, SC_STATUS_PROCESS_INFO,
                                 reinterpret_cast<BYTE*>(&statusProcess),
                                 sizeof(statusProcess), &bytesNeeded) &&
            statusProcess.dwCurrentState == SERVICE_STOPPED) {
            Log(std::wstring(L"[完成] 已停止服务：") + name);
            return true;
        }
        Sleep(250);
    }
    Log(std::wstring(L"[警告] 停止请求已发送，服务尚未确认停止：") + name);
    return true;
}

bool StartServiceByName(const wchar_t* name, bool& hadError) {
    ServiceHandle manager{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!manager.handle) {
        Fail(L"打开服务管理器", GetLastError(), hadError);
        return false;
    }
    ServiceHandle service{OpenServiceW(manager.handle, name,
                                       SERVICE_START | SERVICE_QUERY_STATUS)};
    if (!service.handle) {
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            Log(std::wstring(L"[跳过] 服务不存在：") + name);
            return true;
        }
        Fail(std::wstring(L"打开服务 ") + name, error, hadError);
        return false;
    }

    SERVICE_STATUS status{};
    if (!QueryServiceStatus(service.handle, &status)) {
        Fail(std::wstring(L"查询服务 ") + name, GetLastError(), hadError);
        return false;
    }
    if (status.dwCurrentState != SERVICE_RUNNING &&
        !StartServiceW(service.handle, 0, nullptr)) {
        DWORD error = GetLastError();
        if (error != ERROR_SERVICE_ALREADY_RUNNING) {
            Fail(std::wstring(L"启动服务 ") + name, error, hadError);
            return false;
        }
    }
    Log(std::wstring(L"[完成] 已请求启动服务：") + name);
    return true;
}

void LogServiceState(const wchar_t* name) {
    ServiceHandle manager{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!manager.handle) return;
    ServiceHandle service{
        OpenServiceW(manager.handle, name, SERVICE_QUERY_STATUS)};
    if (!service.handle) {
        Log(std::wstring(L"[状态] ") + name + L"：不存在或无法访问");
        return;
    }
    SERVICE_STATUS status{};
    if (!QueryServiceStatus(service.handle, &status)) return;
    const wchar_t* state = L"未知";
    switch (status.dwCurrentState) {
        case SERVICE_STOPPED: state = L"已停止"; break;
        case SERVICE_START_PENDING: state = L"正在启动"; break;
        case SERVICE_STOP_PENDING: state = L"正在停止"; break;
        case SERVICE_RUNNING: state = L"正在运行"; break;
        case SERVICE_CONTINUE_PENDING: state = L"正在继续"; break;
        case SERVICE_PAUSE_PENDING: state = L"正在暂停"; break;
        case SERVICE_PAUSED: state = L"已暂停"; break;
    }
    Log(std::wstring(L"[状态] ") + name + L"：" + state);
}

bool MatchesProcess(const wchar_t* image,
                    std::initializer_list<const wchar_t*> names) {
    for (const wchar_t* name : names) {
        if (_wcsicmp(image, name) == 0) return true;
    }
    return false;
}

bool ProcessExists(std::initializer_list<const wchar_t*> names) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (MatchesProcess(entry.szExeFile, names)) {
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

void TerminateProcesses(std::initializer_list<const wchar_t*> names,
                        bool& hadError) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        Fail(L"枚举进程", GetLastError(), hadError);
        return;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    int stopped = 0;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (!MatchesProcess(entry.szExeFile, names)) continue;
            HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, entry.th32ProcessID);
            if (!process) {
                Fail(std::wstring(L"打开进程 ") + entry.szExeFile,
                     GetLastError(), hadError);
                continue;
            }
            if (TerminateProcess(process, 1)) {
                ++stopped;
                Log(std::wstring(L"[完成] 已结束进程：") + entry.szExeFile);
            } else {
                Fail(std::wstring(L"结束进程 ") + entry.szExeFile,
                     GetLastError(), hadError);
            }
            CloseHandle(process);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (stopped == 0) Log(L"[信息] 未发现可结束的目标进程，或目标进程已退出。");
}

bool RegistryKeyExists(HKEY root, const wchar_t* path) {
    HKEY key = nullptr;
    LSTATUS result = RegOpenKeyExW(root, path, 0, KEY_READ, &key);
    if (key) RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

bool RegistryValueExists(HKEY root, const wchar_t* path, const wchar_t* value) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    LSTATUS result = RegQueryValueExW(key, value, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

bool SetRegistryDword(HKEY root, const wchar_t* path, const wchar_t* value,
                      DWORD data, const std::wstring& description, bool& hadError) {
    HKEY key = nullptr;
    LSTATUS result = RegCreateKeyExW(root, path, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                     KEY_SET_VALUE, nullptr, &key, nullptr);
    if (result != ERROR_SUCCESS) {
        Fail(description, result, hadError);
        return false;
    }
    result = RegSetValueExW(key, value, 0, REG_DWORD,
                            reinterpret_cast<const BYTE*>(&data), sizeof(data));
    RegCloseKey(key);
    if (result != ERROR_SUCCESS) {
        Fail(description, result, hadError);
        return false;
    }
    Log(L"[完成] " + description);
    return true;
}

bool SetRegistryString(HKEY root, const wchar_t* path, const wchar_t* value,
                       const wchar_t* data, const std::wstring& description,
                       bool& hadError) {
    HKEY key = nullptr;
    LSTATUS result = RegCreateKeyExW(root, path, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                     KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &key,
                                     nullptr);
    if (result != ERROR_SUCCESS) {
        Fail(description, result, hadError);
        return false;
    }
    result = RegSetValueExW(
        key, value, 0, REG_SZ, reinterpret_cast<const BYTE*>(data),
        static_cast<DWORD>((wcslen(data) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (result != ERROR_SUCCESS) {
        Fail(description, result, hadError);
        return false;
    }
    Log(L"[完成] " + description);
    return true;
}

void LogRegistryDword(HKEY root, const wchar_t* path, const wchar_t* value,
                      const std::wstring& label) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        Log(L"[状态] " + label + L"：无法读取");
        return;
    }
    DWORD data = 0;
    DWORD size = sizeof(data);
    DWORD type = 0;
    LSTATUS result = RegQueryValueExW(key, value, nullptr, &type,
                                      reinterpret_cast<BYTE*>(&data), &size);
    RegCloseKey(key);
    if (result == ERROR_SUCCESS && type == REG_DWORD) {
        Log(L"[状态] " + label + L"：" + std::to_wstring(data));
    } else {
        Log(L"[状态] " + label + L"：未找到");
    }
}

void ReleaseStudentNode(bool& hadError) {
    SetStatus(L"正在检测极域环境…");
    Log(L"\r\n========== 禁用并锁定 ==========");
    Log(L"[阶段 0] 检测进程、注册表和服务");

    bool found = false;
    if (ProcessExists({L"StudentMain.exe", L"Student.exe"})) {
        found = true;
        Log(L"[检测到] 极域学生端进程");
    } else {
        Log(L"[未检测到] 极域学生端进程");
    }
    if (RegistryKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Mythware")) {
        found = true;
        Log(L"[检测到] HKLM\\SOFTWARE\\Mythware");
    }
    if (ServiceExists(L"TDNetFilter") || ServiceExists(L"HtServer")) {
        found = true;
        Log(L"[检测到] TDNetFilter 或 HtServer 服务");
    }

    if (!found) {
        Log(L"[停止] 未检测到极域环境，未做任何更改。");
        return;
    }

    SetStatus(L"正在禁用相关服务…");
    Log(L"\r\n[阶段 1] 禁用 TDNetFilter / TDFileFilter");
    StopService(L"TDNetFilter", hadError);
    ConfigureService(L"TDNetFilter", SERVICE_DISABLED, hadError);
    SetRegistryDword(HKEY_LOCAL_MACHINE, kNetFilterPath, L"Start", 4,
                     L"设置 TDNetFilter Start = 4", hadError);
    StopService(L"TDFileFilter", hadError);
    ConfigureService(L"TDFileFilter", SERVICE_DISABLED, hadError);

    SetStatus(L"正在结束相关进程…");
    Log(L"\r\n[阶段 2] 结束学生端及守护进程");
    TerminateProcesses({L"StudentMain.exe", L"MasterHelper.exe", L"ProcHelper64.exe",
                        L"DispcapHelper.exe", L"GATESRV.exe"},
                       hadError);

    SetStatus(L"正在设置并验证 IFEO 项…");
    Log(L"\r\n[阶段 3] 设置 StudentMain.exe 的 IFEO debugger");
    SetRegistryString(HKEY_LOCAL_MACHINE, kIfeoPath, L"debugger", L"cmd.exe",
                      L"写入 IFEO debugger = cmd.exe", hadError);
    if (RegistryValueExists(HKEY_LOCAL_MACHINE, kIfeoPath, L"debugger")) {
        Log(L"[验证通过] IFEO debugger 项存在");
    } else {
        hadError = true;
        Log(L"[验证失败] IFEO 项未找到，可能被安全软件或学生端拦截。");
    }

    Log(L"\r\n[阶段 4] 当前状态");
    LogServiceState(L"TDNetFilter");
    LogRegistryDword(HKEY_LOCAL_MACHINE, kNetFilterPath, L"Start",
                     L"TDNetFilter Start");
    Log(RegistryValueExists(HKEY_LOCAL_MACHINE, kIfeoPath, L"debugger")
            ? L"[状态] IFEO debugger：已设置"
            : L"[状态] IFEO debugger：未设置");

    Log(L"\r\n[阶段 5] 准备并锁定 Windows");
    SetRegistryDword(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
        L"DisableLockWorkstation", 0, L"允许当前用户锁定工作站", hadError);
    SetRegistryDword(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
        L"DisableLockWorkstation", 0, L"允许系统锁定工作站", hadError);

    SetStatus(L"5 秒后锁定 Windows，请保存工作…");
    Log(L"5 秒后锁定 Windows…");
    Sleep(5000);
    if (!LockWorkStation()) {
        Fail(L"锁定 Windows", GetLastError(), hadError);
        return;
    }
    Sleep(2000);
    if (ProcessExists({L"LogonUI.exe"})) {
        Log(L"[完成] 已检测到 LogonUI，锁定请求已生效。");
    } else {
        Log(L"[警告] 未检测到 LogonUI；请确认账户已设置密码且策略允许锁定。");
    }
}

void RestoreStudentNode(bool& hadError) {
    SetStatus(L"正在检测需要恢复的项目…");
    Log(L"\r\n========== 恢复原状 ==========");

    bool needed = RegistryKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Mythware") ||
                  ServiceExists(L"TDNetFilter") ||
                  RegistryValueExists(HKEY_LOCAL_MACHINE, kIfeoPath, L"debugger");
    if (!needed) {
        Log(L"[停止] 没有需要恢复的项目。");
        return;
    }

    SetStatus(L"正在移除 IFEO 项…");
    Log(L"[阶段 1] 移除 StudentMain.exe 的 IFEO 项");
    LSTATUS result = RegDeleteTreeW(HKEY_LOCAL_MACHINE, kIfeoPath);
    if (result == ERROR_SUCCESS) {
        Log(L"[完成] IFEO 项已删除");
    } else if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
        Log(L"[信息] IFEO 项不存在，无需删除");
    } else {
        Fail(L"删除 IFEO 项", result, hadError);
    }

    SetStatus(L"正在恢复并启动服务…");
    Log(L"\r\n[阶段 2] 恢复 TDNetFilter / TDFileFilter 为手动启动");
    ConfigureService(L"TDNetFilter", SERVICE_DEMAND_START, hadError);
    StartServiceByName(L"TDNetFilter", hadError);
    ConfigureService(L"TDFileFilter", SERVICE_DEMAND_START, hadError);
    StartServiceByName(L"TDFileFilter", hadError);

    Log(L"\r\n[阶段 3] 验证恢复结果");
    LogServiceState(L"TDNetFilter");
    Log(RegistryValueExists(HKEY_LOCAL_MACHINE, kIfeoPath, L"debugger")
            ? L"[验证失败] IFEO debugger 仍存在，可能被安全软件拦截。"
            : L"[验证通过] IFEO debugger 已移除");
    if (RegistryValueExists(HKEY_LOCAL_MACHINE, kIfeoPath, L"debugger")) {
        hadError = true;
    }
}

DWORD WINAPI WorkerThread(LPVOID parameter) {
    bool hadError = false;
    if (parameter == reinterpret_cast<LPVOID>(ID_RELEASE)) {
        ReleaseStudentNode(hadError);
    } else {
        RestoreStudentNode(hadError);
    }
    PostMessageW(g_window, WM_DONE, hadError ? 0 : 1, 0);
    return 0;
}

void StartOperation(int operation) {
    if (g_busy) return;
    const wchar_t* confirmation =
        operation == ID_RELEASE
            ? L"此操作会停止并禁用极域相关服务、结束相关进程、设置 IFEO 项，"
              L"随后在 5 秒后锁定 Windows。\n\n请先保存工作。确定继续吗？"
            : L"此操作会删除本工具设置的 IFEO 项，并将相关服务恢复为手动启动。"
              L"\n\n确定继续吗？";
    if (MessageBoxW(g_window, confirmation, L"确认操作",
                    MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) {
        return;
    }

    g_busy = true;
    EnableWindow(g_releaseButton, FALSE);
    EnableWindow(g_restoreButton, FALSE);
    EnableWindow(g_clearButton, FALSE);
    SetStatus(L"正在执行…");
    HANDLE thread = CreateThread(nullptr, 0, WorkerThread,
                                 reinterpret_cast<LPVOID>(operation), 0, nullptr);
    if (!thread) {
        g_busy = false;
        EnableWindow(g_releaseButton, TRUE);
        EnableWindow(g_restoreButton, TRUE);
        EnableWindow(g_clearButton, TRUE);
        MessageBoxW(g_window, L"无法创建执行线程。", L"错误", MB_ICONERROR);
        return;
    }
    CloseHandle(thread);
}

HWND CreateLabel(HWND window, const wchar_t* text, int x, int y, int width,
                 int height, HFONT font) {
    HWND label = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
                                 x, y, width, height, window, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
    SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return label;
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam,
                            LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            g_titleFont = CreateFontW(-28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_normalFont = CreateFontW(-17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                       DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_monoFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                     CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     FIXED_PITCH, L"Consolas");

            CreateLabel(window, L"StudentNode 管理工具", 28, 18, 600, 40, g_titleFont);
            CreateLabel(window, L"极域学生端服务管理 · 需要管理员权限", 28, 62, 720,
                        26, g_normalFont);
            CreateLabel(window,
                        L"注意：禁用操作会结束相关进程并锁定 Windows，请先保存工作。",
                        28, 96, 724, 30, g_normalFont);

            g_releaseButton = CreateWindowExW(
                0, L"BUTTON", L"禁用并锁定", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                28, 142, 180, 46, window, reinterpret_cast<HMENU>(ID_RELEASE),
                GetModuleHandleW(nullptr), nullptr);
            g_restoreButton = CreateWindowExW(
                0, L"BUTTON", L"恢复原状", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                220, 142, 180, 46, window, reinterpret_cast<HMENU>(ID_RESTORE),
                GetModuleHandleW(nullptr), nullptr);
            g_clearButton = CreateWindowExW(
                0, L"BUTTON", L"清空日志", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                652, 142, 100, 46, window, reinterpret_cast<HMENU>(ID_CLEAR),
                GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_releaseButton, WM_SETFONT,
                         reinterpret_cast<WPARAM>(g_normalFont), TRUE);
            SendMessageW(g_restoreButton, WM_SETFONT,
                         reinterpret_cast<WPARAM>(g_normalFont), TRUE);
            SendMessageW(g_clearButton, WM_SETFONT,
                         reinterpret_cast<WPARAM>(g_normalFont), TRUE);

            g_log = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_LEFT | ES_MULTILINE |
                    ES_AUTOVSCROLL | ES_READONLY,
                28, 208, 724, 318, window, reinterpret_cast<HMENU>(ID_LOG),
                GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_log, WM_SETFONT, reinterpret_cast<WPARAM>(g_monoFont), TRUE);
            SendMessageW(g_log, EM_LIMITTEXT, 1024 * 1024, 0);
            g_status = CreateLabel(window, L"就绪", 28, 544, 724, 26, g_normalFont);
            AppendLog(L"程序已就绪。请选择“禁用并锁定”或“恢复原状”。");
            AppendLog(L"所有操作均需要管理员权限；详细结果会显示在这里。");
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == ID_RELEASE || LOWORD(wParam) == ID_RESTORE) {
                StartOperation(LOWORD(wParam));
            } else if (LOWORD(wParam) == ID_CLEAR && !g_busy) {
                SetWindowTextW(g_log, L"");
            }
            return 0;
        case WM_LOG: {
            std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
            AppendLog(*text);
            return 0;
        }
        case WM_STATUS: {
            std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
            SetWindowTextW(g_status, text->c_str());
            return 0;
        }
        case WM_DONE:
            g_busy = false;
            EnableWindow(g_releaseButton, TRUE);
            EnableWindow(g_restoreButton, TRUE);
            EnableWindow(g_clearButton, TRUE);
            SetWindowTextW(g_status,
                           wParam ? L"执行完成" : L"执行结束，部分项目失败，请检查日志");
            Log(wParam ? L"========== 执行完成 =========="
                       : L"========== 执行结束：部分项目失败，请检查上方日志 ==========");
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkColor(dc, RGB(245, 247, 250));
            SetTextColor(dc, RGB(35, 42, 52));
            return reinterpret_cast<LRESULT>(g_background);
        }
        case WM_CLOSE:
            if (g_busy) {
                MessageBoxW(window, L"操作正在执行，请等待完成后再关闭。", L"请稍候",
                            MB_ICONINFORMATION);
            } else {
                DestroyWindow(window);
            }
            return 0;
        case WM_DESTROY:
            if (g_titleFont) DeleteObject(g_titleFont);
            if (g_normalFont) DeleteObject(g_normalFont);
            if (g_monoFont) DeleteObject(g_monoFont);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, wchar_t*, int showCommand) {
    InitCommonControls();
    g_background = CreateSolidBrush(RGB(245, 247, 250));

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = g_background;
    windowClass.lpszClassName = L"StudentNodeGuiWindow";
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassExW(&windowClass)) {
        MessageBoxW(nullptr, L"无法注册窗口类。", L"错误", MB_ICONERROR);
        DeleteObject(g_background);
        return 1;
    }

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rectangle{0, 0, 780, 596};
    AdjustWindowRect(&rectangle, style, FALSE);
    int width = rectangle.right - rectangle.left;
    int height = rectangle.bottom - rectangle.top;
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int x = workArea.left + (workArea.right - workArea.left - width) / 2;
    int y = workArea.top + (workArea.bottom - workArea.top - height) / 2;

    g_window = CreateWindowExW(0, windowClass.lpszClassName,
                               L"StudentNode 管理工具", style, x, y, width, height,
                               nullptr, nullptr, instance, nullptr);
    if (!g_window) {
        MessageBoxW(nullptr, L"无法创建主窗口。", L"错误", MB_ICONERROR);
        DeleteObject(g_background);
        return 1;
    }
    ShowWindow(g_window, showCommand);
    UpdateWindow(g_window);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    DeleteObject(g_background);
    return static_cast<int>(message.wParam);
}
