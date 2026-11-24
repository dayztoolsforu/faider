#include "Views.h"

#include <cmath>

namespace faider::ui {

using namespace juce;

namespace {
String str(const Json& j, const char* key, const char* fallback = "") {
    return j.contains(key) && j[key].is_string() ? String::fromUTF8(j[key].get<std::string>().c_str()) : String(fallback);
}
float toDb(float gain) { return gain <= 1.0e-6f ? -120.0f : 20.0f * std::log10(gain); }
}  // namespace

Colour colours::forKind(const std::string& kind) {
    if (kind == "source") return source;
    if (kind == "channel") return channel;
    if (kind == "bus") return bus;
    return output;
}

// ---------------------------------------------------------------- Look

Look::Look() {
    setColour(ResizableWindow::backgroundColourId, colours::background);
    setColour(TextButton::buttonColourId, colours::raised);
    setColour(TextButton::buttonOnColourId, colours::accent);
    setColour(TextButton::textColourOffId, colours::text);
    setColour(TextButton::textColourOnId, colours::background);
    setColour(ComboBox::backgroundColourId, colours::raised);
    setColour(ComboBox::textColourId, colours::text);
    setColour(ComboBox::outlineColourId, colours::line);
    setColour(PopupMenu::backgroundColourId, colours::panel);
    setColour(PopupMenu::textColourId, colours::text);
    setColour(PopupMenu::highlightedBackgroundColourId, colours::accent);
    setColour(Label::textColourId, colours::text);
    setColour(Slider::textBoxTextColourId, colours::text);
    setColour(Slider::textBoxOutlineColourId, colours::line);
    setColour(Slider::thumbColourId, colours::accent);
    setColour(Slider::trackColourId, colours::line);
    setColour(ToggleButton::textColourId, colours::text);
    setColour(ToggleButton::tickColourId, colours::accent);
    setColour(TabbedButtonBar::tabTextColourId, colours::dim);
    setColour(TabbedButtonBar::frontTextColourId, colours::accent);
    setColour(TabbedComponent::backgroundColourId, colours::background);
    setColour(TabbedComponent::outlineColourId, colours::line);
    setColour(ListBox::backgroundColourId, colours::panel);
    setColour(ScrollBar::thumbColourId, colours::line);
}

void Look::drawLinearSlider(Graphics& g, int x, int y, int w, int h, float pos, float min, float max, Slider::SliderStyle style,
                            Slider& s) {
    if (style != Slider::LinearVertical) return LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, min, max, style, s);
    // A console fader: a slot and a flat cap.
    const float cx = static_cast<float>(x) + static_cast<float>(w) * 0.5f;
    g.setColour(colours::background);
    g.fillRoundedRectangle(cx - 2.0f, static_cast<float>(y), 4.0f, static_cast<float>(h), 2.0f);
    const Rectangle<float> cap(cx - 13.0f, pos - 7.0f, 26.0f, 14.0f);
    g.setColour(colours::raised.brighter(0.3f));
    g.fillRoundedRectangle(cap, 2.0f);
    g.setColour(colours::accent);
    g.fillRect(cap.withSizeKeepingCentre(22.0f, 2.0f));
}

// ---------------------------------------------------------------- LedMeter

void LedMeter::setLevel(float gain) {
    if (std::fabs(gain - level_) < 1.0e-4f) return;
    level_ = gain;
    repaint();
}

void LedMeter::paint(Graphics& g) {
    constexpr int kLeds = 16;
    const float db = toDb(level_);
    const auto b = getLocalBounds().toFloat().reduced(1.0f);
    const float step = b.getHeight() / kLeds, d = std::min(b.getWidth(), step) * 0.8f;
    for (int i = 0; i < kLeds; ++i) {
        // LED i (from the bottom) stands for -48 dB .. 0 dB.
        const float at = -48.0f + 48.0f * static_cast<float>(i + 1) / kLeds;
        const Colour c = at > -6.0f ? colours::hot : at > -18.0f ? colours::warn : colours::good;
        const bool lit = db >= at - 48.0f / kLeds;
        g.setColour(lit ? c : c.withAlpha(0.13f));
        g.fillEllipse(b.getCentreX() - d * 0.5f, b.getBottom() - step * static_cast<float>(i + 1) + (step - d) * 0.5f, d, d);
    }
}

// ---------------------------------------------------------------- MixerView

// A small-format strip: name, FX (its sections in a popout) with a dot per section (lit: in),
// meter and fader, mute and record.
struct MixerView::Strip : Component {
    uint32_t id = 0;
    std::string kind;
    Label name;
    TextButton fx{"FX"};
    LedMeter meter;
    Slider fader{Slider::LinearVertical, Slider::TextBoxBelow};
    TextButton mute{"M"}, rec{"R"};
    std::vector<bool> sections;  // in (true) or out, in order
    bool selected = false;
    Rectangle<int> dots;
    std::function<void()> onPick;

    void paint(Graphics& g) override {
        g.setColour(selected ? colours::raised.brighter(0.15f) : colours::panel);
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f);
        g.setColour(colours::forKind(kind));
        g.fillRect(getLocalBounds().reduced(1).removeFromTop(3));
        // A dot per section, five to a row (two rows: the FX count says if there are more).
        const float d = 7.0f;
        for (size_t i = 0; i < sections.size() && i < 10; ++i) {
            const float x = static_cast<float>(dots.getX()) + static_cast<float>(i % 5) * (d + 3.0f);
            const float y = static_cast<float>(dots.getY()) + static_cast<float>(i / 5) * (d + 3.0f);
            g.setColour(sections[i] ? colours::good : colours::line);
            g.fillEllipse(x, y, d, d);
        }
    }
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        b.removeFromTop(3);
        name.setBounds(b.removeFromTop(20));
        fx.setBounds(b.removeFromTop(22).reduced(2, 0));
        b.removeFromTop(4);
        // Always room for two rows, so every strip's fader lines up.
        dots = b.removeFromTop(20).withTrimmedLeft(std::max(0, (b.getWidth() - 50) / 2));
        b.removeFromTop(4);
        auto buttons = b.removeFromBottom(22);
        mute.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2).reduced(2, 0));
        rec.setBounds(buttons.reduced(2, 0));
        b.removeFromBottom(4);
        meter.setBounds(b.removeFromLeft(12));
        fader.setBounds(b);
    }
    void mouseUp(const MouseEvent& e) override {
        if (e.mouseWasClicked() && onPick) onPick();  // a click on the strip (its name, its top) picks it
    }
};

MixerView::MixerView(Model& model) : model_(model) {
    model_.addChangeListener(this);
    scene_.setTextWhenNothingSelected("Scene...");
    glide_.addItemList({"At once", "Glide 1 s", "Glide 3 s", "Glide 5 s"}, 1);
    glide_.setSelectedId(1, dontSendNotification);
    recall_.onClick = [this] {
        if (scene_.getSelectedId() <= 0) return model_.report("choose a scene to recall");
        static const double seconds[] = {0.0, 1.0, 3.0, 5.0};
        model_.run(Json{{"cmd", "sceneRecall"}, {"name", scene_.getText().toStdString()},
                        {"glide", seconds[std::max(0, glide_.getSelectedItemIndex())]}});
    };
    save_.onClick = [this] {
        auto* w = new AlertWindow("Save the mix as a scene", "Faders, mutes, sections and their settings.", MessageBoxIconType::NoIcon);
        w->addTextEditor("name", "Scene " + String(scene_.getNumItems() + 1));
        w->addButton("Save", 1);
        w->addButton("Cancel", 0);
        w->enterModalState(true, ModalCallbackFunction::create([this, w](int ok) {
            if (ok) saveScene(w->getTextEditorContents("name").toStdString());
        }), true);
    };
    for (Component* c : std::initializer_list<Component*>{&scene_, &glide_, &save_, &recall_}) addAndMakeVisible(c);
    refreshScenes();
    rebuild();
    startTimerHz(30);
}

