#pragma once

// Not as administrator. The in-game overlay and the games under it run with the desktop's ordinary
// rights, and Windows keeps them from reaching (or taking input from) an elevated program. A copy
// started elevated (from an administrator terminal, say) starts itself again through the desktop's
// shell, which gives it the shell's ordinary rights, and goes. The steps that need an administrator
// (the cable's settings, the audio boost) ask Windows for it themselves.

#include <string>

namespace faider::windows::unelevated {

bool isElevated();
// The desktop's shell elevated too (User Account Control off, the built-in Administrator, Windows
// Sandbox), or no shell: starting again through it would bring the same rights back, so don't.
bool shellIsElevated();
// Runs `exe args` as the desktop would (Explorer's ShellExecute: its rights, not this one's).
bool launchAsShell(const std::wstring& exe, const std::wstring& args);

}  // namespace faider::windows::unelevated
