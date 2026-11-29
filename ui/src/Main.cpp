// Faider Console: the engine on this machine's devices, with the console window, and the same
// control protocol (ws://127.0.0.1:7290, OSC on 7291) and session file as the faider program.

#include "Language.h"
#include "Model.h"
#include "Views.h"

#include "faider/Version.h"
#include "faider/control/Osc.h"
#include "faider/control/Plugins.h"
#include "faider/control/WebSocket.h"
#include "faider/windows/AppCapture.h"
#include "faider/windows/Binder.h"
#include "faider/windows/MediaFile.h"
#include "faider/windows/MidiInputs.h"
#include "faider/windows/WindowsDevices.h"
#include "faider/hosts/Extensions.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <fstream>
#include <sstream>

namespace {

using namespace faider;
using namespace juce;

File sessionFile() {
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("session.json");
}

// The plugins Faider knows, kept between runs.
File pluginsFile() {
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("plugins.json");
}

class ConsoleApp : public JUCEApplication, private Timer {
public:
    const String getApplicationName() override { return "Faider Console"; }
    const String getApplicationVersion() override { return FAIDER_VERSION; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise(const String&) override {
        ui::language::apply(ui::language::chosen());  // (before any text is made)
        LookAndFeel::setDefaultLookAndFeel(&look_);
        std::string error, info;
        if (host_.start("", error)) {
            info = TRANS("On the default playback device, %1 Hz").replace("%1", String(static_cast<int>(host_.engine().sampleRate()))).toStdString();
        } else if (host_.startBuiltIn(48000.0, 480, error)) {
            info = TRANS("No playback device: on the built-in clock (%1)").replace("%1", String(error)).toStdString();
        } else {
            AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon, "Faider", TRANS("The audio couldn't start: %1").replace("%1", String(error)));
            quit();
            return;
        }
        devices_ = std::make_unique<devices::DeviceControl>(backend_);
        const String scanTool = File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("faider-scan.exe").getFullPathName();
        const size_t extensions = extensions_.loadFolder(hosts::Extensions::folder(), scanTool.toStdString());
        if (extensions) info += "  |  " + std::to_string(extensions) + " extensions";
        controller_ = std::make_unique<control::Controller>(host_.engine(), devices_.get(), &catalog_, &extensions_);
        controller_->setAudioOpener(windows::openAudioFile);
        controller_->setAppLister([] {
            control::Json list = control::Json::array();
            for (const auto& a : windows::listAudioApps()) list.push_back({{"exe", a.exe}, {"name", a.name}, {"pid", a.processId}});
            return list;
        });
        binder_ = std::make_unique<windows::Binder>(host_);
        controller_->onGraphChanged = [this] { binder_->sync(); };

        // The plugins found before (any whose file has gone left out), then the last session.
        const size_t gone = control::loadPlugins(catalog_, pluginsFile().getFullPathName().toStdString());
        if (gone) info += "  |  " + TRANS("%1 plugins that had gone were taken off the list.").replace("%1", String(static_cast<int>(gone))).toStdString();
        const File session = sessionFile();
        if (session.existsAsFile()) {
            auto json = control::Json::parse(session.loadFileAsString().toStdString(), nullptr, false);
            const std::string why = json.is_discarded() ? "not JSON" : controller_->loadSession(json);
            if (!why.empty()) info += "  |  the last session wasn't loaded: " + why;
            if (!controller_->loadWarnings().empty()) {
                String names;
                for (const auto& w : controller_->loadWarnings()) names << (names.isEmpty() ? "" : ", ") << String::fromUTF8(w.c_str());
                info += "  |  " + TRANS("Not found, so left out: %1").replace("%1", names).toStdString();
            }
        }
        savePlugins();
        if (ws_.start(7290, error)) info += "  |  control ws://127.0.0.1:7290";
        if (osc_.start(7291, error)) info += "  |  OSC 7291";

        controller_->setMidiDevices(midi_.openAll());
        model_ = std::make_unique<ui::Model>(*controller_, &catalog_);
        model_->onPluginsChanged = [this] { savePlugins(); };
        const String tool = File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("faider-scan.exe").getFullPathName();
        auto* content = new ui::MainComponent(*model_, tool.toStdString(), info);
        window_ = std::make_unique<Window>(content);
        startTimer(5);
    }

    void shutdown() override {
        stopTimer();
        if (controller_) {
            const File session = sessionFile();
            session.getParentDirectory().createDirectory();
            session.replaceWithText(String(controller_->session().dump(2)));
        }
        window_.reset();
        model_.reset();
        midi_.close();
        ws_.stop();
        osc_.stop();
        host_.stop();
        LookAndFeel::setDefaultLookAndFeel(nullptr);
        LocalisedStrings::setCurrentMappings(nullptr);
    }

    void systemRequestedQuit() override { quit(); }

    void savePlugins() {
        std::string why;
        if (!control::savePlugins(catalog_, pluginsFile().getFullPathName().toStdString(), why) && model_) model_->report(why);
    }

private:
    struct Window : DocumentWindow {
        explicit Window(Component* content)
            : DocumentWindow("Faider Console", ui::colours::background, DocumentWindow::allButtons) {
            setUsingNativeTitleBar(true);
            setContentOwned(content, true);
            setResizable(true, true);
            setResizeLimits(900, 560, 4000, 3000);
            centreWithSize(getWidth(), getHeight());
            setVisible(true);
        }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    void timerCallback() override {
        const auto messages = midi_.take();
        for (const auto& m : messages) controller_->midi({m.device, m.status, m.data1, m.data2});
        if (!messages.empty()) model_->sync();
        controller_->serve(&ws_, &osc_);
        // Devices: at once when Windows says something changed; every 2 s anyway.
        const bool changed = watcher_.take();
        if (changed || ++ticks_ % 400 == 0) {
            const bool reopened = host_.maintain() > 0;
            if (changed) controller_->devicesChanged();
            if (changed || reopened) model_->devicesChanged();
        }
    }

    ui::Look look_;
    windows::AudioHost host_;
    windows::WindowsDevices backend_;
    hosts::Catalog catalog_;
    hosts::Extensions extensions_;
    std::unique_ptr<devices::DeviceControl> devices_;
    std::unique_ptr<control::Controller> controller_;
    std::unique_ptr<windows::Binder> binder_;
    control::WebSocketServer ws_;
    control::OscServer osc_;
    windows::MidiInputs midi_;
    windows::DeviceWatcher watcher_;
    std::unique_ptr<ui::Model> model_;
    std::unique_ptr<Window> window_;
    uint64_t ticks_ = 0;
};

}  // namespace

START_JUCE_APPLICATION(ConsoleApp)
