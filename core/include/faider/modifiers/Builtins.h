#pragma once

// Faider's own modifiers, presented through the same API as extensions.

#include "faider/modifier.h"

#ifdef __cplusplus
extern "C" {
#endif

// "dev.faider.gain": one parameter, id 0, gain in dB (-60..+24, default 0).
const faider_modifier_descriptor* faider_builtin_gain(void);

#ifdef __cplusplus
}
#endif
