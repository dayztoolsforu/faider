#include "Views.h"

#include "Language.h"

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

Colour colours::forNode(const Json& node) {
    const std::string c = node.value("colour", std::string());
    if (c.size() == 7 && c[0] == '#') return Colour::fromString("ff" + String(c.substr(1)));
    return forKind(node.value("kind", std::string()));
}

const std::vector<std::pair<const char*, const char*>>& colours::palette() {
    static const std::vector<std::pair<const char*, const char*>> list{
        {NEEDS_TRANS("Red"), "#e5534b"},  {NEEDS_TRANS("Orange"), "#e8853a"}, {NEEDS_TRANS("Yellow"), "#e8c84a"},
        {NEEDS_TRANS("Green"), "#4cc38a"}, {NEEDS_TRANS("Teal"), "#3bb7b0"},   {NEEDS_TRANS("Blue"), "#4a90d9"},
        {NEEDS_TRANS("Purple"), "#a274e0"}, {NEEDS_TRANS("Pink"), "#de6fb0"},
    };
    return list;
}

// Words that reach the screen from data (node kinds, device flows, MIDI actions, what undo would
// do): translated where they're shown, listed here so the translations check knows them.
[[maybe_unused]] static const char* const kShownWords[] = {
    NEEDS_TRANS("source"), NEEDS_TRANS("channel"), NEEDS_TRANS("bus"), NEEDS_TRANS("output"), NEEDS_TRANS("playback"),
    NEEDS_TRANS("recording"), NEEDS_TRANS("fader"), NEEDS_TRANS("pan"), NEEDS_TRANS("mute"), NEEDS_TRANS("bypass"),
    NEEDS_TRANS("param"), NEEDS_TRANS("pad"), NEEDS_TRANS("sections"), NEEDS_TRANS("colour"), NEEDS_TRANS("strip order"),
    NEEDS_TRANS("routing"),
};

// ---------------------------------------------------------------- Editors

