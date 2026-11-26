#pragma once

// The console's views. Each reads the Model and changes things only through it.

#include "Model.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace faider::ui {

namespace colours {
inline const juce::Colour background{0xff16181c}, panel{0xff1f2228}, raised{0xff2a2e36}, line{0xff3a3f49};
inline const juce::Colour text{0xffdfe3ea}, dim{0xff8b93a1}, accent{0xffe8b04a}, good{0xff4cc38a}, warn{0xffe8c84a}, hot{0xffe5534b};
inline const juce::Colour source{0xff4a90d9}, channel{0xffe8b04a}, bus{0xffa274e0}, output{0xff4cc38a};
juce::Colour forKind(const std::string& kind);
// A node's colour: the one chosen for it, else its kind's.
juce::Colour forNode(const Json& node);
// The colours a strip can be given (name, "#rrggbb").
const std::vector<std::pair<const char*, const char*>>& palette();
}  // namespace colours

// Plugin editor windows, each on its own: they stay open whatever popout or page they were opened
// from, and close when their section goes (removed, or its stack rebuilt) or Faider closes.
class Editors : private juce::ChangeListener {
public:
    explicit Editors(Model& model);
    ~Editors() override;
    // Opens (or brings to the front) the editor of a section. False, with the model's error, if
    // it couldn't open.
    bool open(uint32_t node, uint32_t slot, const juce::String& title);
    size_t count() const { return windows_.size(); }
    bool isOpen(uint32_t node, uint32_t slot) const;
    void closeAll();

private:
    struct Window;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    Model& model_;
    std::vector<std::unique_ptr<Window>> windows_;
};

class Look : public juce::LookAndFeel_V4 {
public:
    Look();
    void drawLinearSlider(juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                          juce::Slider::SliderStyle, juce::Slider&) override;
    // A knob: a ring, lit from its middle (a pan's centre) to where it points.
    void drawRotarySlider(juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
};

// A column (or row) of round LEDs on a dB scale: green to -18, yellow to -6, red above.
class LedMeter : public juce::Component {
public:
    void setLevel(float gain);
    void paint(juce::Graphics&) override;
    float level() const { return level_; }

private:
    float level_ = 0.0f;
};

class MixerView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    explicit MixerView(Model& model, Editors* editors = nullptr);
    ~MixerView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void rebuild();
    // For checks: the strip controls by node.
    juce::Slider* fader(uint32_t node);
    juce::Slider* pan(uint32_t node);
    juce::Button* mute(uint32_t node);
    LedMeter* meter(uint32_t node);
    juce::Label* loudness(uint32_t node);
    juce::ComboBox& sceneBox() { return scene_; }
    juce::Button* fxButton(uint32_t node);
    juce::Button& undoButton() { return undo_; }
    juce::Button& redoButton() { return redo_; }
    // The strips left to right.
    std::vector<uint32_t> stripOrder() const;
    // Moves a strip to a place (0: leftmost), as dragging it there does.
    void moveStrip(uint32_t node, int index);
    // A strip's menu (right-click on it): rename, colour, move, loudness reset.
    void showStripMenu(uint32_t node);
    // Meters and loudness read again (the view's timer does it 30 times a second).
    void updateMeters();
    // A strip's features: its sections in a popout beside it.
    void openSections(uint32_t node);
    // How a popout is shown (a CallOutBox by default; checks catch it instead, so nothing opens).
    std::function<void(std::unique_ptr<juce::Component>, juce::Rectangle<int> screenArea)> showPopout;
    static constexpr int kStripWidth = 76;
    juce::ComboBox& glideBox() { return glide_; }
    juce::Button& recallButton() { return recall_; }
    void saveScene(const std::string& name);
    void refreshScenes();

private:
    struct Strip;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void updateSections(Strip& s);
    void updateHistory();
    int indexAt(int x) const;
    Model& model_;
    Editors* editors_;
    std::vector<std::unique_ptr<Strip>> strips_;
    std::string shape_;  // what the strips were built from
    juce::ComboBox scene_, glide_;
    juce::TextButton save_, recall_, undo_, redo_;
};

