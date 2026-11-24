#pragma once

// Faider's own modifiers, presented through the same API as extensions.

#include "faider/modifier.h"

#ifdef __cplusplus
extern "C" {
#endif

// "dev.faider.gain": one parameter, id 0, gain in dB (-60..+24, default 0).
const faider_modifier_descriptor* faider_builtin_gain(void);

// Every built-in, as an extension DLL's entry point lists its modifiers: 0, 1, 2... then NULL.
const faider_modifier_descriptor* faider_builtin(uint32_t index);

#ifdef __cplusplus
}

#include "faider/modifiers/Stack.h"

#include <vector>

namespace faider::builtin {

// The strip's sections (ported from the old Faider's voice chain), one modifier each. Parameter ids
// are listed in each modifier's table (param_info); id == index.
const faider_modifier_descriptor* trim();           // dev.faider.trim
const faider_modifier_descriptor* filters();        // dev.faider.filters
const faider_modifier_descriptor* gate();           // dev.faider.gate        (takes a key)
const faider_modifier_descriptor* compressor();     // dev.faider.compressor  (takes a key)
const faider_modifier_descriptor* eq();             // dev.faider.eq
const faider_modifier_descriptor* deEsser();        // dev.faider.deesser
const faider_modifier_descriptor* autoLevel();      // dev.faider.autolevel
const faider_modifier_descriptor* busCompressor();  // dev.faider.buscomp
const faider_modifier_descriptor* limiter();        // dev.faider.limiter
const faider_modifier_descriptor* robot();          // dev.faider.robot
const faider_modifier_descriptor* echo();           // dev.faider.echo
const faider_modifier_descriptor* radio();          // dev.faider.radio
const faider_modifier_descriptor* pitch();          // dev.faider.pitch

std::vector<const faider_modifier_descriptor*> all();
const faider_modifier_descriptor* find(const char* id);

// The strip template: a stack's starting contents.
struct StripSlot {
    const faider_modifier_descriptor* modifier;
    bool bypassed;
};
std::vector<StripSlot> defaultStrip();
modifiers::LoadError buildStrip(modifiers::Stack& stack, const std::vector<StripSlot>& slots);

}  // namespace faider::builtin
#endif
