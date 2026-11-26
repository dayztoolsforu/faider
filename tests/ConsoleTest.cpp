// The console UI, headless: its components are built and driven offscreen (never shown, so no
// window opens or takes focus), on an engine with no devices. Each view is rendered to an image to
// check it draws.

#include "Check.h"

#include "../ui/src/Language.h"
#include "../ui/src/Model.h"
#include "../ui/src/Views.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

using namespace faider;
using namespace juce;

namespace {

// How much of an image isn't the background: drawing happened.
float drawn(const Image& image) {
    int differing = 0, total = 0;
    const Colour bg = ui::colours::background;
    for (int y = 0; y < image.getHeight(); y += 4)
        for (int x = 0; x < image.getWidth(); x += 4, ++total)
            if (image.getPixelAt(x, y).getARGB() != bg.getARGB()) ++differing;
    return total ? static_cast<float>(differing) / static_cast<float>(total) : 0.0f;
}

uint32_t idOf(ui::Model& m, const char* kind, size_t i = 0) { return m.nodes(kind).at(i)["id"].get<uint32_t>(); }

void console() {
    engine::Engine engine(48000.0, 256);
    control::Controller controller(engine);
    hosts::Catalog catalog;
    ui::Model model(controller, &catalog);
    ui::MainComponent main(model, "faider-scan.exe", "test");
    main.setSize(1280, 760);
    CHECK(!main.isOnDesktop());

    // Nothing yet: each page still draws (its hint).
    CHECK(drawn(main.routing().createComponentSnapshot(main.routing().getLocalBounds())) > 0.001f);

    // Building a chain through the model, then wiring it on the Routing page by clicks.
    CHECK(model.addNode("source", "Mic", 1, "default").empty());
    CHECK(model.addNode("channel", "Voice", 2).empty());
    CHECK(model.addNode("output", "Speakers", 2, "master").empty());
    model.dispatchPendingMessages();
    const uint32_t mic = idOf(model, "source"), voice = idOf(model, "channel"), speakers = idOf(model, "output");
    main.routing().setSize(1000, 600);
    CHECK(!main.routing().blockBounds(voice).isEmpty());
    CHECK(main.routing().click(mic).empty() && main.routing().armed() == mic);
    CHECK(main.routing().click(voice).empty());
    CHECK(model.connected(mic, voice));
    main.routing().click(voice);
    main.routing().click(speakers);
    CHECK(model.connected(voice, speakers));
    // Not allowed: a source straight to an output. Refused, said why, nothing changed.
    main.routing().click(mic);
    main.routing().click(speakers);
    CHECK(main.routing().armed() == 0);
    const std::string refused = model.lastError();
    std::printf("routing refusal: %s\n", refused.c_str());
    CHECK(!refused.empty());
    CHECK(!model.connected(mic, speakers));
    // Clicking the same pair again disconnects.
    main.routing().click(voice);
    CHECK(main.routing().click(speakers).empty());
    CHECK(!model.connected(voice, speakers));
    main.routing().click(voice);
    main.routing().click(speakers);
    CHECK(drawn(main.routing().createComponentSnapshot(main.routing().getLocalBounds())) > 0.01f);

    // The mixer: a strip per channel and output; the fader and mute reach the engine.
    model.dispatchPendingMessages();
    main.mixer().setSize(600, 500);
    main.mixer().rebuild();
    CHECK(main.mixer().fader(voice) && main.mixer().fader(speakers) && !main.mixer().fader(mic));
    main.mixer().fader(voice)->setValue(-6.0, sendNotificationSync);
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 6.0f) < 0.05f);
    auto* mute = main.mixer().mute(speakers);
    mute->setToggleState(true, dontSendNotification);
    mute->onClick();
    CHECK(engine.muted(graph::NodeId{speakers}));
    CHECK(drawn(main.mixer().createComponentSnapshot(main.mixer().getLocalBounds())) > 0.05f);

    // Scenes from the mixer's bar: save, change, recall.
    main.mixer().saveScene("Show");
    CHECK(main.mixer().sceneBox().getNumItems() == 1 && main.mixer().sceneBox().getText() == "Show");
    main.mixer().fader(voice)->setValue(-30.0, sendNotificationSync);
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 30.0f) < 0.05f);
    main.mixer().recallButton().onClick();
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 6.0f) < 0.05f);

    // Pan on the strip; undo from the mixer's bar puts it back; redo again.
    model.dispatchPendingMessages();
    CHECK(main.mixer().pan(voice) != nullptr && main.mixer().pan(voice)->isEnabled());
    main.mixer().pan(voice)->setValue(-0.5, sendNotificationSync);
    CHECK(engine.pan(graph::NodeId{voice}) == -0.5f);
    model.dispatchPendingMessages();
    CHECK(main.mixer().undoButton().isEnabled());
    main.mixer().undoButton().onClick();
    CHECK(engine.pan(graph::NodeId{voice}) == 0.0f);
    model.dispatchPendingMessages();
    CHECK(main.mixer().pan(voice)->getValue() == 0.0);  // (the knob follows)
    CHECK(main.mixer().redoButton().isEnabled());
    main.mixer().redoButton().onClick();
    CHECK(engine.pan(graph::NodeId{voice}) == -0.5f);
    // Ctrl+Z on the window does the same.
    main.keyPressed(KeyPress('z', ModifierKeys::ctrlModifier, 0));
    CHECK(engine.pan(graph::NodeId{voice}) == 0.0f);

    // An output's loudness under its fader.
    engine.process(256);
    main.mixer().updateMeters();
    CHECK(main.mixer().loudness(speakers) && main.mixer().loudness(speakers)->getText().endsWith("LUFS"));
    CHECK(main.mixer().loudness(voice) && main.mixer().loudness(voice)->getText().isEmpty());

    // The strips: moved (as a drag drops it), coloured, renamed.
    CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({voice, speakers}));
    main.mixer().moveStrip(speakers, 0);
    model.dispatchPendingMessages();
    CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({speakers, voice}));
    CHECK(model.setColour(voice, "#3bb7b0").empty());
    CHECK(model.rename(voice, "Host").empty());
    model.dispatchPendingMessages();
    CHECK(model.node(voice)->value("name", "") == "Host");
    CHECK(ui::colours::forNode(*model.node(voice)) == Colour(0xff3bb7b0));
    main.mixer().undoButton().onClick();  // the rename
    main.mixer().undoButton().onClick();  // the colour
    main.mixer().undoButton().onClick();  // the order
    model.dispatchPendingMessages();
    CHECK(model.node(voice)->value("name", "") == "Voice" && !model.node(voice)->contains("colour"));
    CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({voice, speakers}));
    CHECK(main.editors().count() == 0);

    // The strip's features: FX opens its sections in a popout (caught here, so nothing opens).
    std::unique_ptr<Component> popout;
    main.mixer().showPopout = [&](std::unique_ptr<Component> c, Rectangle<int>) { popout = std::move(c); };
    CHECK(main.mixer().fxButton(voice) != nullptr && main.mixer().fxButton(voice)->getButtonText() == "FX");
    main.mixer().fxButton(voice)->onClick();
    auto* sections = dynamic_cast<ui::StackView*>(popout.get());
    CHECK(sections != nullptr && model.selected() == voice);
    if (!sections) return;
    CHECK(sections->target() == voice);
    model.select(speakers);  // the popout stays on its strip whatever's selected
    CHECK(sections->target() == voice);

    // Its sections: add one, apply a preset, turn a knob, switch a section out.
    model.dispatchPendingMessages();
    sections->rebuild();
    CHECK(sections->addBox().getNumItems() == 16);
    sections->addBox().setSelectedItemIndex(5, sendNotificationSync);  // dev.faider.gate (the 6th built-in)
    model.dispatchPendingMessages();
    CHECK(engine.stack(graph::NodeId{voice})->size() == 1);
    CHECK(std::string(engine.stack(graph::NodeId{voice})->at(0).id()) == "dev.faider.gate");
    sections->presetBox().setSelectedId(1, sendNotificationSync);  // BROADCAST
    model.dispatchPendingMessages();
    sections->rebuild();
    CHECK(engine.stack(graph::NodeId{voice})->size() == 10);
    CHECK(sections->slotCount() == 10);
    model.sync();
    model.dispatchPendingMessages();
    CHECK(main.mixer().fxButton(voice)->getButtonText() == "FX 7/10");  // BROADCAST: drive, noise, auto-level out
    auto* threshold = sections->paramSlider(5, 0);  // the compressor's threshold
    CHECK(threshold != nullptr);
    if (threshold) {
        threshold->setValue(-30.0, sendNotificationSync);
        engine.process(256);
        CHECK(std::fabs(engine.stack(graph::NodeId{voice})->at(5).param(0) + 30.0f) < 0.01f);
    }
    // A choice is a drop-down with the modifier's own names: noise reduction's type.
    auto* type = sections->paramChoice(3, 1);
    CHECK(type && type->getNumItems() == 2 && type->getItemText(1) == "Spectral");
    if (type) {
        type->setSelectedItemIndex(1, sendNotificationSync);
        engine.process(256);
        CHECK(engine.stack(graph::NodeId{voice})->at(3).param(1) == 1.0f);
    }
    CHECK(sections->editButton(5) == nullptr);  // (Faider's own sections have no separate editor)
    auto* in = sections->bypassButton(5);
    CHECK(in && in->getToggleState());
    if (in) {
        in->setToggleState(false, dontSendNotification);
        in->onClick();
        engine.process(256);
        CHECK(engine.stack(graph::NodeId{voice})->at(5).bypassed.load());
    }
    CHECK(model.moveSection(voice, 5, -1).empty());
    CHECK(std::string(engine.stack(graph::NodeId{voice})->at(4).id()) == "dev.faider.compressor");
    CHECK(model.removeSection(voice, 0).empty());
    CHECK(engine.stack(graph::NodeId{voice})->size() == 9);
    CHECK(drawn(sections->createComponentSnapshot(sections->getLocalBounds())) > 0.05f);

    // Pictures of the pages, for a person to look at (FAIDER_SNAPSHOTS=<folder>).
    if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
        main.resized();
        auto save = [&](Component& c, const char* name) {
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile(name));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(c.createComponentSnapshot(c.getLocalBounds()), out);
        };
        engine.process(256);
        main.tabs().setCurrentTabIndex(0);
        main.setSize(1279, 760);  // (every page laid out again at the window's size)
        main.setSize(1280, 760);
        model.setPan(voice, -0.4f);
        model.dispatchPendingMessages();
        main.mixer().updateMeters();
        save(main, "mixer.png");
        main.tabs().setCurrentTabIndex(1);
        main.resized();
        save(main, "routing.png");
        save(*sections, "sections.png");
        main.tabs().setCurrentTabIndex(0);
    }

    // MIDI: learning a fader mapping from the page, then a control moving it.
    main.midi().setSize(900, 400);
    main.midi().refresh();
    CHECK(main.midi().nodeBox().getNumItems() == 2);  // the voice and the speakers
    main.midi().nodeBox().setSelectedItemIndex(0, sendNotificationSync);
    main.midi().learnButton().onClick();
    CHECK(controller.learning());
    controller.midi(control::MidiMessage{"Pad", 0xB0, 1, 100});
    CHECK(!controller.learning());
    controller.midi(control::MidiMessage{"Pad", 0xB0, 1, 127});
    CHECK(engine.fader(graph::NodeId{voice}) == 12.0f);
    main.midi().refresh();
    CHECK(main.midi().rows() == 1);

    // Pads and tape pages: a pads source and a tape source appear in their pages.
    CHECK(model.addNode("source", "Pads", 2, "pads").empty());
    CHECK(model.addNode("source", "Tape", 2, "tape").empty());
    model.dispatchPendingMessages();
    main.pads().setSize(800, 600);
    main.pads().refresh();
    CHECK(main.pads().nodeBox().getNumItems() == 1);
    main.pads().pad(0).onClick();  // empty: refused, said why
    CHECK(model.lastError().find("empty") != std::string::npos);
    main.pads().setBank(2);
    CHECK(main.pads().pad(0).getButtonText().startsWith("33"));
    CHECK(drawn(main.pads().createComponentSnapshot(main.pads().getLocalBounds())) > 0.05f);
    main.tape().setSize(800, 600);
    main.tape().refresh();
    CHECK(main.tape().nodeBox().getNumItems() == 1 && main.tape().items() == 0);
    main.tape().playButton().onClick();
    CHECK(model.lastError().empty());

    // Keys: the voice keyed from the mic.
    CHECK(model.setKey(mic, voice).empty() && model.keyOf(voice) == mic);
    CHECK(model.clearKey(voice).empty() && !model.keyOf(voice));

    // The whole window draws; the device page says device control isn't here.
    main.resized();
    CHECK(drawn(main.createComponentSnapshot(main.getLocalBounds())) > 0.05f);
    CHECK(main.devices().rows() == 0);
    main.devices().setSize(800, 400);
    CHECK(drawn(main.devices().createComponentSnapshot(main.devices().getLocalBounds())) > 0.001f);

    // In another language: the interface is built in it (each language's table is checked whole by
    // TranslationTest).
    {
        ui::language::apply("de");
        ui::MainComponent german(model, "faider-scan.exe", "test");
        german.setSize(1280, 760);
        CHECK(german.tabs().getTabNames()[2] == String::fromUTF8("Ger\xc3\xa4te"));
        CHECK(german.mixer().undoButton().getButtonText() == String::fromUTF8("R\xc3\xbc" "ckg\xc3\xa4ngig"));
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile("mixer-de.png"));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(german.createComponentSnapshot(german.getLocalBounds()), out);
        }
        ui::language::apply("en");
    }
    CHECK(TRANS("Undo") == "Undo");

    // Removing the selected node clears the selection.
    model.select(voice);
    CHECK(model.removeNode(voice).empty());
    CHECK(model.selected() == 0);
    CHECK(!model.node(voice));
}

}  // namespace

int main() {
    ScopedJuceInitialiser_GUI juce;
    ui::Look look;
    LookAndFeel::setDefaultLookAndFeel(&look);
    console();
    LookAndFeel::setDefaultLookAndFeel(nullptr);
    return finish("ConsoleTest");
}
