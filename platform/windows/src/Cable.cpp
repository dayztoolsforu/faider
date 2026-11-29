#include "faider/windows/Cable.h"

#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <initguid.h>
#include <devguid.h>
#include <setupapi.h>
#include <cfgmgr32.h>

#include <algorithm>
#include <cwctype>

namespace faider::windows {

namespace {

std::string narrow(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

constexpr const wchar_t* kKey = L"SOFTWARE\\VB-Audio\\Cable";

bool readValue(const wchar_t* name, int& out) {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return false;
    out = static_cast<int>(value);
    return true;
}

// Windows' own folder for its programs (System32): what runs as administrator is found there by
// its full path, never by a bare name another folder could answer to.
std::wstring systemFolder() {
    wchar_t dir[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return n > 0 && n < MAX_PATH ? std::wstring(dir) : std::wstring();
}

// Only letters, digits and a device id's own marks go on an administrator's command line.
bool plain(const std::wstring& s) {
    return std::all_of(s.begin(), s.end(), [](wchar_t c) { return std::iswalnum(c) || wcschr(L"\\&_.{}-# :", c) != nullptr; });
}

}  // namespace

CableSettings readCable() {
    CableSettings s;
    s.installed = readValue(L"VBAudioCableWDM_SR", s.sampleRate);
    readValue(L"VBAudioCableWDM_Latency", s.latency);
    return s;
}

std::string findSoundDevice(const std::string& text) {
    std::string found;
    const std::wstring want = widen(text);
    const HDEVINFO devices = SetupDiGetClassDevsW(&GUID_DEVCLASS_MEDIA, nullptr, nullptr, 0);  // (every sound device, connected or not)
    if (devices == INVALID_HANDLE_VALUE) return found;
    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    for (DWORD i = 0; found.empty() && SetupDiEnumDeviceInfo(devices, i, &info); ++i) {
        auto holds = [&](DWORD property) {
            wchar_t value[512]{};
            return SetupDiGetDeviceRegistryPropertyW(devices, &info, property, nullptr, reinterpret_cast<PBYTE>(value), sizeof(value) - sizeof(wchar_t),
                                                     nullptr) &&
                   std::wstring(value).find(want) != std::wstring::npos;
        };
        wchar_t id[MAX_DEVICE_ID_LEN + 1]{};
        if ((holds(SPDRP_DEVICEDESC) || holds(SPDRP_FRIENDLYNAME)) && SetupDiGetDeviceInstanceIdW(devices, &info, id, MAX_DEVICE_ID_LEN, nullptr))
            found = narrow(id);
    }
    SetupDiDestroyDeviceInfoList(devices);
    return found;
}

bool applyCable(int sampleRate, int latency, bool& restarted, std::string& error) {
    restarted = false;
    if (sampleRate < 8000 || sampleRate > 384000 || latency < 64 || latency > 65536) {
        error = "those values aren't ones the cable takes";
        return false;
    }
    const std::wstring folder = systemFolder();
    if (folder.empty() || !plain(folder)) {
        error = "Windows' system folder couldn't be found";
        return false;
    }
    const std::wstring reg = L"\"" + folder + L"\\reg.exe\" add \"HKLM\\SOFTWARE\\VB-Audio\\Cable\" /f /t REG_DWORD /v ";
    std::wstring command = reg + L"VBAudioCableWDM_SR /d " + std::to_wstring(sampleRate) + L" && " + reg + L"VBAudioCableWDM_Latency /d " +
                           std::to_wstring(latency);
    const std::wstring device = widen(findSoundDevice("VB-Audio Virtual Cable"));
    if (!device.empty() && plain(device)) {
        command += L" && \"" + folder + L"\\pnputil.exe\" /restart-device \"" + device + L"\"";
        restarted = true;
    }
    // One cmd.exe (its full path, started in System32, without the registry's AutoRun: /d; the line
    // after /c as it is: /s), as administrator: Windows asks, and nothing happens unless approved.
    const std::wstring cmd = folder + L"\\cmd.exe";
    const std::wstring params = L"/d /s /c \"" + command + L"\"";
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"runas", cmd.c_str(), params.c_str(), folder.c_str(), SW_HIDE));
    if (result <= 32) {
        error = "it wasn't approved, so nothing changed";
        restarted = false;
        return false;
    }
    return true;
}

}  // namespace faider::windows