void MixerView::saveScene(const std::string& name) {
    if (model_.run(Json{{"cmd", "sceneSave"}, {"name", name}}).empty()) {
        refreshScenes();
        for (int i = 0; i < scene_.getNumItems(); ++i)
            if (scene_.getItemText(i) == String::fromUTF8(name.c_str())) scene_.setSelectedItemIndex(i, dontSendNotification);
    }
}

void MixerView::refreshScenes() {
    const String was = scene_.getText();
    scene_.clear(dontSendNotification);
    int id = 1;
    for (const Json& n : model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array()))
        scene_.addItem(String::fromUTF8(n.get<std::string>().c_str()), id++);
    for (int i = 0; i < scene_.getNumItems(); ++i)
        if (scene_.getItemText(i) == was) scene_.setSelectedItemIndex(i, dontSendNotification);
}

MixerView::~MixerView() { model_.removeChangeListener(this); }

void MixerView::rebuild() {
    std::string shape;
    std::vector<Json> nodes;
    for (const char* kind : {"channel", "bus", "output"})
        for (const Json& n : model_.nodes(kind)) {
            nodes.push_back(n);
            shape += n["id"].dump() + n["name"].dump() + ";";
        }
    if (shape == shape_) {
        // Same strips: just the values (a fader isn't moved under a drag).
        for (auto& s : strips_)
            if (auto n = model_.node(s->id)) {
                if (!s->fader.isMouseButtonDown()) s->fader.setValue(n->value("fader", 0.0), dontSendNotification);
                s->mute.setToggleState(n->value("muted", false), dontSendNotification);
                s->selected = model_.selected() == s->id;
                updateSections(*s);
                s->repaint();
            }
        return;
    }
    shape_ = shape;
    strips_.clear();
    for (const Json& n : nodes) {
        auto s = std::make_unique<Strip>();
        s->id = n["id"];
        s->kind = n["kind"];
        s->name.setText(str(n, "name"), dontSendNotification);
        s->name.setJustificationType(Justification::centred);
        s->name.setFont(Font(FontOptions(13.0f)));
        s->name.setMinimumHorizontalScale(0.6f);
        s->name.setInterceptsMouseClicks(false, false);
        s->fx.setColour(TextButton::buttonColourId, colours::raised.brighter(0.1f));
        const uint32_t pick = n["id"];
        s->fx.onClick = [this, pick] { openSections(pick); };
        s->onPick = [this, pick] { model_.select(pick); };
        s->addAndMakeVisible(s->fx);
        s->fader.setRange(engine::kFaderMin, engine::kFaderMax, 0.1);
        s->fader.setSkewFactorFromMidPoint(-12.0);
        s->fader.setDoubleClickReturnValue(true, 0.0);
        s->fader.setTextValueSuffix(" dB");
        s->fader.setTextBoxStyle(Slider::TextBoxBelow, false, 58, 16);
        s->fader.setValue(n.value("fader", 0.0), dontSendNotification);
        const uint32_t id = s->id;
        s->fader.onValueChange = [this, id, f = &s->fader] { model_.setFader(id, static_cast<float>(f->getValue())); };
        s->mute.setClickingTogglesState(true);
        s->mute.setToggleState(n.value("muted", false), dontSendNotification);
        s->mute.setColour(TextButton::buttonOnColourId, colours::hot);
        s->mute.onClick = [this, id, m = &s->mute] { model_.setMute(id, m->getToggleState()); };
        s->rec.setClickingTogglesState(true);
        s->rec.setColour(TextButton::buttonOnColourId, colours::hot);
        s->rec.onClick = [this, id, name = str(n, "name"), r = &s->rec] {
            if (!r->getToggleState()) {
                model_.run(Json{{"cmd", "recordStop"}, {"node", id}});
                return;
            }
            // Music\Faider\<strip> <date time>.wav
            const File folder = File::getSpecialLocation(File::userMusicDirectory).getChildFile("Faider");
            folder.createDirectory();
            const String file = File::createLegalFileName(name + " " + Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S") + ".wav");
            if (!model_.run(Json{{"cmd", "record"}, {"node", id}, {"path", folder.getChildFile(file).getFullPathName().toStdString()}}).empty())
                r->setToggleState(false, dontSendNotification);
        };
        s->addAndMakeVisible(s->rec);
        s->selected = model_.selected() == id;
        s->addAndMakeVisible(s->name);
        s->addAndMakeVisible(s->meter);
        s->addAndMakeVisible(s->fader);
        s->addAndMakeVisible(s->mute);
        updateSections(*s);
        s->addMouseListener(this, false);
        addAndMakeVisible(*s);
        strips_.push_back(std::move(s));
    }
    resized();
}

void MixerView::updateSections(Strip& s) {
    s.sections.clear();
    int in = 0;
    for (const Json& slot : model_.stack(s.id).value("slots", Json::array())) {
        const bool on = !slot.value("bypassed", false);
        s.sections.push_back(on);
        in += on ? 1 : 0;
    }
    s.fx.setButtonText(s.sections.empty() ? String("FX") : "FX " + String(in) + "/" + String(static_cast<int>(s.sections.size())));
    s.resized();
}

void MixerView::openSections(uint32_t node) {
    model_.select(node);
    auto content = std::make_unique<StackView>(model_, node);
    const int height = std::min(720, std::max(320, getTopLevelComponent() ? getTopLevelComponent()->getHeight() - 60 : 640));
    content->setSize(470, height);
    Rectangle<int> area;
    if (auto* b = fxButton(node)) area = b->getScreenBounds();
    if (showPopout) showPopout(std::move(content), area);
    else CallOutBox::launchAsynchronously(std::move(content), area, nullptr);
}

Button* MixerView::fxButton(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->fx;
    return nullptr;
}

void MixerView::resized() {
    auto b = getLocalBounds().reduced(6);
    auto bar = b.removeFromTop(30).reduced(0, 2);
    recall_.setBounds(bar.removeFromRight(80));
    glide_.setBounds(bar.removeFromRight(110).reduced(4, 0));
    save_.setBounds(bar.removeFromRight(150).reduced(4, 0));
    scene_.setBounds(bar.removeFromRight(200));
    b.removeFromTop(4);
    for (auto& s : strips_) s->setBounds(b.removeFromLeft(kStripWidth + 2).withTrimmedRight(2));
}

void MixerView::paint(Graphics& g) {
    g.fillAll(colours::background);
    if (strips_.empty()) {
        g.setColour(colours::dim);
        g.drawText("No channels, buses or outputs yet: add them on the Routing page.", getLocalBounds(), Justification::centred);
    }
}

void MixerView::changeListenerCallback(ChangeBroadcaster*) { rebuild(); }

void MixerView::timerCallback() {
    // A scene gliding moves faders the model hasn't seen: read them again while it does.
    if (model_.controller().handle(Json{{"cmd", "scenes"}}).value("gliding", false)) model_.sync();
    const Json meters = model_.meters();
    for (auto& s : strips_) {
        const std::string key = std::to_string(s->id);
        s->meter.setLevel(meters.contains(key) ? meters[key].value("level", 0.0f) : 0.0f);
    }
}

Slider* MixerView::fader(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->fader;
    return nullptr;
}
Button* MixerView::mute(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->mute;
    return nullptr;
}
LedMeter* MixerView::meter(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->meter;
    return nullptr;
}

// ---------------------------------------------------------------- StackView

struct StackView::Slot : Component {
    uint32_t index = 0;
    Label title;
    ToggleButton in{"In"};
    TextButton up{"^"}, down{"v"}, remove{"x"}, edit{"Edit"};
    bool hasEditor = false;
    LedMeter meter;
    struct Control {
        uint32_t param = 0;
        bool readOnly = false;
        float min = 0.0f, max = 1.0f;
        std::unique_ptr<Label> label;
        std::unique_ptr<Slider> slider;
        std::unique_ptr<ToggleButton> toggle;
        std::unique_ptr<ComboBox> choice;
        std::unique_ptr<Label> reading;
    };
    std::vector<Control> controls;

    int heightNeeded() const { return 34 + 26 * static_cast<int>(controls.size()); }
    void paint(Graphics& g) override {
        g.setColour(in.getToggleState() ? colours::raised : colours::panel);
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f), 4.0f);
    }
    void resized() override {
        auto b = getLocalBounds().reduced(6);
        auto top = b.removeFromTop(24);
        meter.setBounds(top.removeFromRight(14));
        remove.setBounds(top.removeFromRight(26));
        down.setBounds(top.removeFromRight(26));
        up.setBounds(top.removeFromRight(26));
        in.setBounds(top.removeFromRight(50));
        if (hasEditor) edit.setBounds(top.removeFromRight(50));
        title.setBounds(top);
        for (auto& c : controls) {
            auto row = b.removeFromTop(26);
            c.label->setBounds(row.removeFromLeft(140));
            if (c.slider) c.slider->setBounds(row);
            if (c.toggle) c.toggle->setBounds(row);
            if (c.choice) c.choice->setBounds(row.withWidth(std::min(row.getWidth(), 220)));
            if (c.reading) c.reading->setBounds(row);
        }
    }
};

