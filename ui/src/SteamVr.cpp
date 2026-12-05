#include "SteamVr.h"

#include "Settings.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#pragma warning(push, 0)
#include <openvr.h>
#pragma warning(pop)

namespace faider::ui {

using namespace juce;

namespace {
constexpr int kPanelW = 900, kPanelH = 560;

bool vrServerRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry))
        found = _wcsicmp(entry.szExeFile, L"vrserver.exe") == 0;
    CloseHandle(snapshot);
    return found;
}

// openvr_api.dll beside this program (delay-loaded: a missing one mustn't take the console down).
bool openVrPresent() { return File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("openvr_api.dll").existsAsFile(); }
}  // namespace

void renderRgba(Component& c, std::vector<uint8_t>& out) {
    const int w = c.getWidth(), h = c.getHeight();
    out.assign(static_cast<size_t>(std::max(0, w * h * 4)), 0);
    if (w <= 0 || h <= 0) return;
    Image image(Image::ARGB, w, h, true);
    {
        Graphics g(image);
        c.paintEntireComponent(g, true);
    }
    const Image::BitmapData data(image, Image::BitmapData::readOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Colour colour = data.getPixelColour(x, y);  // (not premultiplied)
            uint8_t* o = out.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
            o[0] = colour.getRed();
            o[1] = colour.getGreen();
            o[2] = colour.getBlue();
            o[3] = colour.getAlpha();
        }
}

// ---------------------------------------------------------------- VrPanel

VrPanel::VrPanel(Model& model) : mixer_(model), mic_(model) {
    mixer_.openButton().setVisible(false);
    mixer_.pinButton().setVisible(false);
    addAndMakeVisible(mixer_);
    addAndMakeVisible(mic_);
    setSize(kPanelW, kPanelH);
    setVisible(true);  // (off screen, but pointed at: hit tests skip what isn't visible)
}

void VrPanel::refresh() {
    mixer_.refresh();
    mic_.refresh();
    resized();
}

void VrPanel::resized() {
    auto b = getLocalBounds();
    const int micH = mic_.getHeight();
    mic_.setTopLeftPosition((getWidth() - mic_.getWidth()) / 2, b.getBottom() - micH - 8);
    mixer_.setBounds(b.withTrimmedBottom(micH + 16));
}

void VrPanel::paint(Graphics& g) { g.fillAll(colours::background); }

const std::vector<uint8_t>& VrPanel::render() {
    mixer_.tick();
    mic_.tick();
    renderRgba(*this, rgba_);
    return rgba_;
}

void VrPanel::pointerDown(Point<float> at) {
    Component* hit = getComponentAt(at.toInt());
    if (auto* s = dynamic_cast<Slider*>(hit)) {
        dragging_ = s;
        pointerMove(at);
    } else {
        for (Component* c = hit; c && c != this; c = c->getParentComponent())
            if (auto* b = dynamic_cast<Button*>(c)) {
                if (!b->isEnabled() || !b->isVisible()) break;  // (at once, not posted: the panel isn't on screen)
                if (b->getClickingTogglesState()) b->setToggleState(!b->getToggleState(), sendNotificationSync);
                else if (b->onClick) b->onClick();
                break;
            }
    }
}

void VrPanel::pointerMove(Point<float> at) {
    if (!dragging_) return;
    Slider& s = *dragging_;
    const auto local = s.getLocalPoint(this, at);
    const bool vertical = s.isVertical();
    const double length = vertical ? s.getHeight() : s.getWidth();
    if (length <= 0) return;
    double proportion = vertical ? 1.0 - local.y / length : local.x / length;
    proportion = jlimit(0.0, 1.0, proportion);
    s.setValue(s.proportionOfLengthToValue(proportion), sendNotificationSync);
}

void VrPanel::pointerUp(Point<float> at) {
    pointerMove(at);
    dragging_ = nullptr;
}

// ---------------------------------------------------------------- SteamVr

bool SteamVr::enabled() { return settings::getInt("steamvr", 1) != 0; }
void SteamVr::enable(bool on) { settings::set("steamvr", on ? 1 : 0); }

SteamVr::SteamVr(Model& model) : model_(model), panel_(model), micView_(model) { startTimerHz(10); }

SteamVr::~SteamVr() {
    stopTimer();
    disconnect();
}

