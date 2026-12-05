#include "faider/windows/AudioBoost.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <shlobj.h>
#include <knownfolders.h>

#include <algorithm>
#include <cctype>
#include <thread>

namespace faider::windows::boost {
namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string tidy(std::string path) {
    while (!path.empty() && std::isspace(static_cast<unsigned char>(path.front()))) path.erase(path.begin());
    while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back()))) path.pop_back();
    std::replace(path.begin(), path.end(), '/', '\\');
    while (!path.empty() && path.back() == '\\') path.pop_back();
    return lower(path);
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring exePath() {
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    path.resize(n);
    return path;
}

// The debug privilege, switched on in this process's own token: audiodg (LOCAL SERVICE) only lets an
// administrator change it with it on. The elevated helper alone uses it, for one open.
bool setDebugPrivilege(bool on) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = on ? SE_PRIVILEGE_ENABLED : 0;
    const bool done = LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &tp.Privileges[0].Luid) &&
                      AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(token);
    return done;
}

std::string systemFolder() {
    wchar_t dir[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return n > 0 && n < MAX_PATH ? narrow(dir) : std::string();
}

bool imageIsAudiodg(HANDLE process) {
    wchar_t path[1024]{};
    DWORD size = 1024;
    return QueryFullProcessImageNameW(process, 0, path, &size) && isWindowsAudiodg(narrow(path), systemFolder());
}

// Windows' own runs in session 0 from the system folder; anything else of that name is passed over.
bool looksLikeAudiodg(DWORD pid) {
    DWORD session = 0;
    if (ProcessIdToSessionId(pid, &session) && session != 0) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return true;  // (the helper looks at its file once it has it open)
    const bool real = imageIsAudiodg(process);
    CloseHandle(process);
    return real;
}

DWORD findAudiodg() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    DWORD pid = 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && pid == 0; more = Process32NextW(snapshot, &entry))
        if (_wcsicmp(entry.szExeFile, L"audiodg.exe") == 0 && looksLikeAudiodg(entry.th32ProcessID)) pid = entry.th32ProcessID;
    CloseHandle(snapshot);
    return pid;
}

Priority fromClass(DWORD c) {
    switch (c) {
        case IDLE_PRIORITY_CLASS: return Priority::idle;
        case BELOW_NORMAL_PRIORITY_CLASS: return Priority::belowNormal;
        case NORMAL_PRIORITY_CLASS: return Priority::normal;
        case ABOVE_NORMAL_PRIORITY_CLASS: return Priority::aboveNormal;
        case HIGH_PRIORITY_CLASS: return Priority::high;
        case REALTIME_PRIORITY_CLASS: return Priority::realtime;
        default: return Priority::unknown;
    }
}

DWORD_PTR systemMask() {
    DWORD_PTR process = 0, system = 0;
    return GetProcessAffinityMask(GetCurrentProcess(), &process, &system) ? system : 0;
}

}  // namespace

const char* priorityName(Priority p) {
    switch (p) {
        case Priority::idle: return "Idle";
        case Priority::belowNormal: return "Below normal";
        case Priority::normal: return "Normal";
        case Priority::aboveNormal: return "Above normal";
        case Priority::high: return "High";
        case Priority::realtime: return "Realtime";
        case Priority::unknown: break;
    }
    return "Unknown";
}

Args parseArgs(const std::vector<std::string>& args, int cores) {
    Args a;
    const bool boost = std::find(args.begin(), args.end(), kBoost) != args.end();
    const bool back = std::find(args.begin(), args.end(), kBack) != args.end();
    if (boost == back) return a;  // (one or the other)
    a.back = back;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == kBoost || args[i] == kBack) continue;
        if (args[i] == kPin && a.pinCore < 0 && !a.back && i + 1 < args.size()) {
            const std::string& n = args[i + 1];
            if (n.empty() || n.size() > 3 || !std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; })) return {};
            a.pinCore = std::stoi(n);
            if (a.pinCore >= cores || a.pinCore > 63) return {};  // (an affinity mask holds 64)
            ++i;
            continue;
        }
        return {};  // anything else: not ours to guess at
    }
    a.valid = true;
    return a;
}