// A section's own editor in a window of its own. The plugin's view is a child of this window's
// native handle; it goes before the window does.
struct StackView::EditorWindow : DocumentWindow {
    Model& model;
    uint32_t node, slot;
    Component holder;
    bool open = false;
    std::function<void()> onClose;
    EditorWindow(Model& m, uint32_t n, uint32_t s, const String& title)
        : DocumentWindow(title, colours::background, DocumentWindow::closeButton), model(m), node(n), slot(s) {
        setUsingNativeTitleBar(true);
        holder.setSize(400, 300);
        setContentNonOwned(&holder, true);
        setVisible(true);
        uint32_t w = 0, h = 0;
        if (auto* peer = getPeer()) open = model.openEditor(node, slot, peer->getNativeHandle(), w, h);
        if (open && w > 0 && h > 0) {
            holder.setSize(static_cast<int>(w), static_cast<int>(h));
            setContentNonOwned(&holder, true);
        }
    }
    ~EditorWindow() override {
        if (open) model.closeEditor(node, slot);
    }
    void closeButtonPressed() override {
        if (onClose) onClose();
    }
};

void StackView::openEditor(uint32_t slot, const String& title) {
    for (auto& e : editors_)
        if (e->slot == slot && e->node == target()) {
            e->toFront(true);
            return;
        }
    auto window = std::make_unique<EditorWindow>(model_, target(), slot, title);
    if (!window->open) {
        model_.report("the editor of " + title.toStdString() + " didn't open");
        return;
    }
    EditorWindow* raw = window.get();
    window->onClose = [this, raw] {
        std::erase_if(editors_, [raw](const auto& e) { return e.get() == raw; });
    };
    editors_.push_back(std::move(window));
}

void StackView::closeEditors() { editors_.clear(); }

StackView::StackView(Model& model, uint32_t node) : model_(model), fixed_(node) {
    model_.addChangeListener(this);
    title_.setFont(Font(FontOptions(18.0f, Font::bold)));
    addAndMakeVisible(title_);
    add_.setTextWhenNothingSelected("Add section...");
    preset_.setTextWhenNothingSelected("Preset...");
    key_.setTextWhenNothingSelected("Key: none");
    preset_.addItemList({"BROADCAST", "CALLS", "CLEAN"}, 1);
    add_.onChange = [this] {
        const int i = add_.getSelectedItemIndex();
        if (i >= 0 && static_cast<size_t>(i) < modifierIds_.size() && target())
            model_.addSection(target(), modifierIds_[static_cast<size_t>(i)]);
        add_.setSelectedId(0, dontSendNotification);
    };
    preset_.onChange = [this] {
        if (preset_.getSelectedId() > 0 && target()) model_.applyPreset(target(), preset_.getText().toStdString());
        preset_.setSelectedId(0, dontSendNotification);
    };
    key_.onChange = [this] {
        const int i = key_.getSelectedItemIndex();
        if (!target() || i < 0) return;
        if (i == 0) model_.clearKey(target());
        else model_.setKey(static_cast<uint32_t>(std::stoul(keyIds_[static_cast<size_t>(i - 1)])), target());
    };
    remove_.onClick = [this] {
        if (target()) model_.removeNode(target());
    };
    for (Component* c : std::initializer_list<Component*>{&add_, &preset_, &key_, &remove_}) addAndMakeVisible(c);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);
    rebuild();
    startTimerHz(15);
}

StackView::~StackView() {
    closeEditors();
    model_.removeChangeListener(this);
}

