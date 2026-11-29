#pragma once

// System-wide hotkeys: they fire while any app has focus (a game, a browser), through Windows'
// RegisterHotKey on a message-only window. Windows only reports the press, so a held key is
// watched until it's let go (hold to talk). From the original Faider's.

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>

namespace faider::ui {

class GlobalHotkeys : private juce::Timer {
public:
    GlobalHotkeys();
    ~GlobalHotkeys() override;

    // Registers `key` under `id`. False if Windows refuses (another app owns that combination).
    bool add(int id, const juce::KeyPress& key, std::function<void()> onPress, std::function<void()> onRelease);
    void remove(int id);
    void clear();

    // A key can be a hotkey with Ctrl or Alt, or as a function key (the Windows key isn't passed on).
    static bool usable(const juce::KeyPress& key);
    // Windows' virtual key for a key (0: none).
    static unsigned int virtualKey(const juce::KeyPress& key);

private:
    struct Entry {
        unsigned int vk = 0;
        std::function<void()> onPress, onRelease;
        bool down = false;
    };
    static juce::pointer_sized_int handleMessage(void* window, unsigned int message, juce::pointer_sized_int wParam, juce::pointer_sized_int lParam);
    void pressed(int id);
    void timerCallback() override;

    void* window_ = nullptr;
    std::map<int, Entry> entries_;
};

}  // namespace faider::ui
