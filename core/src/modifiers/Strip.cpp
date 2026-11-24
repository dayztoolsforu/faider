#include "faider/modifiers/Builtins.h"

#include <string_view>

namespace faider::builtin {

std::vector<const faider_modifier_descriptor*> all() {
    return {faider_builtin_gain(), trim(), filters(), gate(), compressor(), eq(), deEsser(), autoLevel(),
            busCompressor(), limiter(), robot(), echo(), radio(), pitch()};
}

const faider_modifier_descriptor* find(const char* id) {
    if (!id) return nullptr;
    for (const auto* d : all())
        if (std::string_view(d->id) == id) return d;
    return nullptr;
}

std::vector<StripSlot> defaultStrip() {
    // As the old channel strip: in the old order, every section out but the input stage.
    return {{trim(), false}, {filters(), true}, {gate(), true}, {compressor(), true},
            {eq(), true},    {deEsser(), true}, {autoLevel(), true}, {limiter(), true}};
}

modifiers::LoadError buildStrip(modifiers::Stack& stack, const std::vector<StripSlot>& slots) {
    for (const StripSlot& slot : slots) {
        if (auto error = stack.insert(stack.size(), slot.modifier); error != modifiers::LoadError::None) return error;
        stack.setBypassed(stack.size() - 1, slot.bypassed);
    }
    return modifiers::LoadError::None;
}

}  // namespace faider::builtin

extern "C" const faider_modifier_descriptor* faider_builtin(uint32_t index) {
    static const auto list = faider::builtin::all();
    return index < list.size() ? list[index] : nullptr;
}
