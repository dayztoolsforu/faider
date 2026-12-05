// faider-lv2-ttl <bundle folder> <binary file name>: writes manifest.ttl and faider.ttl for
// Faider's LV2 plugins, from the modifiers' own parameter tables (plugins/lv2/Lv2Ports.h).

#include "Lv2Ports.h"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace {

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

std::string number(float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", static_cast<double>(v));
    std::string s = text;
    if (s.find_first_of(".eE") == std::string::npos) s += ".0";  // a decimal, not an integer
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: faider-lv2-ttl <bundle folder> <binary file name>\n");
        return 2;
    }
    const std::string folder = argv[1], binary = argv[2];
    const char* prefixes =
        "@prefix lv2: <http://lv2plug.in/ns/lv2core#> .\n"
        "@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .\n"
        "@prefix doap: <http://usefulinc.com/ns/doap#> .\n\n";
    std::ostringstream manifest, plugins;
    manifest << prefixes;
    plugins << prefixes;
    for (const auto* d : faider::builtin::forPlugins()) {
        const std::string uri = "<" + faider::lv2::uriOf(d) + ">";
        manifest << uri << " a lv2:Plugin ;\n    lv2:binary <" << binary << "> ;\n    rdfs:seeAlso <faider.ttl> .\n\n";
        plugins << uri << "\n    a lv2:Plugin, lv2:EffectPlugin ;\n    doap:name " << quoted(std::string("Faider ") + d->name)
                << " ;\n    lv2:optionalFeature lv2:hardRTCapable ;\n    lv2:port";
        const char* audio[4][3] = {{"in_l", "In L", "InputPort"}, {"in_r", "In R", "InputPort"},
                                   {"out_l", "Out L", "OutputPort"}, {"out_r", "Out R", "OutputPort"}};
        uint32_t index = 0;
        for (auto& a : audio)
            plugins << (index ? " ,\n" : "\n") << "        [ a lv2:AudioPort, lv2:" << a[2] << " ; lv2:index " << index++
                    << " ; lv2:symbol \"" << a[0] << "\" ; lv2:name \"" << a[1] << "\" ]";
        for (const auto& p : faider::lv2::settableParams(d)) {
            plugins << " ,\n        [ a lv2:ControlPort, lv2:InputPort ; lv2:index " << index++ << " ; lv2:symbol \"p" << p.id
                    << "\" ; lv2:name " << quoted(p.name) << " ; lv2:default " << number(p.default_value) << " ; lv2:minimum "
                    << number(p.min_value) << " ; lv2:maximum " << number(p.max_value);
            if (p.flags & FAIDER_PARAM_BOOLEAN) plugins << " ; lv2:portProperty lv2:toggled";
            else if (p.flags & FAIDER_PARAM_STEPPED) plugins << " ; lv2:portProperty lv2:integer";
            plugins << " ]";
        }
        plugins << " ,\n        [ a lv2:ControlPort, lv2:OutputPort ; lv2:index " << index
                << " ; lv2:symbol \"latency\" ; lv2:name \"Latency\" ; lv2:designation lv2:latency ;"
                   " lv2:portProperty lv2:reportsLatency, lv2:integer ] .\n\n";
    }
    std::ofstream(folder + "/manifest.ttl", std::ios::binary) << manifest.str();
    std::ofstream(folder + "/faider.ttl", std::ios::binary) << plugins.str();
    return 0;
}