std::string describe(int code, bool back) {
    if (back) switch (code) {
            case ok: return "Windows audio is back at Normal priority";
            case notSet: return "Not changed: Windows refused Normal priority";
            case notUnpinned: return "Normal priority, but Windows wouldn't let it use every core again";
            default: break;
        }
    switch (code) {
        case ok: return "Windows audio is at High priority";
        case badArgs: return "Not changed: the helper didn't understand the request";
        case notFound: return "Not changed: Windows audio (audiodg.exe) isn't running. Play a sound and try again";
        case accessDenied: return "Not changed: Windows wouldn't let it be changed";
        case notSet: return "Not changed: Windows refused the priority";
        case notPinned: return "High priority, but Windows wouldn't pin it to one core";
        case declined: return "Not changed: Windows' prompt was declined";
        case notStarted: return "Not changed: the helper couldn't be started";
        case timedOut: return "The helper didn't answer in time";
        case needsAllUsers: return "Not changed: this needs Faider installed for all users (Program Files)";
        default: return "The helper ended unexpectedly (code " + std::to_string(code) + ")";
    }
}

bool canElevateFrom(std::string exeFolder, const std::vector<std::string>& programFiles) {
    const std::string folder = tidy(std::move(exeFolder));
    if (folder.empty() || (folder + "\\").find("\\..\\") != std::string::npos || (folder + "\\").find("\\.\\") != std::string::npos) return false;
    for (const auto& root : programFiles) {
        const std::string r = tidy(root);
        if (r.size() > 3 && (folder == r || folder.rfind(r + "\\", 0) == 0)) return true;
    }
    return false;
}

bool isWindowsAudiodg(const std::string& imagePath, std::string systemFolder) {
    const std::string folder = tidy(std::move(systemFolder));
    return !folder.empty() && tidy(imagePath) == folder + "\\audiodg.exe";
}

Watch::News Watch::update(bool wanted, const State& now) {
    if (!wanted) {
        *this = {};
        return News::none;
    }
    if (now.pid == 0 || now.priority == Priority::unknown) return News::none;  // (can't tell)
    if (isBoosted(now.priority)) {
        boostedPid_ = now.pid;
        toldPid_ = 0;
        return News::none;
    }
    if (toldPid_ == now.pid) return News::none;  // (said already)
    toldPid_ = now.pid;
    return boostedPid_ == now.pid ? News::droppedBack : News::restarted;
}

bool canElevate() {
    // (the Program Files folders as Windows keeps them, not as %ProgramFiles% says)
    std::vector<std::string> programFiles;
    for (const KNOWNFOLDERID* id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramFilesX64}) {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &path)) && path) programFiles.push_back(narrow(path));
        CoTaskMemFree(path);
    }
    std::wstring exe = exePath();
    std::wstring folder = exe.substr(0, exe.find_last_of(L'\\'));
    wchar_t whole[2048]{};  // (its long name, if started by a short one)
    const DWORD n = GetLongPathNameW(folder.c_str(), whole, 2048);
    return canElevateFrom(narrow(n > 0 && n < 2048 ? std::wstring(whole) : folder), programFiles);
}

State read() {
    State s;
    s.pid = findAudiodg();
    if (s.pid == 0) return s;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, s.pid);
    if (!process) return s;
    s.priority = fromClass(GetPriorityClass(process));
    DWORD_PTR mask = 0, system = 0;
    if (GetProcessAffinityMask(process, &mask, &system) && mask != system && mask != 0 && (mask & (mask - 1)) == 0)
        for (int core = 0; core < 64; ++core)
            if (mask == (static_cast<DWORD_PTR>(1) << core)) s.pinnedCore = core;
    CloseHandle(process);
    return s;
}

