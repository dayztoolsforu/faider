#include "faider/windows/AppCapture.h"

#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <map>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace faider::windows {
namespace {

std::string narrow(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string exeOf(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    std::string exe;
    if (QueryFullProcessImageNameW(process, 0, path, &size)) {
        const wchar_t* name = wcsrchr(path, L'\\');
        exe = narrow(name ? name + 1 : path);
    }
    CloseHandle(process);
    return exe;
}

// What the app calls itself (its file's description: "Spotify", "Google Chrome"), else its file
// name without ".exe".
std::string describe(DWORD pid, const std::string& exe) {
    std::string name;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH];
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(process, 0, path, &size)) {
            DWORD ignored = 0;
            const DWORD bytes = GetFileVersionInfoSizeW(path, &ignored);
            std::vector<unsigned char> data(bytes);
            struct Language {
                WORD language, codePage;
            }* languages = nullptr;
            UINT length = 0;
            if (bytes && GetFileVersionInfoW(path, 0, bytes, data.data()) &&
                VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&languages), &length) &&
                length >= sizeof(Language)) {
                wchar_t key[64];
                swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", languages[0].language, languages[0].codePage);
                wchar_t* text = nullptr;
                UINT chars = 0;
                if (VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&text), &chars) && text && chars > 1) name = narrow(text);
            }
        }
        CloseHandle(process);
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
    if (name.empty()) name = exe.size() > 4 && _stricmp(exe.c_str() + exe.size() - 4, ".exe") == 0 ? exe.substr(0, exe.size() - 4) : exe;
    return name;
}

bool sameName(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

struct ComThread {
    const bool mine;
    ComThread() : mine(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~ComThread() {
        if (mine) CoUninitialize();
    }
};

}  // namespace

std::vector<AudioApp> listAudioApps() {
    const ComThread com;
    std::vector<AudioApp> apps;
    {
        std::map<DWORD, bool> seen;
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDeviceCollection> devices;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
            FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)))
            return apps;
        UINT count = 0;
        devices->GetCount(&count);
        const DWORD self = GetCurrentProcessId();
        for (UINT d = 0; d < count; ++d) {
            ComPtr<IMMDevice> device;
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> sessions;
            if (FAILED(devices->Item(d, &device)) ||
                FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &manager)) ||
                FAILED(manager->GetSessionEnumerator(&sessions)))
                continue;
            int sessionCount = 0;
            sessions->GetCount(&sessionCount);
            for (int s = 0; s < sessionCount; ++s) {
                ComPtr<IAudioSessionControl> control;
                ComPtr<IAudioSessionControl2> control2;
                DWORD pid = 0;
                if (FAILED(sessions->GetSession(s, &control)) || FAILED(control.As(&control2)) ||
                    control2->IsSystemSoundsSession() == S_OK || FAILED(control2->GetProcessId(&pid)) || pid == 0 || pid == self)
                    continue;
                if (seen[pid]) continue;
                seen[pid] = true;
                const std::string exe = exeOf(pid);
                if (!exe.empty()) apps.push_back({pid, exe, describe(pid, exe)});
            }
        }
    }
    return apps;
}

uint32_t findAppProcess(const std::string& exe, bool* isPlaying) {
    uint32_t playing = 0;
    for (const AudioApp& a : listAudioApps())
        if (sameName(a.exe, exe) && (playing == 0 || a.processId < playing)) playing = a.processId;
    if (isPlaying) *isPlaying = playing != 0;
    if (playing) return playing;

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    std::map<DWORD, DWORD> parentOf;
    std::vector<DWORD> matches;
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
        parentOf[entry.th32ProcessID] = entry.th32ParentProcessID;
        if (sameName(narrow(entry.szExeFile), exe)) matches.push_back(entry.th32ProcessID);
    }
    CloseHandle(snapshot);
    // Browsers run many copies; the root is the one whose parent isn't the same exe.
    for (DWORD pid : matches)
        if (std::find(matches.begin(), matches.end(), parentOf[pid]) == matches.end()) return pid;
    return matches.empty() ? 0 : matches.front();
}

bool processIsRunning(uint32_t processId) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) return false;
    DWORD code = 0;
    const bool running = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return running;
}

}  // namespace faider::windows
