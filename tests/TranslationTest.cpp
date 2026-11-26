// The interface's translations (ui/i18n/<code>.txt, built into the console) against the code.
//
// The keys are every English text the console translates: TRANS("...") and NEEDS_TRANS("...") in
// ui/src (adjacent literals joined, as the compiler does), and the names Faider's own sections
// show (each built-in's name, its parameters' names and the names of its choices). Every
// language's table must have exactly those keys (none missing, none stale), each with a
// translation that keeps the key's placeholders (%1, %2...).
//
// FAIDER_I18N_KEYS=<file>: also writes the keys there, one a line, as the tables write them.

#include "Check.h"

#include "../ui/src/Language.h"
#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>

using namespace juce;

namespace {

// A C++ string literal's text from s[i] (just after its opening quote); i ends after the closing one.
String literal(const String& s, int& i) {
    String out;
    while (i < s.length() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.length()) {
            const juce_wchar e = s[i + 1];
            out << (e == 'n' ? String("\n") : e == 't' ? String("\t") : String::charToString(e));
            i += 2;
        } else {
            out << String::charToString(s[i++]);
        }
    }
    ++i;
    return out;
}

// TRANS("a" "b") and NEEDS_TRANS("...") in a source file.
void keysIn(const String& source, std::set<String>& keys) {
    for (const char* macro : {"TRANS(\"", "NEEDS_TRANS(\""}) {
        int at = 0;
        while ((at = source.indexOf(at, macro)) >= 0) {
            // (NEEDS_TRANS contains TRANS: count each once)
            if (String(macro) == "TRANS(\"" && at >= 6 && source.substring(at - 6, at) == "NEEDS_") {
                at += 6;
                continue;
            }
            int i = at + String(macro).length();
            String key = literal(source, i);
            for (;;) {  // adjacent literals
                int j = i;
                while (j < source.length() && CharacterFunctions::isWhitespace(source[j])) ++j;
                if (j < source.length() && source[j] == '"') {
                    i = j + 1;
                    key << literal(source, i);
                } else {
                    break;
                }
            }
            keys.insert(key);
            at = i;
        }
    }
}

// Words to translate, not a number with a unit ("30 ms", "1.2 s", "4:1").
bool hasLetters(const String& s) {
    const String t = s.trim();
    const String unit = t.fromLastOccurrenceOf(" ", false, false);
    if (t.containsChar(' ') && t.upToFirstOccurrenceOf(" ", false, false).containsOnly("0123456789.") &&
        StringArray({"ms", "s", "Hz", "kHz", "dB"}).contains(unit))
        return false;
    for (auto c : t)
        if (CharacterFunctions::isLetter(c)) return true;
    return false;
}

// The names Faider's own sections show.
void builtinKeys(std::set<String>& keys) {
    for (const auto* d : faider::builtin::all()) {
        keys.insert(String::fromUTF8(d->name));
        auto m = faider::modifiers::Modifier::create(d, 48000.0, 64, 2);
        if (!m) continue;
        for (uint32_t i = 0; i < m->paramCount(); ++i) {
            faider_param_info p{};
            if (!m->paramInfo(i, p)) continue;
            keys.insert(String::fromUTF8(p.name));
            if ((p.flags & FAIDER_PARAM_STEPPED) && p.max_value - p.min_value < 32.0f)
                for (float v = p.min_value; v <= p.max_value + 0.5f; v += 1.0f) {
                    std::string text;
                    if (m->paramText(p.id, v, text) && hasLetters(String::fromUTF8(text.c_str()))) keys.insert(String::fromUTF8(text.c_str()));
                }
        }
    }
}

String quoted(const String& s) { return "\"" + s.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n") + "\""; }

// A table's entries, read as LocalisedStrings reads them ("key" = "translation", one a line).
std::map<String, String> entries(const String& table, StringArray& problems) {
    std::map<String, String> out;
    for (const String& raw : StringArray::fromLines(table)) {
        const String line = raw.trim();
        if (line.isEmpty() || line.startsWith("//") || line.startsWithIgnoreCase("language:") || line.startsWithIgnoreCase("countries:"))
            continue;
        if (!line.startsWith("\"")) {
            problems.add("not an entry: " + line);
            continue;
        }
        int i = 1;
        const String key = literal(line, i);
        const int eq = line.indexOf(i, "=");
        const int open = eq < 0 ? -1 : line.indexOf(eq, "\"");
        if (open < 0) {
            problems.add("no translation: " + line);
            continue;
        }
        int k = open + 1;
        const String value = literal(line, k);
        if (out.count(key)) problems.add("twice: " + quoted(key));
        out[key] = value;
    }
    return out;
}

StringArray placeholders(const String& s) {
    StringArray p;
    for (int i = 0; i + 1 < s.length(); ++i)
        if (s[i] == '%' && CharacterFunctions::isDigit(s[i + 1])) p.addIfNotAlreadyThere(s.substring(i, i + 2));
    p.sort(false);
    return p;
}

}  // namespace

int main() {
    std::set<String> keys;
    const File sources = File(FAIDER_SOURCE_DIR).getChildFile("ui/src");
    for (const File& f : sources.findChildFiles(File::findFiles, false, "*.cpp;*.h")) keysIn(f.loadFileAsString(), keys);
    builtinKeys(keys);
    std::printf("%zu keys\n", keys.size());
    CHECK(keys.size() > 100);

    if (auto out = SystemStats::getEnvironmentVariable("FAIDER_I18N_KEYS", {}); out.isNotEmpty()) {
        String text;
        for (const String& k : keys) text << quoted(k) << "\n";
        File(out).replaceWithText(text, false, false, "\n");
    }

    for (const auto& e : faider::ui::language::all()) {
        const String code = e.code;
        if (code == "en") continue;
        const String table = faider::ui::language::table(code);
        CHECK(table.isNotEmpty());
        if (table.isEmpty()) {
            std::printf("%s: no table built in\n", code.toRawUTF8());
            continue;
        }
        StringArray problems;
        const auto have = entries(table, problems);
        for (const String& k : keys) {
            auto it = have.find(k);
            if (it == have.end()) problems.add("missing: " + quoted(k));
            else if (it->second.trim().isEmpty()) problems.add("untranslated: " + quoted(k));
            else if (placeholders(k) != placeholders(it->second)) problems.add("placeholders differ: " + quoted(k));
        }
        for (const auto& [k, v] : have)
            if (!keys.count(k)) problems.add("stale: " + quoted(k));
        std::printf("%s: %zu entries, %d problems\n", code.toRawUTF8(), have.size(), problems.size());
        for (int i = 0; i < std::min(problems.size(), 8); ++i) std::printf("  %s\n", problems[i].toRawUTF8());
        CHECK(problems.isEmpty());
        // JUCE reads it the same way: a key comes back translated.
        LocalisedStrings strings(table, false);
        CHECK(strings.translate("Undo") != "Undo");
    }
    return finish("TranslationTest");
}
