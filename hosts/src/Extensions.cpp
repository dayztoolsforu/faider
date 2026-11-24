#include "faider/hosts/Extensions.h"

#include "Library.h"

#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include <shlobj.h>

namespace faider::hosts {

struct Extensions::Loaded {
    std::shared_ptr<Library> library;
    std::string path;
    std::vector<const faider_modifier_descriptor*> modifiers;
};

Extensions::Extensions() = default;
Extensions::~Extensions() = default;

std::vector<const faider_modifier_descriptor*> Extensions::load(const std::string& path, std::string& error) {
    struct Tag {};
    auto library = loadLibrary<Tag>(path, error, [&](Library& lib, std::string& why) {
        if (!lib.symbol<faider_get_modifier_fn>(FAIDER_ENTRY_POINT)) {
            why = path + " isn't a Faider extension (no " FAIDER_ENTRY_POINT ")";
            return false;
        }
        return true;
    });
    if (!library) return {};
    for (const auto& l : loaded_)
        if (l->library == library) return l->modifiers;  // (already loaded)

    auto entry = library->symbol<faider_get_modifier_fn>(FAIDER_ENTRY_POINT);
    std::vector<const faider_modifier_descriptor*> found;
    for (uint32_t i = 0; i < 1024; ++i) {
        const faider_modifier_descriptor* d = entry(i);
        if (!d) break;
        if (auto e = modifiers::checkDescriptor(d); e != modifiers::LoadError::None) {
            error = path + ": modifier " + std::to_string(i) + " is malformed (" + modifiers::toString(e) + ")";
            return {};
        }
        const std::string id = d->id;
        if (builtin::find(d->id) || find(id)) {
            error = path + ": the id " + id + " is already taken";
            return {};
        }
        for (const auto* other : found)
            if (id == other->id) {
                error = path + ": offers " + id + " twice";
                return {};
            }
        found.push_back(d);
    }
    if (found.empty()) {
        error = path + " offers no modifiers";
        return {};
    }
    auto l = std::make_unique<Loaded>();
    l->library = std::move(library);
    l->path = path;
    l->modifiers = found;
    loaded_.push_back(std::move(l));
    return found;
}

const faider_modifier_descriptor* Extensions::find(const std::string& id) const {
    for (const auto& l : loaded_)
        for (const auto* d : l->modifiers)
            if (id == d->id) return d;
    return nullptr;
}

std::vector<const faider_modifier_descriptor*> Extensions::all() const {
    std::vector<const faider_modifier_descriptor*> out;
    for (const auto& l : loaded_) out.insert(out.end(), l->modifiers.begin(), l->modifiers.end());
    return out;
}

std::string Extensions::folder() {
    PWSTR base = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &base))) {
        out = narrow(base) + "\\Faider-next\\Extensions";
        CoTaskMemFree(base);
    }
    return out;
}

}  // namespace faider::hosts
