#pragma once

// Windows audio boost: Windows' audio engine (audiodg.exe) raised from Normal, Windows' default, to
// High priority, which helps some PCs that crackle on Windows devices and captured apps (ASIO goes
// around it). Changing another account's process needs an administrator, so Faider starts
// faider-boost.exe elevated (Windows asks first); it sets the priority (and, if asked, pins audiodg
// to one core), says how it went in its exit code and goes. It doesn't last: Windows restarting its
// audio puts it back to Normal. Never realtime: that can starve the rest of Windows.
//
// Elevation is only asked for when Faider runs from a Program Files folder (only an administrator can
// write there): from anywhere else, a file put beside it by any program would run as administrator.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace faider::windows::boost {

inline constexpr const char* kBoost = "--boost-audiodg";
inline constexpr const char* kPin = "--pin-core";
inline constexpr const char* kBack = "--unboost-audiodg";

// The helper's exit codes, and what starting it can come to.
enum Code : int {
    ok = 0,            // High set (and pinned, if asked); back: Normal on every core
    badArgs = 2,       // not --boost-audiodg [--pin-core N] or --unboost-audiodg
    notFound = 3,      // audiodg.exe isn't running
    accessDenied = 4,  // audiodg couldn't be opened to change it
    notSet = 5,        // Windows refused the priority
    notPinned = 6,     // High set, the pin refused
    notUnpinned = 7,   // back: Normal set, every core again refused
    declined = -1,     // the user said no to Windows' prompt
    notStarted = -2,   // couldn't be started
    timedOut = -3,     // didn't finish in 15 s
    needsAllUsers = -4 // not asked: Faider isn't in Program Files
};

enum class Priority { unknown, idle, belowNormal, normal, aboveNormal, high, realtime };
const char* priorityName(Priority p);
inline bool isBoosted(Priority p) { return p == Priority::high || p == Priority::realtime; }

struct State {
    uint32_t pid = 0;  // 0: not running (or not found)
    Priority priority = Priority::unknown;
    int pinnedCore = -1;  // the one core it's held to (-1: more, or unknown)
};

struct Args {
    bool valid = false, back = false;
    int pinCore = -1;
};
Args parseArgs(const std::vector<std::string>& args, int cores);

// What came of it, in plain words.
std::string describe(int code, bool back);

// Whether `exeFolder` is under one of `programFiles` (case ignored; no climbing back out with "..").
bool canElevateFrom(std::string exeFolder, const std::vector<std::string>& programFiles);
// Whether a process's file is Windows' own audiodg.exe (in `systemFolder`).
bool isWindowsAudiodg(const std::string& imagePath, std::string systemFolder);

// Watching audiodg while the boost is wanted: says once per audiodg process that it's back at Normal.
class Watch {
public:
    enum class News { none, restarted, droppedBack };
    News update(bool wanted, const State& now);

private:
    uint32_t boostedPid_ = 0, toldPid_ = 0;
};

// ---- Windows ----
bool canElevate();  // (canElevateFrom for this program's folder)
State read();       // with ordinary rights; never changes it
int coreCount();
int runHelper(const std::vector<std::string>& args);  // faider-boost.exe's work
// Starts faider-boost.exe (beside this program) elevated and waits up to 15 s on a thread of its
// own; `done` gets the code on that thread. `owner`: the window Windows' prompt belongs to.
void start(bool back, bool pinToLastCore, void* owner, std::function<void(int)> done);

}  // namespace faider::windows::boost

namespace faider::windows::startup {
// Start with Windows: a value under HKCU\...\CurrentVersion\Run (this user only, no administrator).
bool enabled(const std::wstring& name);
bool set(const std::wstring& name, const std::wstring& command, bool on);
}  // namespace faider::windows::startup