void StackView::rebuild() {
    const uint32_t node = target();
    const auto n = node ? model_.node(node) : std::nullopt;
    const bool hasStack = n && (*n)["kind"] != "source";
    Json stack = hasStack ? model_.stack(node) : Json::object();
    const Json slots = stack.value("slots", Json::array());

    std::string shape = std::to_string(node) + ":";
    for (const Json& s : slots) shape += s["modifier"].get<std::string>() + (s["bypassed"].get<bool>() ? "-" : "+");
    if (n) shape += "/" + (*n)["name"].get<std::string>() + "/" + model_.graph()["edges"].dump();
    const auto mods = model_.modifiers();
    shape += "/" + std::to_string(mods.size());
    if (shape == shape_) return;
    shape_ = shape;
    closeEditors();  // (the sections they belong to may have gone)

    title_.setText(n ? str(*n, "name") + "  (" + str(*n, "kind") + ")" : String("Select a strip"), dontSendNotification);
    for (Component* c : std::initializer_list<Component*>{&add_, &preset_, &key_}) c->setEnabled(hasStack);
    remove_.setEnabled(n.has_value());

    add_.clear(dontSendNotification);
    modifierIds_.clear();
    for (const Json& m : mods) {
        add_.addItem(str(m, "name") + (m.value("builtin", true) ? "" : "  [" + str(m, "format") + "]"), static_cast<int>(modifierIds_.size()) + 1);
        modifierIds_.push_back(m["id"]);
    }
    key_.clear(dontSendNotification);
    keyIds_.clear();
    key_.addItem("Key: none", 1);
    for (const Json& other : model_.graph()["nodes"])
        if (other["id"] != node && other["kind"] != "output") {
            key_.addItem("Key: " + str(other, "name"), static_cast<int>(keyIds_.size()) + 2);
            keyIds_.push_back(other["id"].dump());
        }
    if (auto key = n ? model_.keyOf(node) : std::nullopt) {
        for (size_t i = 0; i < keyIds_.size(); ++i)
            if (keyIds_[i] == std::to_string(*key)) key_.setSelectedItemIndex(static_cast<int>(i) + 1, dontSendNotification);
    } else {
        key_.setSelectedItemIndex(0, dontSendNotification);
    }

    slots_.clear();
    for (size_t i = 0; i < slots.size(); ++i) {
        const Json& s = slots[i];
        auto slot = std::make_unique<Slot>();
        slot->index = static_cast<uint32_t>(i);
        slot->title.setText(str(s, "name"), dontSendNotification);
        slot->title.setFont(Font(FontOptions(15.0f, Font::bold)));
        slot->in.setToggleState(!s["bypassed"].get<bool>(), dontSendNotification);
        const uint32_t index = slot->index;
        slot->in.onClick = [this, index, b = &slot->in] { model_.setBypassed(target(), index, !b->getToggleState()); };
        slot->up.onClick = [this, index] { model_.moveSection(target(), index, -1); };
        slot->down.onClick = [this, index] { model_.moveSection(target(), index, +1); };
        slot->remove.onClick = [this, index] { model_.removeSection(target(), index); };
        slot->hasEditor = s.value("editor", false);
        if (slot->hasEditor) {
            slot->edit.onClick = [this, index, name = str(s, "name")] { openEditor(index, name); };
            slot->addAndMakeVisible(slot->edit);
        }
        for (Component* c : std::initializer_list<Component*>{&slot->title, &slot->in, &slot->up, &slot->down, &slot->remove, &slot->meter})
            slot->addAndMakeVisible(c);
        for (const Json& p : s["params"]) {
            Slot::Control c;
            c.param = p["id"];
            c.readOnly = p.value("readOnly", false);
            c.min = p["min"];
            c.max = p["max"];
            String unit = str(p, "unit");
            c.label = std::make_unique<Label>();
            c.label->setText(str(p, "name"), dontSendNotification);
            c.label->setColour(Label::textColourId, colours::dim);
            slot->addAndMakeVisible(*c.label);
            const uint32_t param = c.param;
            if (c.readOnly) {
                c.reading = std::make_unique<Label>();
                c.reading->setColour(Label::textColourId, colours::accent);
                slot->addAndMakeVisible(*c.reading);
            } else if (p.contains("choices")) {
                c.choice = std::make_unique<ComboBox>();
                int item = 1;
                for (const Json& label : p["choices"]) c.choice->addItem(String::fromUTF8(label.get<std::string>().c_str()), item++);
                c.choice->setSelectedItemIndex(static_cast<int>(std::lround(p["value"].get<float>() - c.min)), dontSendNotification);
                c.choice->onChange = [this, index, param, min = c.min, box = c.choice.get()] {
                    model_.setParam(target(), index, param, min + static_cast<float>(box->getSelectedItemIndex()));
                };
                slot->addAndMakeVisible(*c.choice);
            } else if (p.value("switch", false)) {
                c.toggle = std::make_unique<ToggleButton>();
                c.toggle->setToggleState(p["value"].get<float>() >= 0.5f, dontSendNotification);
                c.toggle->onClick = [this, index, param, t = c.toggle.get()] {
                    model_.setParam(target(), index, param, t->getToggleState() ? 1.0f : 0.0f);
                };
                slot->addAndMakeVisible(*c.toggle);
            } else {
                c.slider = std::make_unique<Slider>(Slider::LinearHorizontal, Slider::TextBoxRight);
                c.slider->setRange(c.min, c.max, p.value("stepped", false) ? 1.0 : 0.0);
                if (unit == "Hz" && c.min > 0.0f) c.slider->setSkewFactorFromMidPoint(std::sqrt(static_cast<double>(c.min) * c.max));
                c.slider->setValue(p["value"].get<float>(), dontSendNotification);
                c.slider->setDoubleClickReturnValue(true, p["default"].get<float>());
                if (unit.isNotEmpty()) c.slider->setTextValueSuffix(" " + unit);
                c.slider->setNumDecimalPlacesToDisplay(p.value("stepped", false) ? 0 : 1);
                c.slider->setTextBoxStyle(Slider::TextBoxRight, false, 80, 20);
                c.slider->onValueChange = [this, index, param, sl = c.slider.get()] {
                    model_.setParam(target(), index, param, static_cast<float>(sl->getValue()));
                };
                slot->addAndMakeVisible(*c.slider);
            }
            slot->controls.push_back(std::move(c));
        }
        content_.addAndMakeVisible(*slot);
        slots_.push_back(std::move(slot));
    }
    resized();
}

void StackView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto head = b.removeFromTop(28);
    remove_.setBounds(head.removeFromRight(110));
    title_.setBounds(head);
    auto row = b.removeFromTop(30).reduced(0, 3);
    const int w = row.getWidth() / 3;
    add_.setBounds(row.removeFromLeft(w).reduced(2, 0));
    preset_.setBounds(row.removeFromLeft(w).reduced(2, 0));
    key_.setBounds(row.reduced(2, 0));
    viewport_.setBounds(b);
    int y = 0;
    const int width = std::max(200, viewport_.getMaximumVisibleWidth());
    for (auto& s : slots_) {
        s->setBounds(0, y, width, s->heightNeeded());
        y += s->heightNeeded() + 4;
    }
    content_.setSize(width, std::max(y, 1));
}

void StackView::paint(Graphics& g) { g.fillAll(colours::panel); }

void StackView::changeListenerCallback(ChangeBroadcaster*) { rebuild(); }

void StackView::timerCallback() {
    if (!target() || slots_.empty()) return;
    const Json stack = model_.stack(target());
    const Json slots = stack.value("slots", Json::array());
    for (auto& s : slots_) {
        if (s->index >= slots.size()) continue;
        const Json& js = slots[s->index];
        s->meter.setLevel(js.value("level", 0.0f));
        for (auto& c : s->controls) {
            if (!c.reading) continue;
            for (const Json& p : js["params"])
                if (p["id"] == c.param)
                    c.reading->setText(p.contains("text") ? str(p, "text") : String(p["value"].get<float>(), 1) + " " + str(p, "unit"),
                                       dontSendNotification);
        }
    }
}

Slider* StackView::paramSlider(uint32_t slot, uint32_t param) {
    for (auto& s : slots_)
        if (s->index == slot)
            for (auto& c : s->controls)
                if (c.param == param) return c.slider.get();
    return nullptr;
}

ComboBox* StackView::paramChoice(uint32_t slot, uint32_t param) {
    for (auto& s : slots_)
        if (s->index == slot)
            for (auto& c : s->controls)
                if (c.param == param) return c.choice.get();
    return nullptr;
}

Button* StackView::editButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot && s->hasEditor) return &s->edit;
    return nullptr;
}

Button* StackView::bypassButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot) return &s->in;
    return nullptr;
}

// ---------------------------------------------------------------- RoutingView

RoutingView::RoutingView(Model& model) : model_(model) {
    model_.addChangeListener(this);
    addSource_.onClick = [this] { showAddMenu("source"); };
    addChannel_.onClick = [this] { showAddMenu("channel"); };
    addBus_.onClick = [this] { showAddMenu("bus"); };
    addOutput_.onClick = [this] { showAddMenu("output"); };
    for (Component* c : std::initializer_list<Component*>{&addSource_, &addChannel_, &addBus_, &addOutput_}) addAndMakeVisible(c);
}

RoutingView::~RoutingView() { model_.removeChangeListener(this); }

void RoutingView::resized() {
    auto row = getLocalBounds().removeFromTop(40).reduced(8, 6);
    const int w = row.getWidth() / 4;
    for (TextButton* b : {&addSource_, &addChannel_, &addBus_, &addOutput_}) b->setBounds(row.removeFromLeft(w).reduced(6, 0));
}

Rectangle<int> RoutingView::blockBounds(uint32_t node) const {
    const char* kinds[] = {"source", "channel", "bus", "output"};
    auto area = getLocalBounds().withTrimmedTop(44).reduced(8);
    const int column = area.getWidth() / 4;
    for (int k = 0; k < 4; ++k) {
        const auto list = model_.nodes(kinds[k]);
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i]["id"] == node)
                return {area.getX() + k * column + 14, area.getY() + 26 + static_cast<int>(i) * 52, column - 28, 40};
    }
    return {};
}

