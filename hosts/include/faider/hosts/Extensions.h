#pragma once

// Faider extensions: DLLs written against sdk/include/faider/modifier.h that export
// faider_get_modifier (FAIDER_ENTRY_POINT). Their modifiers are Faider modifiers already; loading
// checks every one (checkDescriptor, and that its id isn't taken) and keeps the DLL loaded for the
// Extensions' life. Check an unknown extension out of process first (faider-scan faider <dll>).

#include "faider/modifier.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace faider::hosts {

class Extensions {
public:
    Extensions();
    ~Extensions();
    Extensions(const Extensions&) = delete;
    Extensions& operator=(const Extensions&) = delete;

    // The modifiers the extension offers (none, and `error` set, if it isn't one or any of its
    // modifiers is malformed: an extension loads whole or not at all).
    std::vector<const faider_modifier_descriptor*> load(const std::string& path, std::string& error);
    const faider_modifier_descriptor* find(const std::string& id) const;
    std::vector<const faider_modifier_descriptor*> all() const;

    // Where Faider looks for them: %APPDATA%\Faider-next\Extensions.
    static std::string folder();
    // Loads the extension in a separate process first (the faider-scan tool), so one that crashes
    // or is malformed is reported rather than taking Faider down. True if it would load.
    static bool checkOutOfProcess(const std::string& path, const std::string& tool, std::string& error, uint32_t timeoutMs = 20000);
    // Every .dll in the folder: checked out of process, then loaded. Returns how many loaded.
    size_t loadFolder(const std::string& folder, const std::string& tool, const std::function<void(const std::string&)>& log = {});

private:
    struct Loaded;
    std::vector<std::unique_ptr<Loaded>> loaded_;
};

}  // namespace faider::hosts
