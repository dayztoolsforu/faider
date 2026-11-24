#pragma once

// The port layout of Faider's LV2 plugins, shared by the plugin and the tool that writes its .ttl:
//   0 in_l, 1 in_r, 2 out_l, 3 out_r, then one control input per settable parameter (in the
//   modifier's order), then a latency output.

#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include <string>
#include <vector>

namespace faider::lv2 {

constexpr uint32_t kAudioPorts = 4;
inline std::string uriOf(const faider_modifier_descriptor* d) { return std::string("urn:faider:") + d->id; }

inline std::vector<faider_param_info> settableParams(const faider_modifier_descriptor* d) {
    std::vector<faider_param_info> out;
    if (auto m = modifiers::Modifier::create(d, 48000.0, 64, 2))
        for (uint32_t i = 0; i < m->paramCount(); ++i) {
            faider_param_info info{};
            if (m->paramInfo(i, info) && !(info.flags & FAIDER_PARAM_OUTPUT)) out.push_back(info);
        }
    return out;
}

}  // namespace faider::lv2