void RoutingView::paint(Graphics& g) {
    g.fillAll(colours::background);
    auto area = getLocalBounds().withTrimmedTop(44).reduced(8);
    const int column = area.getWidth() / 4;
    const char* titles[] = {"SOURCES", "CHANNELS", "BUSES", "OUTPUTS"};
    g.setColour(colours::dim);
    for (int k = 0; k < 4; ++k) g.drawText(titles[k], area.getX() + k * column, area.getY(), column, 20, Justification::centred);

    // Routes, then keys (dashed), under the blocks.
    for (const Json& e : model_.graph()["edges"]) {
        const auto a = blockBounds(e["from"]).toFloat(), b = blockBounds(e["to"]).toFloat();
        if (a.isEmpty() || b.isEmpty()) continue;
        Path p;
        const Point<float> from{a.getRight(), a.getCentreY()}, to{b.getX(), b.getCentreY()};
        p.startNewSubPath(from);
        p.cubicTo(from.translated(40.0f, 0.0f), to.translated(-40.0f, 0.0f), to);
        const bool lit = armed_ && (e["from"] == armed_ || e["to"] == armed_);
        g.setColour(lit ? colours::accent : colours::line.brighter(0.4f));
        if (e.value("key", false)) {
            Path dashed;
            const float dashes[] = {5.0f, 4.0f};
            PathStrokeType(1.5f).createDashedStroke(dashed, p, dashes, 2);
            g.fillPath(dashed);
        } else {
            g.strokePath(p, PathStrokeType(lit ? 2.5f : 1.8f));
        }
    }
    for (const Json& n : model_.graph()["nodes"]) {
        const auto r = blockBounds(n["id"]).toFloat();
        const bool isArmed = n["id"] == armed_;
        g.setColour(isArmed ? colours::raised.brighter(0.25f) : colours::raised);
        g.fillRoundedRectangle(r, 5.0f);
        g.setColour(colours::forKind(n["kind"]));
        g.fillRoundedRectangle(r.withWidth(5.0f), 2.0f);
        if (isArmed) {
            g.setColour(colours::accent);
            g.drawRoundedRectangle(r, 5.0f, 2.0f);
        }
        g.setColour(colours::text);
        g.drawText(str(n, "name"), r.reduced(12.0f, 0.0f).toNearestInt(), Justification::centredLeft);
        if (n.contains("device")) {
            g.setColour(colours::dim);
            g.drawText(str(n, "device"), r.reduced(12.0f, 2.0f).toNearestInt(), Justification::bottomRight);
        }
    }
    if (model_.graph()["nodes"].empty()) {
        g.setColour(colours::dim);
        g.drawText("Add a source, a channel and an output, then click one block and another to connect them.", area,
                   Justification::centred);
    }
}

std::string RoutingView::click(uint32_t node) {
    if (!model_.node(node)) return "no such node";
    model_.select(node);
    if (armed_ == 0 || armed_ == node) {
        armed_ = armed_ == node ? 0 : node;
        repaint();
        return {};
    }
    const uint32_t from = armed_;
    armed_ = 0;
    repaint();
    return model_.toggleRoute(from, node);
}

void RoutingView::mouseDown(const MouseEvent& e) {
    for (const Json& n : model_.graph()["nodes"])
        if (blockBounds(n["id"]).contains(e.getPosition())) {
            if (e.mods.isPopupMenu()) showNodeMenu(n["id"]);
            else click(n["id"]);
            return;
        }
    armed_ = 0;
    repaint();
}

void RoutingView::showNodeMenu(uint32_t node) {
    PopupMenu menu;
    menu.addItem(1, "Remove");
    if (armed_ && armed_ != node) menu.addItem(2, "Key this from the highlighted block");
    if (model_.keyOf(node)) menu.addItem(3, "Clear its key");
    menu.showMenuAsync(PopupMenu::Options(), [this, node](int r) {
        if (r == 1) model_.removeNode(node);
        if (r == 2) model_.setKey(armed_, node);
        if (r == 3) model_.clearKey(node);
    });
}

void RoutingView::showAddMenu(const std::string& kind) {
    PopupMenu menu;
    std::vector<std::pair<std::string, std::string>> choices;  // (name, device)
    if (kind == "source") {
        choices.push_back({"Microphone", "default"});
        choices.push_back({"Pads", "pads"});
        choices.push_back({"Tape", "tape"});
        for (const Json& d : model_.devices())
            if (d.value("present", false)) {
                if (d["flow"] == "recording") choices.push_back({d["name"], d["id"]});
                else choices.push_back({"What " + d["name"].get<std::string>() + " plays", "loopback:" + d["id"].get<std::string>()});
            }
        choices.push_back({"An app...", "app:"});
    } else if (kind == "output") {
        choices.push_back({"Master (this device)", "master"});
        for (const Json& d : model_.devices())
            if (d.value("present", false) && d["flow"] == "playback") choices.push_back({d["name"], d["id"]});
    } else {
        choices.push_back({kind == "channel" ? "Stereo channel" : "Stereo bus", ""});
        choices.push_back({kind == "channel" ? "Mono channel" : "Mono bus", ""});
    }
    for (size_t i = 0; i < choices.size(); ++i) menu.addItem(static_cast<int>(i) + 1, String::fromUTF8(choices[i].first.c_str()));
    menu.showMenuAsync(PopupMenu::Options(), [this, kind, choices](int r) {
        if (r <= 0) return;
        auto [name, device] = choices[static_cast<size_t>(r - 1)];
        const uint32_t channels = name.rfind("Mono", 0) == 0 ? 1u : 2u;
        if (device == "app:") {
            auto* w = new AlertWindow("Capture an app", "The app's program name (as in Task Manager), e.g. Spotify.exe", MessageBoxIconType::NoIcon);
            w->addTextEditor("exe", "Spotify.exe");
            w->addButton("Add", 1);
            w->addButton("Cancel", 0);
            w->enterModalState(true, ModalCallbackFunction::create([this, w](int ok) {
                const std::string exe = w->getTextEditorContents("exe").toStdString();
                if (ok && !exe.empty()) model_.addNode("source", exe, 2, "app:" + exe);
            }), true);
            return;
        }
        if (kind == "channel" || kind == "bus") name = (kind == "channel" ? "Channel " : "Bus ") + std::to_string(model_.nodes(kind).size() + 1);
        model_.addNode(kind, name, channels, device);
    });
}

// ---------------------------------------------------------------- DevicesView

struct DevicesView::Row : Component {
    std::string id;
    Label name, flow;
    Slider volume{Slider::LinearHorizontal, Slider::TextBoxRight};
    ToggleButton muted{"Mute"};
    TextButton makeDefault{"Make default"};
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        makeDefault.setBounds(b.removeFromRight(120));
        muted.setBounds(b.removeFromRight(70));
        flow.setBounds(b.removeFromLeft(90));
        name.setBounds(b.removeFromLeft(b.getWidth() / 2));
        volume.setBounds(b);
    }
};

DevicesView::DevicesView(Model& model) : model_(model) {
    refresh();
    startTimer(1000);
}