int coreCount() {
    int n = 0;
    for (auto mask = systemMask(); mask != 0; mask &= mask - 1) ++n;
    return n;
}

int runHelper(const std::vector<std::string>& args) {
    const Args a = parseArgs(args, coreCount());
    if (!a.valid || (a.pinCore >= 0 && (systemMask() & (static_cast<DWORD_PTR>(1) << a.pinCore)) == 0)) return badArgs;
    const DWORD pid = findAudiodg();
    if (pid == 0) return notFound;
    constexpr DWORD rights = PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION;
    HANDLE process = OpenProcess(rights, FALSE, pid);
    if (!process && GetLastError() == ERROR_ACCESS_DENIED && setDebugPrivilege(true)) {
        process = OpenProcess(rights, FALSE, pid);
        const DWORD error = GetLastError();
        setDebugPrivilege(false);
        SetLastError(error);
    }
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER ? notFound : accessDenied;
    if (!imageIsAudiodg(process)) {  // (not Windows' own: never changed)
        CloseHandle(process);
        return notFound;
    }
    int code = ok;
    if (a.back) {
        DWORD_PTR mask = 0, system = 0;
        if (!SetPriorityClass(process, NORMAL_PRIORITY_CLASS)) code = notSet;
        else if (!GetProcessAffinityMask(process, &mask, &system) || (mask != system && !SetProcessAffinityMask(process, system))) code = notUnpinned;
    } else if (!SetPriorityClass(process, HIGH_PRIORITY_CLASS)) {  // High: never realtime
        code = notSet;
    } else if (a.pinCore >= 0 && !SetProcessAffinityMask(process, static_cast<DWORD_PTR>(1) << a.pinCore)) {
        code = notPinned;
    }
    CloseHandle(process);
    return code;
}

void start(bool back, bool pinToLastCore, void* owner, std::function<void(int)> done) {
    if (!canElevate()) {
        std::thread([done = std::move(done)] { if (done) done(needsAllUsers); }).detach();
        return;
    }
    std::wstring parameters = back ? L"--unboost-audiodg" : L"--boost-audiodg";
    if (!back && pinToLastCore) {
        int last = -1;
        const auto cores = systemMask();
        for (int core = 0; core < 64; ++core)
            if (cores & (static_cast<DWORD_PTR>(1) << core)) last = core;
        if (last >= 0) parameters += L" --pin-core " + std::to_wstring(last);
    }
    const std::wstring exe = exePath();
    const std::wstring folder = exe.substr(0, exe.find_last_of(L'\\'));
    const std::wstring helper = folder + L"\\faider-boost.exe";
    std::thread([helper, folder, parameters, owner, done = std::move(done)] {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.hwnd = static_cast<HWND>(owner);
        info.lpVerb = L"runas";  // Windows asks first
        info.lpFile = helper.c_str();
        info.lpParameters = parameters.c_str();
        info.lpDirectory = folder.c_str();
        info.nShow = SW_HIDE;
        int code = notStarted;
        if (!ShellExecuteExW(&info)) {
            code = GetLastError() == ERROR_CANCELLED ? declined : notStarted;
        } else if (info.hProcess) {
            DWORD exit = 0;
            if (WaitForSingleObject(info.hProcess, 15000) != WAIT_OBJECT_0) code = timedOut;
            else if (GetExitCodeProcess(info.hProcess, &exit)) code = static_cast<int>(exit);
            CloseHandle(info.hProcess);
        }
        if (SUCCEEDED(init)) CoUninitialize();
        if (done) done(code);
    }).detach();
}

}  // namespace faider::windows::boost

namespace faider::windows::startup {
namespace {
constexpr const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
}

bool enabled(const std::wstring& name) {
    return RegGetValueW(HKEY_CURRENT_USER, kRun, name.c_str(), RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool set(const std::wstring& name, const std::wstring& command, bool on) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRun, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    LSTATUS r;
    if (on) {
        r = RegSetValueExW(key, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                           static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(key, name.c_str());
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

}  // namespace faider::windows::startup
