#include "faider/windows/Binder.h"

#include "faider/windows/AppCapture.h"

namespace faider::windows {

void Binder::sync() {
    auto& e = host_.engine();
    for (const auto& n : e.graph().nodes()) {
        if (n.deviceKey.empty() || n.deviceKey == "pads" || n.deviceKey == "tape") continue;  // (the controller's own players)
        if (auto it = bound_.find(n.id.value); it != bound_.end() && it->second == n.deviceKey) continue;
        std::string error;
        bool ok = false;
        if (n.kind == graph::NodeKind::Output) {
            auto port = n.deviceKey == "master" ? host_.masterOutput() : host_.openOutput(n.deviceKey, n.channels, error);
            if (!port && n.deviceKey == "master" && error.empty()) error = "there's no master device (the built-in clock is running)";
            ok = port && e.attachOutput(n.id, port) == engine::EngineError::None;
        } else if (n.kind == graph::NodeKind::Source) {
            std::shared_ptr<engine::SourcePort> port;
            if (n.deviceKey == "default") port = host_.openInput("", false, n.channels, error);
            else if (n.deviceKey.rfind("loopback:", 0) == 0) port = host_.openInput(n.deviceKey.substr(9), true, n.channels, error);
            else if (n.deviceKey.rfind("app:", 0) == 0) {
                const uint32_t pid = findAppProcess(n.deviceKey.substr(4));
                if (pid) port = host_.openApp(pid, error);
                else error = n.deviceKey.substr(4) + " isn't running";
            } else {
                port = host_.openInput(n.deviceKey, false, n.channels, error);
            }
            ok = port && e.attachSource(n.id, port) == engine::EngineError::None;
        }
        bound_[n.id.value] = n.deviceKey;
        if (log) log(n.name + ": " + (ok ? "opened " + n.deviceKey : "couldn't open " + n.deviceKey + " (" + error + ")"));
    }
    std::erase_if(bound_, [&](const auto& b) { return !e.graph().find(graph::NodeId{b.first}); });
}

}  // namespace faider::windows