void DevicesView::refresh() {
    const Json list = model_.devices();
    std::string shape;
    for (const Json& d : list)
        if (d.value("present", false)) shape += d["id"].get<std::string>() + ";";
    if (shape != shape_) {
        shape_ = shape;
        rows_.clear();
        for (const Json& d : list) {
            if (!d.value("present", false)) continue;
            auto r = std::make_unique<Row>();
            r->id = d["id"];
            r->name.setText(str(d, "name"), dontSendNotification);
            r->flow.setText(str(d, "flow"), dontSendNotification);
            r->flow.setColour(Label::textColourId, colours::dim);
            r->volume.setRange(0.0, 100.0, 1.0);
            r->volume.setTextValueSuffix(" %");
            const std::string id = r->id;
            r->volume.onDragEnd = [this, id, v = &r->volume] {
                model_.run(Json{{"cmd", "setVolume"}, {"device", id}, {"value", v->getValue() / 100.0}});
            };
            r->muted.onClick = [this, id, m = &r->muted] { model_.run(Json{{"cmd", "setMuted"}, {"device", id}, {"muted", m->getToggleState()}}); };
            r->makeDefault.onClick = [this, id] {
                for (const char* role : {"console", "multimedia", "communications"})
                    model_.run(Json{{"cmd", "setDefault"}, {"device", id}, {"role", role}});
            };
            for (Component* c : std::initializer_list<Component*>{&r->name, &r->flow, &r->volume, &r->muted, &r->makeDefault}) r->addAndMakeVisible(c);
            addAndMakeVisible(*r);
            rows_.push_back(std::move(r));
        }
        resized();
    }
    for (auto& r : rows_)
        for (const Json& d : list)
            if (d["id"] == r->id) {
                if (!r->volume.isMouseButtonDown() && d.contains("volume")) r->volume.setValue(d["volume"].get<double>() * 100.0, dontSendNotification);
                if (d.contains("muted")) r->muted.setToggleState(d["muted"].get<bool>(), dontSendNotification);
                const bool isDefault = d.contains("default") && d["default"].value("console", false);
                r->makeDefault.setEnabled(!isDefault);
                r->makeDefault.setButtonText(isDefault ? "Default" : "Make default");
            }
}

void DevicesView::resized() {
    auto b = getLocalBounds().reduced(8);
    for (auto& r : rows_) r->setBounds(b.removeFromTop(34));
}

void DevicesView::paint(Graphics& g) {
    g.fillAll(colours::background);
    if (rows_.empty()) {
        g.setColour(colours::dim);
        g.drawText("No devices (device control isn't available here).", getLocalBounds(), Justification::centred);
    }
}

// ---------------------------------------------------------------- PluginsView

struct PluginsView::Rows : ListBoxModel {
    PluginsView& owner;
    explicit Rows(PluginsView& o) : owner(o) {}
    int getNumRows() override { return static_cast<int>(owner.found_.size() + owner.problems_.size()); }
    void paintListBoxItem(int row, Graphics& g, int w, int h, bool selected) override {
        if (selected) g.fillAll(colours::raised);
        const auto r = static_cast<size_t>(row);
        if (r < owner.found_.size()) {
            const auto& p = owner.found_[r];
            g.setColour(colours::text);
            g.drawText(String::fromUTF8((p.name + "   " + p.vendor).c_str()), 8, 0, w - 140, h, Justification::centredLeft);
            g.setColour(colours::dim);
            g.drawText(hosts::toString(p.format), w - 130, 0, 120, h, Justification::centredRight);
        } else if (r - owner.found_.size() < owner.problems_.size()) {
            g.setColour(colours::hot);
            g.drawText(String::fromUTF8(owner.problems_[r - owner.found_.size()].c_str()), 8, 0, w - 16, h, Justification::centredLeft);
        }
    }
    void listBoxItemDoubleClicked(int row, const MouseEvent&) override {
        if (static_cast<size_t>(row) < owner.found_.size()) owner.model_.addPlugin(owner.found_[static_cast<size_t>(row)]);
    }
};

PluginsView::PluginsView(Model& model, std::string scanTool) : model_(model), tool_(std::move(scanTool)) {
    rows_ = std::make_unique<Rows>(*this);
    list_.setModel(rows_.get());
    list_.setRowHeight(26);
    scan_.onClick = [this] { scan(); };
    status_.setText("Plugins are scanned in a separate process, so one that crashes can't take Faider with it. "
                    "Double-click a plugin to add it to the sections.", dontSendNotification);
    status_.setColour(Label::textColourId, colours::dim);
    addAndMakeVisible(scan_);
    addAndMakeVisible(status_);
    addAndMakeVisible(list_);
}

PluginsView::~PluginsView() {
    if (scanner_) scanner_->stopThread(30000);
}

void PluginsView::scan() {
    if (scanner_ && scanner_->isThreadRunning()) return;
    scan_.setEnabled(false);
    status_.setText("Scanning...", dontSendNotification);
    scanDone_ = false;
    struct Scanner : Thread {
        PluginsView& v;
        explicit Scanner(PluginsView& owner) : Thread("plugin scan"), v(owner) {}
        void run() override {
            for (auto format : {hosts::Format::Clap, hosts::Format::Vst3, hosts::Format::Lv2})
                for (const auto& folder : hosts::standardFolders(format))
                    for (const auto& path : hosts::findPlugins(format, folder)) {
                        if (threadShouldExit()) return;
                        std::string error;
                        auto found = hosts::scanOutOfProcess(format, path, v.tool_, error);
                        std::lock_guard<std::mutex> lock(v.mutex_);
                        for (auto& p : found) v.incoming_.push_back(std::move(p));
                        if (!error.empty() && found.empty()) v.incomingProblems_.push_back(path + ": " + error);
                    }
            v.scanDone_ = true;
        }
    };
    scanner_ = std::make_unique<Scanner>(*this);
    scanner_->startThread();
    startTimer(200);
}

void PluginsView::timerCallback() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& p : incoming_) found_.push_back(std::move(p));
        for (auto& p : incomingProblems_) problems_.push_back(std::move(p));
        incoming_.clear();
        incomingProblems_.clear();
    }
    list_.updateContent();
    if (scanDone_) {
        stopTimer();
        scan_.setEnabled(true);
        status_.setText(String(static_cast<int>(found_.size())) + " plugins found" +
                            (problems_.empty() ? String() : ", " + String(static_cast<int>(problems_.size())) + " couldn't be read") +
                            ". Double-click one to add it to the sections.",
                        dontSendNotification);
    }
}

void PluginsView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(32);
    scan_.setBounds(top.removeFromLeft(160));
    status_.setBounds(top.withTrimmedLeft(10));
    list_.setBounds(b.withTrimmedTop(6));
}

void PluginsView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- MidiView

struct MidiView::Row : Component {
    Label text;
    TextButton remove{"Remove"};
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        remove.setBounds(b.removeFromRight(90));
        text.setBounds(b);
    }
};

MidiView::MidiView(Model& model) : model_(model) {
    action_.addItemList({"Fader", "Mute", "Section in/out", "Parameter"}, 1);
    action_.setSelectedId(1, dontSendNotification);
    node_.setTextWhenNothingSelected("Strip...");
    slot_.setTextWhenNothingSelected("Section...");
    param_.setTextWhenNothingSelected("Parameter...");
    node_.onChange = [this] { fillSlots(); };
    action_.onChange = [this] { fillSlots(); };
    slot_.onChange = [this] { fillSlots(); };
    learn_.onClick = [this] {
        const int n = node_.getSelectedItemIndex();
        if (n < 0) return model_.report("choose a strip to learn for");
        static const char* actions[] = {"fader", "mute", "bypass", "param"};
        Json target = {{"action", actions[std::max(0, action_.getSelectedItemIndex())]}, {"node", nodeIds_[static_cast<size_t>(n)]}};
        if (action_.getSelectedItemIndex() >= 2) target["slot"] = std::max(0, slot_.getSelectedItemIndex());
        if (action_.getSelectedItemIndex() == 3) {
            if (param_.getSelectedItemIndex() < 0) return model_.report("choose a parameter to learn for");
            target["param"] = paramIds_[static_cast<size_t>(param_.getSelectedItemIndex())];
        }
        model_.run(Json{{"cmd", "midiLearn"}, {"target", target}});
        refresh();
    };
    status_.setColour(Label::textColourId, colours::dim);
    for (Component* c : std::initializer_list<Component*>{&node_, &action_, &slot_, &param_, &learn_, &status_}) addAndMakeVisible(c);
    model_.addChangeListener(this);
    fillTargets();
    refresh();
    startTimer(250);
}

