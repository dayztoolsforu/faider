#pragma once

// The interface's language: English (the text in the code) or one of the translations in ui/i18n
// (built into the program). JUCE's TRANS looks each English text up in the table set here, so it's
// set at start, before any window is made; a change takes effect at the next start. What the
// engine and the control protocol say (their errors, the names of plugins and their parameters)
// stays as it is.

#include <juce_core/juce_core.h>

#include <vector>

namespace faider::ui::language {

struct Entry {
    const char* code;  // "de", "pt-BR"...; also ui/i18n/<code>.txt
    const char* name;  // in its own language (UTF-8)
};

const std::vector<Entry>& all();
// The built-in table for a code (LocalisedStrings' format), or empty (English, or none built in).
juce::String table(const juce::String& code);
// The language Windows is set to, if there's a table for it; else "en".
juce::String systemDefault();
// The chosen language (settings.json), else the system's.
juce::String chosen();
void choose(const juce::String& code);  // saved for the next start
// Makes TRANS use the table for code (English: none).
void apply(const juce::String& code);

}  // namespace faider::ui::language
