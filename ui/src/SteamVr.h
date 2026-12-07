#pragma once

// The SteamVR overlay: the mini mixer (faders, mutes) and scene keys on SteamVR's dashboard, and the
// mic's LIVE / MUTED always in view, small, on the head or a hand (placed from the dashboard panel). Only while SteamVR runs:
// it's looked for every few seconds and never started from here. OpenVR (openvr_api.dll) is
// delay-loaded, so nothing of it is touched until then.

#include "Views.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace faider::ui {

// Where the mic badge sits (settings "vrBadge*"): on the head, a hand, or off; offsets in cm.
struct VrBadge {
    enum Anchor { Head, LeftHand, RightHand, Off };
    int anchor = Head;
    int x = -12, y = -12, dist = 50, size = 14;  // right, up, forward (cm); width (cm)
    static VrBadge defaults(int anchor);
    static VrBadge load();
    void save() const;
    void clamp();
    // Its place relative to what it's on: a 3x4 matrix, row by row (SteamVR's HmdMatrix34_t).
    std::array<float, 12> matrix() const;
    static juce::String anchorName(int anchor);
};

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
    // The mic badge's place, changed from the panel's Badge row (then onBadge).
    const VrBadge& badge() const { return badge_; }
    std::function<void()> onBadge;
    juce::Button& badgeButton(int i) { return *badgeButtons_[static_cast<size_t>(i)]; }  // anchor, ←, →, ↑, ↓, nearer, farther, smaller, larger, reset

private:
    void changeBadge(const std::function<void(VrBadge&)>& change);
    MiniMixer mixer_;
    Overlay mic_;
    VrBadge badge_;
    juce::Label badgeLabel_;
    std::array<std::unique_ptr<juce::TextButton>, 10> badgeButtons_;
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
    // The activation light in a row on the mic badge (Settings > Light: In SteamVR).
    void setShowLight(bool on) { micView_.setShowLight(on); }

private:
    void timerCallback() override;
    bool connect();
    void disconnect();
    void pump();
    void placeBadge();
    Model& model_;
    uint32_t badgeOn_ = 0xFFFFFFFFu;  // the tracked device it's placed on (none yet)
    VrPanel panel_;
    Overlay micView_;
    std::vector<uint8_t> micRgba_;
    bool connected_ = false;
    int ticks_ = 0;
    uint64_t dash_ = 0, thumb_ = 0, mic_ = 0;
};

}  // namespace faider::ui