MidiView::~MidiView() { model_.removeChangeListener(this); }

void MidiView::fillTargets() {
    const int was = node_.getSelectedItemIndex();
    node_.clear(dontSendNotification);
    nodeIds_.clear();
    for (const Json& n : model_.graph()["nodes"])
        if (n["kind"] != "source") {
            nodeIds_.push_back(n["id"]);
            node_.addItem(str(n, "name"), static_cast<int>(nodeIds_.size()));
        }
    if (was >= 0 && was < static_cast<int>(nodeIds_.size())) node_.setSelectedItemIndex(was, dontSendNotification);
    fillSlots();
}

void MidiView::fillSlots() {
    const bool needsSlot = action_.getSelectedItemIndex() >= 2, needsParam = action_.getSelectedItemIndex() == 3;
    slot_.setVisible(needsSlot);
    param_.setVisible(needsParam);
    const int n = node_.getSelectedItemIndex(), wasSlot = slot_.getSelectedItemIndex();
    slot_.clear(dontSendNotification);
    param_.clear(dontSendNotification);
    paramIds_.clear();
    if (n < 0) return;
    const Json slots = model_.stack(nodeIds_[static_cast<size_t>(n)]).value("slots", Json::array());
    int item = 1;
    for (const Json& s : slots) slot_.addItem(str(s, "name"), item++);
    if (wasSlot >= 0 && wasSlot < static_cast<int>(slots.size())) slot_.setSelectedItemIndex(wasSlot, dontSendNotification);
    const int s = slot_.getSelectedItemIndex();
    if (s >= 0)
        for (const Json& p : slots[static_cast<size_t>(s)]["params"])
            if (!p.value("readOnly", false)) {
                paramIds_.push_back(p["id"]);
                param_.addItem(str(p, "name"), static_cast<int>(paramIds_.size()));
            }
}

void MidiView::refresh() {
    const Json reply = model_.controller().handle(Json{{"cmd", "midiMappings"}});
    const Json devices = model_.controller().handle(Json{{"cmd", "midiDevices"}}).value("devices", Json::array());
    const bool learning = reply.value("learning", false);
    learn_.setButtonText(learning ? "Waiting for a control..." : "Learn");
    status_.setText(devices.empty() ? String("No MIDI inputs found.")
                                    : "Inputs: " + String::fromUTF8(devices.dump().c_str()).removeCharacters("[]\""),
                    dontSendNotification);
    const Json list = reply.value("mappings", Json::array());
    if (list.dump() == shape_) return;
    shape_ = list.dump();
    rows_.clear();
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& m = list[i];
        auto row = std::make_unique<Row>();
        const Json& s = m["source"];
        const Json& t = m["target"];
        String target = str(t, "action") + " of ";
        if (auto n = model_.node(t["node"])) target += str(*n, "name");
        if (t.contains("slot")) target += ", section " + String(t["slot"].get<int>() + 1);
        if (t.contains("param")) target += ", parameter " + String(t["param"].get<int>());
        const String source = (s["kind"] == "note" ? "Note " : "CC ") + String(s["number"].get<int>()) +
                              (s["channel"].get<int>() ? " ch " + String(s["channel"].get<int>()) : String()) +
                              (s.contains("device") ? "  (" + str(s, "device") + ")" : String());
        row->text.setText(source + "  ->  " + target, dontSendNotification);
        row->remove.onClick = [this, i] {
            model_.run(Json{{"cmd", "midiUnmap"}, {"index", i}});
            refresh();
        };
        row->addAndMakeVisible(row->text);
        row->addAndMakeVisible(row->remove);
        addAndMakeVisible(*row);
        rows_.push_back(std::move(row));
    }
    resized();
}

void MidiView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(30);
    learn_.setBounds(top.removeFromRight(170));
    const int w = top.getWidth() / 4;
    node_.setBounds(top.removeFromLeft(w).reduced(2, 0));
    action_.setBounds(top.removeFromLeft(w).reduced(2, 0));
    slot_.setBounds(top.removeFromLeft(w).reduced(2, 0));
    param_.setBounds(top.reduced(2, 0));
    status_.setBounds(b.removeFromTop(26));
    for (auto& r : rows_) r->setBounds(b.removeFromTop(32));
}

void MidiView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- PadsView / TapeView

namespace {
// The nodes whose device is device into a box; their ids into ids. Keeps the selection.
void fillSources(Model& model, ComboBox& box, std::vector<uint32_t>& ids, const char* device) {
    const int was = box.getSelectedItemIndex();
    std::vector<uint32_t> now;
    StringArray names;
    for (const Json& n : model.nodes("source"))
        if (n.value("device", "") == device) {
            now.push_back(n["id"]);
            names.add(str(n, "name"));
        }
    if (now == ids) return;
    ids = now;
    box.clear(dontSendNotification);
    box.addItemList(names, 1);
    box.setSelectedItemIndex(was >= 0 && was < names.size() ? was : 0, dontSendNotification);
}
}  // namespace

PadsView::PadsView(Model& model) : model_(model) {
    node_.setTextWhenNothingSelected("Add a Pads source on the Routing page");
    node_.onChange = [this] { refresh(); };
    addAndMakeVisible(node_);
    for (int b = 0; b < 4; ++b) {
        banks_[static_cast<size_t>(b)] = std::make_unique<TextButton>(String::charToString(static_cast<juce_wchar>('A' + b)));
        banks_[static_cast<size_t>(b)]->setClickingTogglesState(false);
        banks_[static_cast<size_t>(b)]->onClick = [this, b] { setBank(b); };
        addAndMakeVisible(*banks_[static_cast<size_t>(b)]);
    }
    for (int i = 0; i < 16; ++i) {
        auto& p = pads_[static_cast<size_t>(i)];
        p = std::make_unique<TextButton>();
        p->setTriggeredOnMouseDown(true);
        p->onClick = [this, i] {
            const uint32_t pad = static_cast<uint32_t>(bank_ * 16 + i);
            if (ModifierKeys::getCurrentModifiers().isPopupMenu()) {
                PopupMenu menu;
                menu.addItem(1, "Load a file...");
                menu.addItem(2, "Stop");
                menu.showMenuAsync(PopupMenu::Options(), [this, pad](int r) {
                    if (r == 2) model_.run(Json{{"cmd", "padStop"}, {"node", node()}, {"pad", pad}});
                    if (r != 1) return;
                    chooser_ = std::make_unique<FileChooser>("A sound for pad " + String(pad + 1), File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
                    chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this, pad](const FileChooser& fc) {
                        if (fc.getResult() != File())
                            model_.run(Json{{"cmd", "padLoad"}, {"node", node()}, {"pad", pad}, {"path", fc.getResult().getFullPathName().toStdString()}});
                        refresh();
                    });
                });
                return;
            }
            model_.run(Json{{"cmd", "padTrigger"}, {"node", node()}, {"pad", pad}});
        };
        addAndMakeVisible(*p);
    }
    model_.addChangeListener(this);
    setBank(0);
    startTimer(1000);
}

