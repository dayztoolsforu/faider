// A CLAP "plugin" that crashes as it's scanned, for PluginHostTest: an out-of-process scan must
// report it and carry on.

#include <clap/clap.h>

#include <cstdlib>

namespace {
bool init(const char*) {
    volatile int* nowhere = nullptr;
    *nowhere = 1;  // crash
    std::abort();
}
void deinit() {}
const void* factory(const char*) { return nullptr; }
}  // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {CLAP_VERSION, init, deinit, factory};
