#pragma once

// The SteamVR overlay: the mini mixer (faders, mutes) and scene keys on SteamVR's dashboard, and the
// mic's LIVE / MUTED always in view, small, below what you're looking at. Only while SteamVR runs:
// it's looked for every few seconds and never started from here. OpenVR (openvr_api.dll) is
// delay-loaded, so nothing of it is touched until then.

#include "Views.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace faider::ui {

// What the dashboard shows: drawn off screen, and pointed at with a controller (a mouse there).
class VrPanel : public juce::Component {
public:
    explicit VrPanel(Model& model);
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    // The panel as RGBA, 8 bits each, top row first (what SteamVR takes).
    const std::vector<uint8_t>& render();
    // The controller's pointer, in the panel's pixels (top left 0, 0).
    void pointerDown(juce::Point<float> at);
    void pointerMove(juce::Point<float> at);
    void pointerUp(juce::Point<float> at);
    MiniMixer& mixer() { return mixer_; }
    Overlay& mic() { return mic_; }

private:
    MiniMixer mixer_;
    Overlay mic_;
    std::vector<uint8_t> rgba_;
    juce::Component::SafePointer<juce::Slider> dragging_;
};

// Draws `c` as RGBA (top row first) into `out`.
void renderRgba(juce::Component& c, std::vector<uint8_t>& out);

class SteamVr : private juce::Timer {
public:
    explicit SteamVr(Model& model);
    ~SteamVr() override;
    // Started or stopped (SteamVR came or went).
    std::function<void(bool running)> onRunning;
    bool running() const { return connected_; }
    static bool enabled();  // Settings > General: SteamVR overlay
    static void enable(bool on);

private:
    void timerCallback() override;
    bool connect();
    void disconnect();
    void pump();
    Model& model_;
    VrPanel panel_;
    Overlay micView_;
    std::vector<uint8_t> micRgba_;
    bool connected_ = false;
    int ticks_ = 0;
    uint64_t dash_ = 0, thumb_ = 0, mic_ = 0;
};

}  // namespace faider::ui