PadsView::~PadsView() { model_.removeChangeListener(this); }

uint32_t PadsView::node() const {
    const int i = node_.getSelectedItemIndex();
    return i >= 0 && i < static_cast<int>(nodeIds_.size()) ? nodeIds_[static_cast<size_t>(i)] : 0;
}

void PadsView::setBank(int bank) {
    bank_ = bank;
    for (int b = 0; b < 4; ++b) banks_[static_cast<size_t>(b)]->setColour(TextButton::buttonColourId, b == bank ? colours::accent.darker(0.4f) : colours::raised);
    refresh();
}

void PadsView::refresh() {
    fillSources(model_, node_, nodeIds_, "pads");
    std::map<uint32_t, std::string> names;
    if (node())
        for (const Json& p : model_.controller().handle(Json{{"cmd", "pads"}, {"node", node()}}).value("pads", Json::array()))
            names[p["pad"].get<uint32_t>()] = File(String::fromUTF8(p["path"].get<std::string>().c_str())).getFileNameWithoutExtension().toStdString();
    for (int i = 0; i < 16; ++i) {
        const uint32_t pad = static_cast<uint32_t>(bank_ * 16 + i);
        auto it = names.find(pad);
        pads_[static_cast<size_t>(i)]->setButtonText(String(pad + 1) + (it != names.end() ? "\n" + String::fromUTF8(it->second.c_str()) : String()));
        pads_[static_cast<size_t>(i)]->setColour(TextButton::buttonColourId, it != names.end() ? colours::raised.brighter(0.2f) : colours::panel);
        pads_[static_cast<size_t>(i)]->setEnabled(node() != 0);
    }
}

void PadsView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(30);
    for (int i = 3; i >= 0; --i) banks_[static_cast<size_t>(i)]->setBounds(top.removeFromRight(40).reduced(2, 0));
    node_.setBounds(top.removeFromLeft(300));
    b.removeFromTop(8);
    const int size = std::min(b.getWidth(), b.getHeight()) / 4;
    for (int i = 0; i < 16; ++i)
        pads_[static_cast<size_t>(i)]->setBounds(b.getX() + (i % 4) * size, b.getY() + (i / 4) * size, size - 6, size - 6);
}

void PadsView::paint(Graphics& g) { g.fillAll(colours::background); }

TapeView::TapeView(Model& model) : model_(model) {
    node_.setTextWhenNothingSelected("Add a Tape source on the Routing page");
    node_.onChange = [this] { refresh(); };
    auto send = [this](const char* cmd) { model_.run(Json{{"cmd", cmd}, {"node", node()}}); refresh(); };
    play_.onClick = [send] { send("tapePlay"); };
    pause_.onClick = [send] { send("tapePause"); };
    next_.onClick = [send] { send("tapeNext"); };
    clear_.onClick = [send] { send("tapeClear"); };
    add_.onClick = [this] {
        chooser_ = std::make_unique<FileChooser>("Add to the tape", File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
        chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                              [this](const FileChooser& fc) {
                                  for (const File& f : fc.getResults())
                                      model_.run(Json{{"cmd", "tapeAdd"}, {"node", node()}, {"path", f.getFullPathName().toStdString()}});
                                  refresh();
                              });
    };
    position_.setColour(Label::textColourId, colours::accent);
    for (Component* c : std::initializer_list<Component*>{&node_, &add_, &play_, &pause_, &next_, &clear_, &position_}) addAndMakeVisible(c);
    model_.addChangeListener(this);
    refresh();
    startTimer(250);
}

TapeView::~TapeView() { model_.removeChangeListener(this); }

uint32_t TapeView::node() const {
    const int i = node_.getSelectedItemIndex();
    return i >= 0 && i < static_cast<int>(nodeIds_.size()) ? nodeIds_[static_cast<size_t>(i)] : 0;
}

void TapeView::refresh() {
    fillSources(model_, node_, nodeIds_, "tape");
    for (Button* b : {&add_, &play_, &pause_, &next_, &clear_}) b->setEnabled(node() != 0);
    if (!node()) {
        items_.clear();
        shape_.clear();
        position_.setText({}, dontSendNotification);
        return;
    }
    const Json t = model_.controller().handle(Json{{"cmd", "tape"}, {"node", node()}});
    const Json list = t.value("playlist", Json::array());
    const int current = t.value("current", -1);
    const std::string shape = list.dump() + std::to_string(current);
    if (shape != shape_) {
        shape_ = shape;
        items_.clear();
        for (size_t i = 0; i < list.size(); ++i) {
            auto label = std::make_unique<Label>();
            label->setText(String(static_cast<int>(i) + 1) + ".  " + File(String::fromUTF8(list[i].get<std::string>().c_str())).getFileName(),
                           dontSendNotification);
            label->setColour(Label::textColourId, static_cast<int>(i) == current ? colours::accent : colours::text);
            addAndMakeVisible(*label);
            items_.push_back(std::move(label));
        }
        resized();
    }
    const double pos = t.value("position", 0.0);
    position_.setText((t.value("playing", false) ? "Playing  " : "Stopped  ") + String(static_cast<int>(pos) / 60) + ":" +
                          String(static_cast<int>(pos) % 60).paddedLeft('0', 2) + (t.contains("warning") ? "   " + str(t, "warning") : String()),
                      dontSendNotification);
}

void TapeView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(30);
    node_.setBounds(top.removeFromLeft(260));
    for (Button* x : {&add_, &play_, &pause_, &next_, &clear_}) x->setBounds(top.removeFromLeft(100).reduced(3, 0));
    position_.setBounds(b.removeFromTop(28));
    for (auto& l : items_) l->setBounds(b.removeFromTop(24));
}

void TapeView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- MainComponent

MainComponent::MainComponent(Model& model, std::string scanTool, std::string info)
    : model_(model), info_(std::move(info)), mixer_(model), routing_(model), devices_(model), plugins_(model, std::move(scanTool)),
      midi_(model), pads_(model), tape_(model) {
    mixerPage_.addAndMakeVisible(mixer_);
    mixerPage_.layout = [this] { mixer_.setBounds(mixerPage_.getLocalBounds()); };
    tabs_.addTab("Mixer", colours::background, &mixerPage_, false);
    tabs_.addTab("Routing", colours::background, &routing_, false);
    tabs_.addTab("Devices", colours::background, &devices_, false);
    tabs_.addTab("Plugins", colours::background, &plugins_, false);
    tabs_.addTab("MIDI", colours::background, &midi_, false);
    tabs_.addTab("Pads", colours::background, &pads_, false);
    tabs_.addTab("Tape", colours::background, &tape_, false);
    tabs_.setTabBarDepth(32);
    addAndMakeVisible(tabs_);
    status_.setColour(Label::textColourId, colours::dim);
    status_.setText(info_, dontSendNotification);
    addAndMakeVisible(status_);
    model_.addChangeListener(this);
    setSize(1280, 760);
}

MainComponent::~MainComponent() { model_.removeChangeListener(this); }

void MainComponent::changeListenerCallback(ChangeBroadcaster*) {
    const auto& error = model_.lastError();
    status_.setColour(Label::textColourId, error.empty() ? colours::dim : colours::hot);
    status_.setText(error.empty() ? String(info_) : String::fromUTF8(error.c_str()), dontSendNotification);
}

void MainComponent::resized() {
    auto b = getLocalBounds();
    status_.setBounds(b.removeFromBottom(24).reduced(8, 2));
    tabs_.setBounds(b);
}

void MainComponent::paint(Graphics& g) { g.fillAll(colours::background); }

}  // namespace faider::ui
