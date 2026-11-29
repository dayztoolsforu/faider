#include "Hotkeys.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace faider::ui {

namespace {
constexpr const wchar_t* kWindowClass = L"FaiderNextHotkeys";
GlobalHotkeys* g_instance = nullptr;  // the one receiving WM_HOTKEY (made on the message thread)

unsigned int modifiersOf(const juce::KeyPress& key) {
    const auto m = key.getModifiers();
    return (m.isCtrlDown() ? MOD_CONTROL : 0u) | (m.isAltDown() ? MOD_ALT : 0u) | (m.isShiftDown() ? MOD_SHIFT : 0u) | MOD_NOREPEAT;
}
}  // namespace

// JUCE's key code to a Windows virtual key: letters and digits are their own codes, special keys
// carry JUCE's extended flag over the virtual key, punctuation goes through the keyboard layout.
unsigned int GlobalHotkeys::virtualKey(const juce::KeyPress& key) {
    const int code = key.getKeyCode();
    if ((code & 0x10000) != 0) return static_cast<unsigned int>(code & 0xffff);
    if (code >= 'a' && code <= 'z') return static_cast<unsigned int>(code - 'a' + 'A');
    if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) return static_cast<unsigned int>(code);
    const auto scan = VkKeyScanW(static_cast<wchar_t>(code));
    return scan == -1 ? 0u : static_cast<unsigned int>(scan & 0xff);
}

bool GlobalHotkeys::usable(const juce::KeyPress& key) {
    const auto m = key.getModifiers();
    const auto vk = virtualKey(key);
    return vk != 0 && (m.isCtrlDown() || m.isAltDown() || (vk >= VK_F1 && vk <= VK_F24));
}

juce::pointer_sized_int GlobalHotkeys::handleMessage(void* hwnd, unsigned int message, juce::pointer_sized_int wParam,
                                                     juce::pointer_sized_int lParam) {
    if (message == WM_HOTKEY && g_instance) {
        g_instance->pressed(static_cast<int>(wParam));
        return 0;
    }
    return static_cast<juce::pointer_sized_int>(DefWindowProcW(static_cast<HWND>(hwnd), message, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam)));
}

GlobalHotkeys::GlobalHotkeys() {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
        return static_cast<LRESULT>(handleMessage(h, m, static_cast<juce::pointer_sized_int>(w), static_cast<juce::pointer_sized_int>(l)));
    };
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);  // (fails harmlessly if already registered)
    // A message-only window: it never shows; it receives WM_HOTKEY on the message thread.
    window_ = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    g_instance = this;
}

GlobalHotkeys::~GlobalHotkeys() {
    clear();
    if (window_) DestroyWindow(static_cast<HWND>(window_));
    if (g_instance == this) g_instance = nullptr;
}

bool GlobalHotkeys::add(int id, const juce::KeyPress& key, std::function<void()> onPress, std::function<void()> onRelease) {
    remove(id);
    const auto vk = virtualKey(key);
    if (!window_ || vk == 0 || !RegisterHotKey(static_cast<HWND>(window_), id, modifiersOf(key), vk)) return false;
    entries_[id] = {vk, std::move(onPress), std::move(onRelease)};
    return true;
}

void GlobalHotkeys::remove(int id) {
    if (entries_.erase(id) > 0) UnregisterHotKey(static_cast<HWND>(window_), id);
}

void GlobalHotkeys::clear() {
    for (auto& [id, entry] : entries_) UnregisterHotKey(static_cast<HWND>(window_), id);
    entries_.clear();
}

void GlobalHotkeys::pressed(int id) {
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.down) return;
    it->second.down = true;
    if (it->second.onPress) it->second.onPress();
    startTimer(15);  // (watched until it's let go)
}

// Windows doesn't report a hotkey let go: the held ones' keys are polled.
void GlobalHotkeys::timerCallback() {
    bool anyDown = false;
    for (auto& [id, entry] : entries_) {
        if (!entry.down) continue;
        if ((GetAsyncKeyState(static_cast<int>(entry.vk)) & 0x8000) == 0) {
            entry.down = false;
            if (entry.onRelease) entry.onRelease();
        } else {
            anyDown = true;
        }
    }
    if (!anyDown) stopTimer();
}

}  // namespace faider::ui