bool SteamVr::connect() {
    vr::EVRInitError error = vr::VRInitError_None;
    vr::VR_Init(&error, vr::VRApplication_Overlay);
    if (error != vr::VRInitError_None || !vr::VROverlay()) {
        if (error == vr::VRInitError_None) vr::VR_Shutdown();
        return false;
    }
    auto* overlay = vr::VROverlay();
    vr::VROverlayHandle_t dash = vr::k_ulOverlayHandleInvalid, thumb = vr::k_ulOverlayHandleInvalid, mic = vr::k_ulOverlayHandleInvalid;
    if (overlay->CreateDashboardOverlay("dev.faider.mixer", "Faider", &dash, &thumb) != vr::VROverlayError_None) {
        vr::VR_Shutdown();
        return false;
    }
    overlay->SetOverlayWidthInMeters(dash, 2.0f);
    overlay->SetOverlayInputMethod(dash, vr::VROverlayInputMethod_Mouse);
    vr::HmdVector2_t scale{{static_cast<float>(kPanelW), static_cast<float>(kPanelH)}};
    overlay->SetOverlayMouseScale(dash, &scale);
    // Its icon on the dashboard: an F.
    {
        Image icon(Image::ARGB, 64, 64, true);
        Graphics g(icon);
        g.fillAll(colours::accent);
        g.setColour(Colours::white);
        g.setFont(FontOptions(44.0f, Font::bold));
        g.drawText("F", icon.getBounds(), Justification::centred);
        std::vector<uint8_t> rgba(64 * 64 * 4);
        const Image::BitmapData data(icon, Image::BitmapData::readOnly);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const Colour c = data.getPixelColour(x, y);
                uint8_t* o = rgba.data() + static_cast<size_t>(y * 64 + x) * 4;
                o[0] = c.getRed();
                o[1] = c.getGreen();
                o[2] = c.getBlue();
                o[3] = c.getAlpha();
            }
        overlay->SetOverlayRaw(thumb, rgba.data(), 64, 64, 4);
    }
    // The mic, small, below and left of where you look; always there.
    if (overlay->CreateOverlay("dev.faider.mic", "Faider mic", &mic) == vr::VROverlayError_None) {
        overlay->SetOverlayWidthInMeters(mic, 0.14f);
        vr::HmdMatrix34_t at = {{{1, 0, 0, -0.12f}, {0, 1, 0, -0.12f}, {0, 0, 1, -0.5f}}};
        overlay->SetOverlayTransformTrackedDeviceRelative(mic, vr::k_unTrackedDeviceIndex_Hmd, &at);
        overlay->ShowOverlay(mic);
    }
    dash_ = dash;
    thumb_ = thumb;
    mic_ = mic;
    panel_.refresh();
    micView_.refresh();
    return true;
}

void SteamVr::disconnect() {
    if (!connected_) return;
    if (auto* overlay = vr::VROverlay()) {
        if (mic_ != vr::k_ulOverlayHandleInvalid) overlay->DestroyOverlay(mic_);
        if (dash_ != vr::k_ulOverlayHandleInvalid) overlay->DestroyOverlay(dash_);
    }
    vr::VR_Shutdown();
    connected_ = false;
    dash_ = thumb_ = mic_ = 0;
    if (onRunning) onRunning(false);
}

void SteamVr::pump() {
    vr::VREvent_t event{};
    while (vr::VRSystem() && vr::VRSystem()->PollNextEvent(&event, sizeof(event)))
        if (event.eventType == vr::VREvent_Quit) {
            vr::VRSystem()->AcknowledgeQuit_Exiting();
            disconnect();
            return;
        }
    auto* overlay = vr::VROverlay();
    if (!overlay) return;
    while (overlay->PollNextOverlayEvent(dash_, &event, sizeof(event))) {
        const Point<float> at(event.data.mouse.x, static_cast<float>(kPanelH) - event.data.mouse.y);  // (SteamVR's y runs up)
        if (event.eventType == vr::VREvent_MouseButtonDown) panel_.pointerDown(at);
        else if (event.eventType == vr::VREvent_MouseMove) panel_.pointerMove(at);
        else if (event.eventType == vr::VREvent_MouseButtonUp) panel_.pointerUp(at);
    }
    if (overlay->IsOverlayVisible(dash_)) {
        panel_.refresh();
        const auto& rgba = panel_.render();
        overlay->SetOverlayRaw(dash_, const_cast<uint8_t*>(rgba.data()), static_cast<uint32_t>(panel_.getWidth()),
                               static_cast<uint32_t>(panel_.getHeight()), 4);
    }
    if (mic_ != vr::k_ulOverlayHandleInvalid) {
        micView_.refresh();
        micView_.tick();
        renderRgba(micView_, micRgba_);
        if (!micRgba_.empty())
            overlay->SetOverlayRaw(mic_, micRgba_.data(), static_cast<uint32_t>(micView_.getWidth()), static_cast<uint32_t>(micView_.getHeight()), 4);
    }
}

void SteamVr::timerCallback() {
    if (connected_) {
        pump();
        if (!enabled()) disconnect();
        return;
    }
    // Looked for every 3 s: SteamVR running (never started from here), the overlay wanted.
    if (++ticks_ < 30) return;
    ticks_ = 0;
    if (!enabled() || !openVrPresent() || !vrServerRunning()) return;
    if (connect()) {
        connected_ = true;
        if (onRunning) onRunning(true);
    }
}

}  // namespace faider::ui
