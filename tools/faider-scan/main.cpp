// faider-scan <clap|vst3|lv2> <path>: scans one plugin file (or LV2 bundle) and prints what it
// offers, one line each:
//   plugin<TAB>id<TAB>name<TAB>vendor<TAB>version<TAB>inputs<TAB>outputs
// or error<TAB>why. Exit 0: found some; 2: none (or a plain error); anything else: it crashed.
// Faider runs it so a plugin that crashes while scanned takes only this process down.

#include "faider/hosts/Catalog.h"
#include "faider/hosts/Extensions.h"

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc != 3) {
        std::printf("error\tusage: faider-scan <clap|vst3|lv2|faider> <path>\n");
        return 2;
    }
    const std::string kind = argv[1];
    if (kind == "all") {  // faider-scan all <this tool's path>: every standard folder, as the console scans them
        size_t found = 0, problems = 0;
        for (auto format : {faider::hosts::Format::Clap, faider::hosts::Format::Vst3, faider::hosts::Format::Lv2})
            for (const auto& folder : faider::hosts::standardFolders(format))
                for (const auto& path : faider::hosts::findPlugins(format, folder)) {
                    std::string error;
                    const auto plugins = faider::hosts::scanOutOfProcess(format, path, argv[2], error);
                    found += plugins.size();
                    for (const auto& p : plugins) std::printf("ok\t%s\t%s\t%s\n", faider::hosts::toString(format), p.name.c_str(), path.c_str());
                    if (!error.empty() || plugins.empty()) {
                        ++problems;
                        std::printf("problem\t%s\t%s\t%s\n", faider::hosts::toString(format), path.c_str(), error.empty() ? "nothing found" : error.c_str());
                    }
                }
        std::printf("%zu plugins, %zu problems\n", found, problems);
        return problems ? 1 : 0;
    }
    if (kind == "faider") {  // a Faider extension: its modifiers, checked as Faider will check them
        faider::hosts::Extensions extensions;
        std::string error;
        const auto found = extensions.load(argv[2], error);
        for (const auto* d : found) std::printf("plugin\t%s\t%s\t%s\t%s\t0\t0\n", d->id, d->name, d->vendor, d->version);
        if (!error.empty()) std::printf("error\t%s\n", error.c_str());
        std::fflush(stdout);
        return found.empty() ? 2 : 0;
    }
    faider::hosts::Format format = faider::hosts::Format::Clap;
    if (kind == "vst3") format = faider::hosts::Format::Vst3;
    else if (kind == "lv2") format = faider::hosts::Format::Lv2;
    else if (kind != "clap") {
        std::printf("error\tunknown format %s\n", kind.c_str());
        return 2;
    }
    std::string error;
    const auto found = faider::hosts::scan(format, argv[2], error);
    auto clean = [](std::string s) {
        for (char& c : s)
            if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        return s;
    };
    for (const auto& p : found)
        std::printf("plugin\t%s\t%s\t%s\t%s\t%u\t%u\n", clean(p.id).c_str(), clean(p.name).c_str(), clean(p.vendor).c_str(),
                    clean(p.version).c_str(), p.inputs, p.outputs);
    if (!error.empty()) std::printf("error\t%s\n", clean(error).c_str());
    std::fflush(stdout);
    return found.empty() ? 2 : 0;
}