class StackView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    // node 0: whichever strip is selected; otherwise always that one (a strip's popout). Editors:
    // where plugin windows go (they outlive this view); null: its own (closed with it).
    explicit StackView(Model& model, uint32_t node = 0, Editors* editors = nullptr);
    uint32_t target() const { return fixed_ ? fixed_ : model_.selected(); }
    ~StackView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void rebuild();
    // For checks.
    juce::ComboBox& addBox() { return add_; }
    juce::ComboBox& presetBox() { return preset_; }
    juce::Slider* paramSlider(uint32_t slot, uint32_t param);
    juce::ComboBox* paramChoice(uint32_t slot, uint32_t param);
    juce::Button* bypassButton(uint32_t slot);
    juce::Button* editButton(uint32_t slot);
    size_t slotCount() const { return slots_.size(); }
    size_t editorsOpen() const { return editors_->count(); }
    void closeEditors() { editors_->closeAll(); }

private:
    struct Slot;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    Model& model_;
    uint32_t fixed_ = 0;
    std::unique_ptr<Editors> ownEditors_;
    Editors* editors_;
    juce::Label title_;
    juce::ComboBox add_, preset_, key_;
    juce::TextButton remove_;
    juce::Viewport viewport_;
    juce::Component content_;
    std::vector<std::unique_ptr<Slot>> slots_;
    std::vector<std::string> modifierIds_, keyIds_;
    std::string shape_;
};

class RoutingView : public juce::Component, private juce::ChangeListener {
public:
    explicit RoutingView(Model& model);
    ~RoutingView() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    // A click on a block: the first arms it, the second (another block) toggles the route between
    // them. Clicking the armed block again disarms it. Returns the model's error, if any.
    std::string click(uint32_t node);
    uint32_t armed() const { return armed_; }
    juce::Rectangle<int> blockBounds(uint32_t node) const;

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { repaint(); }
    void showAddMenu(const std::string& kind);
    void showNodeMenu(uint32_t node);
    Model& model_;
    uint32_t armed_ = 0;
    juce::TextButton addSource_{TRANS("+ Source")}, addChannel_{TRANS("+ Channel")}, addBus_{TRANS("+ Bus")}, addOutput_{TRANS("+ Output")};
};

// Every playback and recording device Windows has (switched-off ones too): volume, mute, default,
// format, and switching it on or off.
class DevicesView : public juce::Component, private juce::Timer, private juce::ChangeListener {
public:
    explicit DevicesView(Model& model);
    ~DevicesView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    size_t rows() const { return rows_.size(); }

private:
    struct Row;
    void timerCallback() override { refresh(); }
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    Model& model_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
    uint64_t seenChanges_ = 0;
    juce::Viewport viewport_;
    juce::Component content_;
};

class PluginsView : public juce::Component, private juce::Timer {
public:
    PluginsView(Model& model, std::string scanTool);
    ~PluginsView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    // Scans the standard folders out of process, in the background; results arrive on the
    // message thread.
    void scan();
    const std::vector<hosts::PluginInfo>& found() const { return found_; }

private:
    void timerCallback() override;
    Model& model_;
    std::string tool_;
    juce::TextButton scan_{TRANS("Scan for plugins")};
    juce::Label status_;
    juce::ListBox list_;
    struct Rows;
    std::unique_ptr<Rows> rows_;
    std::vector<hosts::PluginInfo> found_;
    std::vector<std::string> problems_;
    std::unique_ptr<juce::Thread> scanner_;
    std::mutex mutex_;
    std::vector<hosts::PluginInfo> incoming_;
    std::vector<std::string> incomingProblems_;
    std::atomic<bool> scanDone_{false};
};

