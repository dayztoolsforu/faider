/* An extension made for a later version of the modifier API: Faider must refuse it, saying why. */

#include "faider/modifier.h"

#include <stddef.h>

static const faider_modifier_descriptor future = {
    99, sizeof(faider_modifier_descriptor), "com.example.future", "From the future", "Test", "9.9", NULL, NULL,
};

FAIDER_EXPORT const faider_modifier_descriptor* faider_get_modifier(uint32_t index) { return index == 0 ? &future : NULL; }
