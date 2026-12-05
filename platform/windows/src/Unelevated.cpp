#include "faider/windows/Unelevated.h"

// (not WIN32_LEAN_AND_MEAN: the shell's interfaces need OLE's headers)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace faider::windows::unelevated {
namespace {
bool tokenElevated(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}
}  // namespace

bool isElevated() { return tokenElevated(GetCurrentProcess()); }

bool shellIsElevated() {
    DWORD shellId = 0;
    if (GetWindowThreadProcessId(GetShellWindow(), &shellId) == 0 || shellId == 0) return true;
    HANDLE shell = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shellId);
    if (!shell) return false;
    const bool elevated = tokenElevated(shell);
    CloseHandle(shell);
    return elevated;
}

bool launchAsShell(const std::wstring& exe, const std::wstring& args) {
    using Microsoft::WRL::ComPtr;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool launched = false;
    {
        ComPtr<IShellWindows> windows;
        ComPtr<IDispatch> desktop, background, application;
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> view;
        ComPtr<IShellFolderViewDual> folderView;
        ComPtr<IShellDispatch2> shell;
        VARIANT none{};
        long hwnd = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows))) &&
            windows->FindWindowSW(&none, &none, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desktop) == S_OK && SUCCEEDED(desktop.As(&services)) &&
            SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) && SUCCEEDED(browser->QueryActiveShellView(&view)) &&
            SUCCEEDED(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&background))) && SUCCEEDED(background.As(&folderView)) &&
            SUCCEEDED(folderView->get_Application(&application)) && SUCCEEDED(application.As(&shell))) {
            const std::wstring folder = exe.substr(0, exe.find_last_of(L'\\'));
            BSTR file = SysAllocString(exe.c_str());
            VARIANT parameters{}, directory{}, operation{}, show{};
            parameters.vt = VT_BSTR;
            parameters.bstrVal = SysAllocString(args.c_str());
            directory.vt = VT_BSTR;
            directory.bstrVal = SysAllocString(folder.c_str());
            show.vt = VT_I4;
            show.lVal = SW_SHOWNORMAL;
            launched = SUCCEEDED(shell->ShellExecute(file, parameters, directory, operation, show));
            SysFreeString(file);
            VariantClear(&parameters);
            VariantClear(&directory);
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return launched;
}

}  // namespace faider::windows::unelevated