// MIDI: the mappings, and learning a new one (choose what it drives, then move a control).
class MidiView : public juce::Component, private juce::Timer, private juce::ChangeListener {
public:
    explicit MidiView(Model& model);
    ~MidiView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    // For checks.
    juce::ComboBox& nodeBox() { return node_; }
    juce::ComboBox& actionBox() { return action_; }
    juce::ComboBox& slotBox() { return slot_; }
    juce::ComboBox& paramBox() { return param_; }
    juce::Button& learnButton() { return learn_; }
    size_t rows() const { return rows_.size(); }

private:
    void timerCallback() override { refresh(); }
    void changeListenerCallback(juce::ChangeBroadcaster*) override { fillTargets(); }
    void fillTargets();
    void fillSlots();
    Model& model_;
    juce::ComboBox node_, action_, slot_, param_;
    juce::TextButton learn_{TRANS("Learn")};
    juce::Label status_;
    std::vector<uint32_t> nodeIds_;
    std::vector<uint32_t> paramIds_;
    struct Row;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
};

// Pads: a 4x4 grid per bank (four banks, all 64 pads); click plays, right-click loads or stops.
class PadsView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    explicit PadsView(Model& model);
    ~PadsView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    juce::ComboBox& nodeBox() { return node_; }
    juce::Button& pad(int i) { return *pads_[static_cast<size_t>(i)]; }
    void setBank(int bank);

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override { refresh(); }
    uint32_t node() const;
    Model& model_;
    juce::ComboBox node_;
    std::array<std::unique_ptr<juce::TextButton>, 4> banks_;
    std::array<std::unique_ptr<juce::TextButton>, 16> pads_;
    std::vector<uint32_t> nodeIds_;
    int bank_ = 0;
    std::unique_ptr<juce::FileChooser> chooser_;
};

// Tape: the playlist and its transport.
class TapeView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    explicit TapeView(Model& model);
    ~TapeView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    juce::ComboBox& nodeBox() { return node_; }
    juce::Button& playButton() { return play_; }
    size_t items() const { return items_.size(); }

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override { refresh(); }
    uint32_t node() const;
    Model& model_;
    juce::ComboBox node_;
    juce::TextButton add_{TRANS("Add files...")}, play_{TRANS("Play")}, pause_{TRANS("Pause")}, next_{TRANS("Next")}, clear_{TRANS("Clear")};
    juce::Label position_;
    std::vector<std::unique_ptr<juce::Label>> items_;
    std::vector<uint32_t> nodeIds_;
    std::string shape_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

// Settings: the interface's language (from the next start).
class SettingsView : public juce::Component {
public:
    SettingsView();
    void resized() override;
    void paint(juce::Graphics&) override;
    juce::ComboBox& languageBox() { return language_; }

private:
    juce::Label languageLabel_, note_;
    juce::ComboBox language_;
};

// A plain page whose layout is a function.
struct Page : juce::Component {
    std::function<void()> layout;
    void resized() override {
        if (layout) layout();
    }
};

class MainComponent : public juce::Component, private juce::ChangeListener {
public:
    MainComponent(Model& model, std::string scanTool, std::string info);
    ~MainComponent() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    // Ctrl+Z undo, Ctrl+Y or Ctrl+Shift+Z redo.
    bool keyPressed(const juce::KeyPress&) override;
    MixerView& mixer() { return mixer_; }
    Editors& editors() { return editors_; }

    RoutingView& routing() { return routing_; }
    DevicesView& devices() { return devices_; }
    PluginsView& plugins() { return plugins_; }
    MidiView& midi() { return midi_; }
    PadsView& pads() { return pads_; }
    TapeView& tape() { return tape_; }
    juce::TabbedComponent& tabs() { return tabs_; }

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    Model& model_;
    std::string info_;
    Editors editors_;
    juce::TabbedComponent tabs_{juce::TabbedButtonBar::TabsAtTop};
    Page mixerPage_;
    MixerView mixer_;
    RoutingView routing_;
    DevicesView devices_;
    PluginsView plugins_;
    MidiView midi_;
    PadsView pads_;
    TapeView tape_;
    SettingsView settings_;
    juce::Label status_;
    juce::TooltipWindow tooltips_{this, 600};
};

}  // namespace faider::ui
