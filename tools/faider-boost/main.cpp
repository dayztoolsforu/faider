// faider-boost --boost-audiodg [--pin-core N] | --unboost-audiodg: Windows audio's priority, set by a
// copy Windows started as administrator (it asks first). No window, no audio: it sets it, says how
// it went in its exit code (faider/windows/AudioBoost.h) and goes.

#include "faider/windows/AudioBoost.h"

#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    for (int i = 1; argv && i < argc; ++i) {
        std::string a;
        for (const wchar_t* c = argv[i]; *c; ++c) a += *c < 128 ? static_cast<char>(*c) : '?';  // (the flags are plain ASCII)
        args.push_back(a);
    }
    LocalFree(argv);
    return faider::windows::boost::runHelper(args);
}