// A section's own editor in a window of its own. The plugin's view is a child of this window's
// native handle. It remembers which modifier it shows: if that section has been rebuilt since,
// it's a different modifier (the old one closed its view as it went), so it's left alone.
struct Editors::Window : DocumentWindow {
    Model& model;
    uint32_t node, slot;
    const void* modifier;
    Component holder;
    bool open = false;
    std::function<void()> onClose;
    Window(Model& m, uint32_t n, uint32_t s, const String& title)
        : DocumentWindow(title, colours::background, DocumentWindow::closeButton), model(m), node(n), slot(s),
          modifier(m.controller().modifier(n, s)) {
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
    bool current() const { return model.controller().modifier(node, slot) == modifier; }
    ~Window() override {
        if (open && current()) model.closeEditor(node, slot);
    }
    void closeButtonPressed() override {
        if (onClose) onClose();
    }
};

Editors::Editors(Model& model) : model_(model) { model_.addChangeListener(this); }

Editors::~Editors() {
    model_.removeChangeListener(this);
    windows_.clear();
}

void Editors::closeAll() { windows_.clear(); }

bool Editors::isOpen(uint32_t node, uint32_t slot) const {
    for (auto& w : windows_)
        if (w->node == node && w->slot == slot) return true;
    return false;
}

bool Editors::open(uint32_t node, uint32_t slot, const String& title) {
    for (auto& w : windows_)
        if (w->node == node && w->slot == slot && w->current()) {
            w->toFront(true);
            return true;
        }
    auto window = std::make_unique<Window>(model_, node, slot, title);
    if (!window->open) {
        model_.report(TRANS("the editor of %1 didn't open").replace("%1", title).toStdString());
        return false;
    }
    Window* raw = window.get();
    window->onClose = [this, raw] {
        std::erase_if(windows_, [raw](const auto& w) { return w.get() == raw; });
    };
    windows_.push_back(std::move(window));
    return true;
}

void Editors::changeListenerCallback(ChangeBroadcaster*) {
    // A section gone or rebuilt: its window goes too.
    std::erase_if(windows_, [](const auto& w) { return !w->current(); });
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

void Look::drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float start, float end, Slider& s) {
    const auto area = Rectangle<int>(x, y, w, h).toFloat().reduced(2.0f);
    const float radius = std::min(area.getWidth(), area.getHeight()) * 0.5f;
    const auto centre = area.getCentre();
    const float angle = start + pos * (end - start), middle = (start + end) * 0.5f;
    // The ring.
    Path ring;
    ring.addCentredArc(centre.x, centre.y, radius - 2.0f, radius - 2.0f, 0.0f, start, end, true);
    g.setColour(colours::background);
    g.strokePath(ring, PathStrokeType(3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    // Lit from the middle to the value.
    if (std::fabs(angle - middle) > 0.01f) {
        Path lit;
        lit.addCentredArc(centre.x, centre.y, radius - 2.0f, radius - 2.0f, 0.0f, std::min(middle, angle), std::max(middle, angle), true);
        g.setColour(s.isEnabled() ? colours::accent : colours::dim);
        g.strokePath(lit, PathStrokeType(3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    }
    // The cap and its pointer.
    g.setColour(s.isEnabled() ? colours::raised.brighter(0.3f) : colours::raised);
    g.fillEllipse(area.withSizeKeepingCentre((radius - 5.0f) * 2.0f, (radius - 5.0f) * 2.0f));
    const Point<float> tip = centre.getPointOnCircumference(radius - 6.0f, angle);
    g.setColour(s.isEnabled() ? colours::text : colours::dim);
    g.drawLine(centre.x, centre.y, tip.x, tip.y, 2.0f);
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
// pan, meter and fader, an output's loudness, mute and record. Right-click: its menu; drag it
// sideways: it moves.
struct MixerView::Strip : Component, SettableTooltipClient {
    uint32_t id = 0;
    std::string kind;
    Colour colour;
    Label name;
    TextButton fx{"FX"};
    Slider pan{Slider::RotaryHorizontalVerticalDrag, Slider::NoTextBox};
    LedMeter meter;
    Slider fader{Slider::LinearVertical, Slider::TextBoxBelow};
    Label loudness;
    TextButton mute{"M"}, rec{"R"};
    std::vector<bool> sections;  // in (true) or out, in order
    bool selected = false, dragging = false;
    Rectangle<int> dots;
    std::function<void()> onPick, onMenu;
    std::function<void(int x)> onDrag, onDrop;  // x in the strip's parent

    void paint(Graphics& g) override {
        g.setColour(selected ? colours::raised.brighter(0.15f) : colours::panel);
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f);
        if (dragging) {
            g.setColour(colours::accent);
            g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f, 1.5f);
        }
        g.setColour(colour);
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
        // Always room for two rows of dots, the pan and the loudness, so every strip's fader lines up.
        dots = b.removeFromTop(20).withTrimmedLeft(std::max(0, (b.getWidth() - 50) / 2));
        b.removeFromTop(2);
        pan.setBounds(b.removeFromTop(30).withSizeKeepingCentre(30, 30));
        b.removeFromTop(2);
        auto buttons = b.removeFromBottom(22);
        mute.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2).reduced(2, 0));
        rec.setBounds(buttons.reduced(2, 0));
        loudness.setBounds(b.removeFromBottom(16));
        b.removeFromBottom(2);
        meter.setBounds(b.removeFromLeft(12));
        fader.setBounds(b);
    }
    void mouseDown(const MouseEvent& e) override {
        if (e.mods.isPopupMenu() && onMenu) onMenu();
    }
    void mouseDrag(const MouseEvent& e) override {
        if (e.mods.isPopupMenu()) return;
        if (!dragging && std::abs(e.getDistanceFromDragStartX()) > 8) {
            dragging = true;
            repaint();
        }
        if (dragging && onDrag) onDrag(e.getEventRelativeTo(getParentComponent()).x);
    }
    void mouseUp(const MouseEvent& e) override {
        if (dragging) {
            dragging = false;
            repaint();
            if (onDrop) onDrop(e.getEventRelativeTo(getParentComponent()).x);
            return;
        }
        if (e.mouseWasClicked() && !e.mods.isPopupMenu() && onPick) onPick();  // a click on the strip (its name, its top) picks it
    }
};

MixerView::MixerView(Model& model, Editors* editors) : model_(model), editors_(editors) {
    model_.addChangeListener(this);
    save_.setButtonText(TRANS("Save scene as..."));
    recall_.setButtonText(TRANS("Recall"));
    undo_.setButtonText(TRANS("Undo"));
    redo_.setButtonText(TRANS("Redo"));
    scene_.setTextWhenNothingSelected(TRANS("Scene..."));
    glide_.addItemList({TRANS("At once"), TRANS("Glide 1 s"), TRANS("Glide 3 s"), TRANS("Glide 5 s")}, 1);
    glide_.setSelectedId(1, dontSendNotification);
    recall_.onClick = [this] {
        if (scene_.getSelectedId() <= 0) return model_.report(TRANS("choose a scene to recall").toStdString());
        static const double seconds[] = {0.0, 1.0, 3.0, 5.0};
        model_.run(Json{{"cmd", "sceneRecall"}, {"name", scene_.getText().toStdString()},
                        {"glide", seconds[std::max(0, glide_.getSelectedItemIndex())]}});
    };
    save_.onClick = [this] {
        auto* w = new AlertWindow(TRANS("Save the mix as a scene"), TRANS("Faders, pans, mutes, sections and their settings."),
                                  MessageBoxIconType::NoIcon);
        w->addTextEditor("name", TRANS("Scene") + " " + String(scene_.getNumItems() + 1));
        w->addButton(TRANS("Save"), 1);
        w->addButton(TRANS("Cancel"), 0);
        w->enterModalState(true, ModalCallbackFunction::create([this, w](int ok) {
            if (ok) saveScene(w->getTextEditorContents("name").toStdString());
        }), true);
    };
    undo_.onClick = [this] { model_.undo(); };
    redo_.onClick = [this] { model_.redo(); };
    for (Component* c : std::initializer_list<Component*>{&undo_, &redo_, &scene_, &glide_, &save_, &recall_}) addAndMakeVisible(c);
    refreshScenes();
    rebuild();
    startTimerHz(30);
}

void MixerView::updateHistory() {
    const std::string u = model_.nextUndo(), r = model_.nextRedo();
    undo_.setEnabled(!u.empty());
    redo_.setEnabled(!r.empty());
    undo_.setTooltip(u.empty() ? String() : TRANS("Undo") + ": " + TRANS(String::fromUTF8(u.c_str())));
    redo_.setTooltip(r.empty() ? String() : TRANS("Redo") + ": " + TRANS(String::fromUTF8(r.c_str())));
}

std::vector<uint32_t> MixerView::stripOrder() const {
    std::vector<uint32_t> out;
    for (auto& s : strips_) out.push_back(s->id);
    return out;
}

int MixerView::indexAt(int x) const {
    const int left = 6;
    return std::clamp((x - left) / (kStripWidth + 2), 0, std::max(0, static_cast<int>(strips_.size()) - 1));
}

void MixerView::moveStrip(uint32_t node, int index) {
    std::vector<uint32_t> order = stripOrder();
    auto it = std::find(order.begin(), order.end(), node);
    if (it == order.end()) return;
    order.erase(it);
    index = std::clamp(index, 0, static_cast<int>(order.size()));
    order.insert(order.begin() + index, node);
    if (order != stripOrder()) model_.setOrder(order);
}

void MixerView::showStripMenu(uint32_t node) {
    const auto n = model_.node(node);
    if (!n) return;
    PopupMenu menu, colours;
    menu.addItem(1, TRANS("Rename..."));
    int item = 100;
    const std::string chosen = n->value("colour", std::string());
    colours.addItem(item++, TRANS("Its kind's colour"), true, chosen.empty());
    for (const auto& [name, hex] : colours::palette()) {
        colours.addColouredItem(item++, TRANS(name), Colour::fromString("ff" + String(hex + 1)), true, chosen == hex);
    }
    menu.addSubMenu(TRANS("Colour"), colours);
    const auto order = stripOrder();
    const auto at = static_cast<int>(std::find(order.begin(), order.end(), node) - order.begin());
    menu.addItem(2, TRANS("Move left"), at > 0);
    menu.addItem(3, TRANS("Move right"), at + 1 < static_cast<int>(order.size()));
    if ((*n)["kind"] == "output") menu.addItem(4, TRANS("Reset the loudness reading"));
    menu.showMenuAsync(PopupMenu::Options(), [this, node, at](int r) {
        if (r == 1) {
            const auto now = model_.node(node);
            auto* w = new AlertWindow(TRANS("Rename"), {}, MessageBoxIconType::NoIcon);
            w->addTextEditor("name", now ? str(*now, "name") : String());
            w->addButton(TRANS("Rename"), 1);
            w->addButton(TRANS("Cancel"), 0);
            w->enterModalState(true, ModalCallbackFunction::create([this, w, node](int ok) {
                const std::string name = w->getTextEditorContents("name").trim().toStdString();
                if (ok && !name.empty()) model_.rename(node, name);
            }), true);
        } else if (r == 2 || r == 3) {
            moveStrip(node, at + (r == 2 ? -1 : 1));
        } else if (r == 4) {
            model_.run(Json{{"cmd", "loudnessReset"}, {"node", node}});
        } else if (r == 100) {
            model_.setColour(node, "");
        } else if (r > 100 && r <= 100 + static_cast<int>(colours::palette().size())) {
            model_.setColour(node, colours::palette()[static_cast<size_t>(r - 101)].second);
        }
    });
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
    updateHistory();
    std::string shape;
    std::vector<Json> nodes;
    for (uint32_t id : model_.order())
        if (auto n = model_.node(id)) {
            nodes.push_back(*n);
            shape += (*n)["id"].dump() + (*n)["name"].dump() + n->value("colour", std::string()) + ";";
        }
    if (shape == shape_) {
        // Same strips: just the values (a control isn't moved under a drag).
        for (auto& s : strips_)
            if (auto n = model_.node(s->id)) {
                if (!s->fader.isMouseButtonDown()) s->fader.setValue(n->value("fader", 0.0), dontSendNotification);
                if (!s->pan.isMouseButtonDown()) s->pan.setValue(n->value("pan", 0.0), dontSendNotification);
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
        s->colour = colours::forNode(n);
        s->name.setText(str(n, "name"), dontSendNotification);
        s->name.setJustificationType(Justification::centred);
        s->name.setFont(Font(FontOptions(13.0f)));
        s->name.setMinimumHorizontalScale(0.6f);
        s->name.setInterceptsMouseClicks(false, false);
        s->fx.setColour(TextButton::buttonColourId, colours::raised.brighter(0.1f));
        const uint32_t pick = n["id"];
        s->fx.onClick = [this, pick] { openSections(pick); };
        s->onPick = [this, pick] { model_.select(pick); };
        s->onMenu = [this, pick] { showStripMenu(pick); };
        s->onDrag = [this, pick](int x) {
            // Shown where it would land: the strips it passes make way.
            const int to = indexAt(x);
            int slot = 0;
            for (auto& other : strips_) {
                if (other->id == pick) continue;
                if (slot == to) ++slot;
                other->setTopLeftPosition(6 + slot * (kStripWidth + 2), other->getY());
                ++slot;
            }
            if (auto* me = fxButton(pick)) me->getParentComponent()->setTopLeftPosition(6 + to * (kStripWidth + 2), me->getParentComponent()->getY());
        };
        s->onDrop = [this, pick](int x) {
            const int to = indexAt(x);
            resized();
            moveStrip(pick, to);
        };
        s->addAndMakeVisible(s->fx);
        s->pan.setRange(-1.0, 1.0, 0.01);
        s->pan.setValue(n.value("pan", 0.0), dontSendNotification);
        s->pan.setDoubleClickReturnValue(true, 0.0);
        s->pan.setRotaryParameters(MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
        s->pan.setEnabled(n.value("channels", 2) == 2);  // (balance: stereo only)
        s->pan.setTooltip(TRANS("Pan (balance). Double-click: centre."));
        s->pan.onValueChange = [this, pick, p = &s->pan] { model_.setPan(pick, static_cast<float>(p->getValue())); };
        s->addAndMakeVisible(s->pan);
        s->loudness.setJustificationType(Justification::centred);
        s->loudness.setFont(Font(FontOptions(11.0f)));
        s->loudness.setColour(Label::textColourId, colours::dim);
        s->loudness.setInterceptsMouseClicks(false, false);
        s->addAndMakeVisible(s->loudness);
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
    auto content = std::make_unique<StackView>(model_, node, editors_);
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
    // Buttons as wide as their words (they're longer in some languages).
    auto fit = [&](TextButton& b, int least) { return std::max(least, b.getBestWidthForHeight(bar.getHeight()) + 8); };
    undo_.setBounds(bar.removeFromLeft(fit(undo_, 70)));
    bar.removeFromLeft(4);
    redo_.setBounds(bar.removeFromLeft(fit(redo_, 70)));
    recall_.setBounds(bar.removeFromRight(fit(recall_, 80)));
    glide_.setBounds(bar.removeFromRight(110).reduced(4, 0));
    save_.setBounds(bar.removeFromRight(fit(save_, 150) + 8).reduced(4, 0));
    scene_.setBounds(bar.removeFromRight(200));
    b.removeFromTop(4);
    for (auto& s : strips_) s->setBounds(b.removeFromLeft(kStripWidth + 2).withTrimmedRight(2));
}

void MixerView::paint(Graphics& g) {
    g.fillAll(colours::background);
    if (strips_.empty()) {
        g.setColour(colours::dim);
        g.drawText(TRANS("No channels, buses or outputs yet: add them on the Routing page."), getLocalBounds(), Justification::centred);
    }
}

void MixerView::changeListenerCallback(ChangeBroadcaster*) { rebuild(); }

void MixerView::timerCallback() {
    // A scene gliding moves faders the model hasn't seen: read them again while it does.
    if (model_.controller().handle(Json{{"cmd", "scenes"}}).value("gliding", false)) model_.sync();
    updateMeters();
}

void MixerView::updateMeters() {
    const Json meters = model_.meters();
    for (auto& s : strips_) {
        const std::string key = std::to_string(s->id);
        s->meter.setLevel(meters.contains(key) ? meters[key].value("level", 0.0f) : 0.0f);
        // An output's loudness: short-term on the strip; momentary and integrated in its tooltip.
        if (meters.contains(key) && meters[key].contains("loudness")) {
            const Json& l = meters[key]["loudness"];
            auto text = [](float lufs) { return lufs <= -119.0f ? String("-inf") : String(lufs, 1); };
            const float s3 = l.value("shortTerm", -120.0f);
            s->loudness.setText(text(s3) + " LUFS", dontSendNotification);
            s->loudness.setColour(Label::textColourId, s3 > -9.0f ? colours::hot : s3 > -14.0f ? colours::warn : colours::dim);
            s->setTooltip(TRANS("Loudness") + ": M " + text(l.value("momentary", -120.0f)) + "  S " + text(s3) + "  I " +
                          text(l.value("integrated", -120.0f)) + " LUFS");
        }
    }
}

Slider* MixerView::fader(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->fader;
    return nullptr;
}
Slider* MixerView::pan(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->pan;
    return nullptr;
}
Label* MixerView::loudness(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->loudness;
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
    ToggleButton in{TRANS("In")};
    TextButton up{"^"}, down{"v"}, remove{"x"}, edit{TRANS("Edit")};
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

StackView::StackView(Model& model, uint32_t node, Editors* editors)
    : model_(model), fixed_(node), ownEditors_(editors ? nullptr : std::make_unique<Editors>(model)),
      editors_(editors ? editors : ownEditors_.get()) {
    model_.addChangeListener(this);
    title_.setFont(Font(FontOptions(18.0f, Font::bold)));
    addAndMakeVisible(title_);
    remove_.setButtonText(TRANS("Remove node"));
    add_.setTextWhenNothingSelected(TRANS("Add section..."));
    preset_.setTextWhenNothingSelected(TRANS("Preset..."));
    key_.setTextWhenNothingSelected(TRANS("Key: none"));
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

StackView::~StackView() { model_.removeChangeListener(this); }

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

    title_.setText(n ? str(*n, "name") + "  (" + TRANS(str(*n, "kind")) + ")" : TRANS("Select a strip"), dontSendNotification);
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
    key_.addItem(TRANS("Key: none"), 1);
    for (const Json& other : model_.graph()["nodes"])
        if (other["id"] != node && other["kind"] != "output") {
            key_.addItem(TRANS("Key:") + " " + str(other, "name"), static_cast<int>(keyIds_.size()) + 2);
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
        slot->title.setText(TRANS(str(s, "name")), dontSendNotification);
        slot->title.setFont(Font(FontOptions(15.0f, Font::bold)));
        slot->in.setToggleState(!s["bypassed"].get<bool>(), dontSendNotification);
        const uint32_t index = slot->index;
        slot->in.onClick = [this, index, b = &slot->in] { model_.setBypassed(target(), index, !b->getToggleState()); };
        slot->up.onClick = [this, index] { model_.moveSection(target(), index, -1); };
        slot->down.onClick = [this, index] { model_.moveSection(target(), index, +1); };
        slot->remove.onClick = [this, index] { model_.removeSection(target(), index); };
        slot->hasEditor = s.value("editor", false);
        if (slot->hasEditor) {
            slot->edit.onClick = [this, index, name = str(s, "name")] {
                const auto n = model_.node(target());
                editors_->open(target(), index, (n ? str(*n, "name") + ": " : String()) + name);
            };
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
            c.label->setText(TRANS(str(p, "name")), dontSendNotification);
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
                for (const Json& label : p["choices"]) c.choice->addItem(TRANS(String::fromUTF8(label.get<std::string>().c_str())), item++);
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
            for (const Json& p : js["params"]) {
                if (p["id"] != c.param) continue;
                const float v = p["value"].get<float>();
                // Changed elsewhere (undo, MIDI, OSC, a scene): followed, unless it's in hand.
                if (c.reading)
                    c.reading->setText(p.contains("text") ? TRANS(str(p, "text")) : String(v, 1) + " " + str(p, "unit"), dontSendNotification);
                if (c.slider && !c.slider->isMouseButtonDown() && std::fabs(c.slider->getValue() - v) > 1.0e-4)
                    c.slider->setValue(v, dontSendNotification);
                if (c.toggle) c.toggle->setToggleState(v >= 0.5f, dontSendNotification);
                if (c.choice && !c.choice->isPopupActive()) c.choice->setSelectedItemIndex(static_cast<int>(std::lround(v - c.min)), dontSendNotification);
            }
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
    const String titles[] = {TRANS("SOURCES"), TRANS("CHANNELS"), TRANS("BUSES"), TRANS("OUTPUTS")};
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
        g.setColour(colours::forNode(n));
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
        g.drawText(TRANS("Add a source, a channel and an output, then click one block and another to connect them."), area,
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
    menu.addItem(1, TRANS("Remove"));
    if (armed_ && armed_ != node) menu.addItem(2, TRANS("Key this from the highlighted block"));
    if (model_.keyOf(node)) menu.addItem(3, TRANS("Clear its key"));
    menu.showMenuAsync(PopupMenu::Options(), [this, node](int r) {
        if (r == 1) model_.removeNode(node);
        if (r == 2) model_.setKey(armed_, node);
        if (r == 3) model_.clearKey(node);
    });
}

void RoutingView::showAddMenu(const std::string& kind) {
    PopupMenu menu;
    struct Choice {
        String label;       // what the menu says
        std::string name;   // the new node's name
        std::string device;
        uint32_t channels = 2;
    };
    std::vector<Choice> choices;
    auto device = [](const Json& d) { return d["name"].get<std::string>(); };
    if (kind == "source") {
        choices.push_back({TRANS("Microphone"), TRANS("Microphone").toStdString(), "default"});
        choices.push_back({TRANS("Pads"), TRANS("Pads").toStdString(), "pads"});
        choices.push_back({TRANS("Tape"), TRANS("Tape").toStdString(), "tape"});
        for (const Json& d : model_.devices())
            if (d.value("present", false)) {
                if (d["flow"] == "recording") choices.push_back({String::fromUTF8(device(d).c_str()), device(d), d["id"]});
                else {
                    const String what = TRANS("What %1 plays").replace("%1", String::fromUTF8(device(d).c_str()));
                    choices.push_back({what, what.toStdString(), "loopback:" + d["id"].get<std::string>()});
                }
            }
        choices.push_back({TRANS("An app..."), "", "app:"});
    } else if (kind == "output") {
        choices.push_back({TRANS("Master (this device)"), TRANS("Master").toStdString(), "master"});
        for (const Json& d : model_.devices())
            if (d.value("present", false) && d["flow"] == "playback") choices.push_back({String::fromUTF8(device(d).c_str()), device(d), d["id"]});
    } else {
        const String n = (kind == "channel" ? TRANS("Channel %1") : TRANS("Bus %1")).replace("%1", String(static_cast<int>(model_.nodes(kind).size()) + 1));
        choices.push_back({kind == "channel" ? TRANS("Stereo channel") : TRANS("Stereo bus"), n.toStdString(), "", 2});
        choices.push_back({kind == "channel" ? TRANS("Mono channel") : TRANS("Mono bus"), n.toStdString(), "", 1});
    }
    for (size_t i = 0; i < choices.size(); ++i) menu.addItem(static_cast<int>(i) + 1, choices[i].label);
    menu.showMenuAsync(PopupMenu::Options(), [this, kind, choices](int r) {
        if (r <= 0) return;
        const Choice& c = choices[static_cast<size_t>(r - 1)];
        const std::string& device = c.device;
        if (device == "app:") {
            auto* w = new AlertWindow(TRANS("Capture an app"), TRANS("The app's program name (as in Task Manager), e.g. Spotify.exe"), MessageBoxIconType::NoIcon);
            w->addTextEditor("exe", "Spotify.exe");
            w->addButton(TRANS("Add"), 1);
            w->addButton(TRANS("Cancel"), 0);
            w->enterModalState(true, ModalCallbackFunction::create([this, w](int ok) {
                const std::string exe = w->getTextEditorContents("exe").toStdString();
                if (ok && !exe.empty()) model_.addNode("source", exe, 2, "app:" + exe);
            }), true);
            return;
        }
        model_.addNode(kind, c.name, c.channels, device);
    });
}

// ---------------------------------------------------------------- DevicesView

namespace {
String formatText(const Json& f) {
    return String(f.value("rate", 0)) + " Hz, " + String(f.value("bits", 0)) + "-bit" + (f.value("float", false) ? " float" : "") +
           (f.value("channels", 0) == 2 ? String() : ", " + String(f.value("channels", 0)) + " ch");
}
}  // namespace

struct DevicesView::Row : Component {
    std::string id;
    bool enabled = true, present = true;
    Label name, flow;
    Slider volume{Slider::LinearHorizontal, Slider::TextBoxRight};
    ToggleButton muted, on;
    TextButton makeDefault;
    ComboBox format;
    Json formats = Json::array();
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        on.setBounds(b.removeFromRight(56));
        if (!enabled || !present) {
            flow.setBounds(b.removeFromLeft(90));
            name.setBounds(b);
            return;
        }
        makeDefault.setBounds(b.removeFromRight(110));
        format.setBounds(b.removeFromRight(190).reduced(4, 0));
        muted.setBounds(b.removeFromRight(70));
        flow.setBounds(b.removeFromLeft(90));
        name.setBounds(b.removeFromLeft(b.getWidth() / 2));
        volume.setBounds(b);
    }
};

DevicesView::DevicesView(Model& model) : model_(model) {
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);
    model_.addChangeListener(this);
    refresh();
    startTimer(2000);
}

DevicesView::~DevicesView() { model_.removeChangeListener(this); }

void DevicesView::changeListenerCallback(ChangeBroadcaster*) {
    // Windows said its devices changed: read them again now rather than at the next tick.
    if (model_.deviceChanges() == seenChanges_) return;
    seenChanges_ = model_.deviceChanges();
    refresh();
}

void DevicesView::refresh() {
    const Json list = model_.devices();
    std::string shape;
    for (const Json& d : list)
        shape += d["id"].get<std::string>() + (d.value("present", false) ? "+" : "-") + (d.value("enabled", true) ? "1" : "0") +
                 (d.contains("format") ? d["format"].dump() : "") + ";";
    if (shape != shape_) {
        shape_ = shape;
        rows_.clear();
        // Playback first, then recording; switched-off devices last in each.
        std::vector<Json> sorted(list.begin(), list.end());
        std::stable_sort(sorted.begin(), sorted.end(), [](const Json& a, const Json& b) {
            const auto rank = [](const Json& d) { return (d["flow"] == "playback" ? 0 : 2) + (d.value("present", false) ? 0 : 1); };
            return rank(a) < rank(b);
        });
        for (const Json& d : sorted) {
            auto r = std::make_unique<Row>();
            r->id = d["id"];
            r->enabled = d.value("enabled", true);
            r->present = d.value("present", false);
            r->name.setText(str(d, "name") + (r->enabled && !r->present ? "  (" + TRANS("unplugged") + ")" : String()), dontSendNotification);
            r->name.setColour(Label::textColourId, r->present ? colours::text : colours::dim);
            r->flow.setText(TRANS(str(d, "flow")), dontSendNotification);
            r->flow.setColour(Label::textColourId, colours::dim);
            const std::string id = r->id;
            r->on.setButtonText(TRANS("On"));
            r->on.setToggleState(r->enabled, dontSendNotification);
            r->on.setTooltip(TRANS("Switch the device on or off in Windows (as Sound settings does)."));
            r->on.onClick = [this, id, b = &r->on] { model_.run(Json{{"cmd", "setEnabled"}, {"device", id}, {"enabled", b->getToggleState()}}); refresh(); };
            for (Component* c : std::initializer_list<Component*>{&r->name, &r->flow, &r->on}) r->addAndMakeVisible(c);
            if (r->enabled && r->present) {
                r->volume.setRange(0.0, 100.0, 1.0);
                r->volume.setTextValueSuffix(" %");
                r->volume.onDragEnd = [this, id, v = &r->volume] {
                    model_.run(Json{{"cmd", "setVolume"}, {"device", id}, {"value", v->getValue() / 100.0}});
                };
                r->muted.setButtonText(TRANS("Mute"));
                r->muted.onClick = [this, id, m = &r->muted] { model_.run(Json{{"cmd", "setMuted"}, {"device", id}, {"muted", m->getToggleState()}}); };
                r->makeDefault.onClick = [this, id] {
                    for (const char* role : {"console", "multimedia", "communications"})
                        model_.run(Json{{"cmd", "setDefault"}, {"device", id}, {"role", role}});
                };
                // Its formats (what it takes): asked once, when the row is made.
                r->formats = model_.controller().handle(Json{{"cmd", "deviceFormats"}, {"device", id}}).value("formats", Json::array());
                int item = 1;
                for (const Json& f : r->formats) r->format.addItem(formatText(f), item++);
                if (d.contains("format"))
                    for (size_t i = 0; i < r->formats.size(); ++i)
                        if (r->formats[i] == d["format"]) r->format.setSelectedItemIndex(static_cast<int>(i), dontSendNotification);
                r->format.setTextWhenNothingSelected(d.contains("format") ? formatText(d["format"]) : TRANS("Format..."));
                r->format.setTooltip(TRANS("The device's format (Windows' Default Format): what it runs at, shared and exclusive."));
                r->format.onChange = [this, id, row = r.get()] {
                    const int i = row->format.getSelectedItemIndex();
                    if (i < 0 || static_cast<size_t>(i) >= row->formats.size()) return;
                    model_.run(Json{{"cmd", "setFormat"}, {"device", id}, {"format", row->formats[static_cast<size_t>(i)]}});
                };
                for (Component* c : std::initializer_list<Component*>{&r->volume, &r->muted, &r->makeDefault, &r->format}) r->addAndMakeVisible(c);
            }
            content_.addAndMakeVisible(*r);
            rows_.push_back(std::move(r));
        }
        resized();
    }
    for (auto& r : rows_)
        for (const Json& d : list)
            if (d["id"] == r->id && r->enabled && r->present) {
                if (!r->volume.isMouseButtonDown() && d.contains("volume")) r->volume.setValue(d["volume"].get<double>() * 100.0, dontSendNotification);
                if (d.contains("muted")) r->muted.setToggleState(d["muted"].get<bool>(), dontSendNotification);
                const bool isDefault = d.contains("default") && d["default"].value("console", false);
                r->makeDefault.setEnabled(!isDefault);
                r->makeDefault.setButtonText(isDefault ? TRANS("Default") : TRANS("Make default"));
            }
}

void DevicesView::resized() {
    viewport_.setBounds(getLocalBounds().reduced(8));
    const int width = viewport_.getMaximumVisibleWidth();
    int y = 0;
    for (auto& r : rows_) {
        r->setBounds(0, y, width, 34);
        y += 34;
    }
    content_.setSize(width, std::max(1, y));
}

void DevicesView::paint(Graphics& g) {
    g.fillAll(colours::background);
    if (rows_.empty()) {
        g.setColour(colours::dim);
        g.drawText(TRANS("No devices (device control isn't available here)."), getLocalBounds(), Justification::centred);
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
    status_.setText(TRANS("Plugins are scanned in a separate process, so one that crashes can't take Faider with it. "
                          "Double-click a plugin to add it to the sections."), dontSendNotification);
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
    status_.setText(TRANS("Scanning..."), dontSendNotification);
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
    TextButton remove{TRANS("Remove")};
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        remove.setBounds(b.removeFromRight(90));
        text.setBounds(b);
    }
};

MidiView::MidiView(Model& model) : model_(model) {
    action_.addItemList({TRANS("Fader"), TRANS("Pan"), TRANS("Mute"), TRANS("Section in/out"), TRANS("Parameter")}, 1);
    action_.setSelectedId(1, dontSendNotification);
    node_.setTextWhenNothingSelected(TRANS("Strip..."));
    slot_.setTextWhenNothingSelected(TRANS("Section..."));
    param_.setTextWhenNothingSelected(TRANS("Parameter..."));
    node_.onChange = [this] { fillSlots(); };
    action_.onChange = [this] { fillSlots(); };
    slot_.onChange = [this] { fillSlots(); };
    learn_.onClick = [this] {
        const int n = node_.getSelectedItemIndex();
        if (n < 0) return model_.report(TRANS("choose a strip to learn for").toStdString());
        static const char* actions[] = {"fader", "pan", "mute", "bypass", "param"};
        Json target = {{"action", actions[std::max(0, action_.getSelectedItemIndex())]}, {"node", nodeIds_[static_cast<size_t>(n)]}};
        if (action_.getSelectedItemIndex() >= 3) target["slot"] = std::max(0, slot_.getSelectedItemIndex());
        if (action_.getSelectedItemIndex() == 4) {
            if (param_.getSelectedItemIndex() < 0) return model_.report(TRANS("choose a parameter to learn for").toStdString());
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
    const bool needsSlot = action_.getSelectedItemIndex() >= 3, needsParam = action_.getSelectedItemIndex() == 4;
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
    learn_.setButtonText(learning ? TRANS("Waiting for a control...") : TRANS("Learn"));
    status_.setText(devices.empty() ? TRANS("No MIDI inputs found.")
                                    : TRANS("Inputs:") + " " + String::fromUTF8(devices.dump().c_str()).removeCharacters("[]\""),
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
        String target = TRANS(str(t, "action")) + ": ";
        if (auto n = model_.node(t["node"])) target += str(*n, "name");
        if (t.contains("slot")) target += ", " + TRANS("section %1").replace("%1", String(t["slot"].get<int>() + 1));
        if (t.contains("param")) target += ", " + TRANS("parameter %1").replace("%1", String(t["param"].get<int>()));
        const String source = (s["kind"] == "note" ? TRANS("Note") : String("CC")) + " " + String(s["number"].get<int>()) +
                              (s["channel"].get<int>() ? ", " + TRANS("channel %1").replace("%1", String(s["channel"].get<int>())) : String()) +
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
    node_.setTextWhenNothingSelected(TRANS("Add a Pads source on the Routing page"));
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
                menu.addItem(1, TRANS("Load a file..."));
                menu.addItem(2, TRANS("Stop"));
                menu.showMenuAsync(PopupMenu::Options(), [this, pad](int r) {
                    if (r == 2) model_.run(Json{{"cmd", "padStop"}, {"node", node()}, {"pad", pad}});
                    if (r != 1) return;
                    chooser_ = std::make_unique<FileChooser>(TRANS("A sound for pad %1").replace("%1", String(pad + 1)), File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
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
    node_.setTextWhenNothingSelected(TRANS("Add a Tape source on the Routing page"));
    node_.onChange = [this] { refresh(); };
    auto send = [this](const char* cmd) { model_.run(Json{{"cmd", cmd}, {"node", node()}}); refresh(); };
    play_.onClick = [send] { send("tapePlay"); };
    pause_.onClick = [send] { send("tapePause"); };
    next_.onClick = [send] { send("tapeNext"); };
    clear_.onClick = [send] { send("tapeClear"); };
    add_.onClick = [this] {
        chooser_ = std::make_unique<FileChooser>(TRANS("Add to the tape"), File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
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
    position_.setText((t.value("playing", false) ? TRANS("Playing") : TRANS("Stopped")) + "  " + String(static_cast<int>(pos) / 60) + ":" +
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

// ---------------------------------------------------------------- SettingsView

SettingsView::SettingsView() {
    languageLabel_.setText(TRANS("Language"), dontSendNotification);
    note_.setColour(Label::textColourId, colours::dim);
    const String now = language::chosen();
    int item = 1;
    for (const auto& e : language::all()) {
        language_.addItem(String::fromUTF8(e.name), item);
        if (now == e.code) language_.setSelectedId(item, dontSendNotification);
        ++item;
    }
    language_.onChange = [this] {
        const int i = language_.getSelectedItemIndex();
        if (i < 0) return;
        language::choose(language::all()[static_cast<size_t>(i)].code);
        note_.setText(TRANS("The new language is used from Faider's next start."), dontSendNotification);
    };
    for (Component* c : std::initializer_list<Component*>{&languageLabel_, &language_, &note_}) addAndMakeVisible(c);
}

void SettingsView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto row = b.removeFromTop(30);
    languageLabel_.setBounds(row.removeFromLeft(140));
    language_.setBounds(row.removeFromLeft(240));
    note_.setBounds(b.removeFromTop(30));
}

void SettingsView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- MainComponent

MainComponent::MainComponent(Model& model, std::string scanTool, std::string info)
    : model_(model), info_(std::move(info)), editors_(model), mixer_(model, &editors_), routing_(model), devices_(model),
      plugins_(model, std::move(scanTool)), midi_(model), pads_(model), tape_(model) {
    mixerPage_.addAndMakeVisible(mixer_);
    mixerPage_.layout = [this] { mixer_.setBounds(mixerPage_.getLocalBounds()); };
    tabs_.addTab(TRANS("Mixer"), colours::background, &mixerPage_, false);
    tabs_.addTab(TRANS("Routing"), colours::background, &routing_, false);
    tabs_.addTab(TRANS("Devices"), colours::background, &devices_, false);
    tabs_.addTab(TRANS("Plugins"), colours::background, &plugins_, false);
    tabs_.addTab(TRANS("MIDI"), colours::background, &midi_, false);
    tabs_.addTab(TRANS("Pads"), colours::background, &pads_, false);
    tabs_.addTab(TRANS("Tape"), colours::background, &tape_, false);
    tabs_.addTab(TRANS("Settings"), colours::background, &settings_, false);
    setWantsKeyboardFocus(true);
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

bool MainComponent::keyPressed(const KeyPress& key) {
    const auto mods = key.getModifiers();
    if (!mods.isCommandDown()) return false;
    const int code = key.getKeyCode();
    if ((code == 'Z' || code == 'z') && !mods.isShiftDown()) {
        model_.undo();
        return true;
    }
    if (code == 'Y' || code == 'y' || ((code == 'Z' || code == 'z') && mods.isShiftDown())) {
        model_.redo();
        return true;
    }
    return false;
}

}  // namespace faider::ui
