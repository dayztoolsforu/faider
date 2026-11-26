#include "Language.h"

#include "FaiderTranslations.h"

#include <juce_core/juce_core.h>

namespace faider::ui::language {

using namespace juce;

const std::vector<Entry>& all() {
    static const std::vector<Entry> list{
        {"en", "English"},
        {"de", "Deutsch"},
        {"es", "Espa\xc3\xb1ol"},
        {"fr", "Fran\xc3\xa7"
               "ais"},
        {"it", "Italiano"},
        {"ja", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"},
        {"ko", "\xed\x95\x9c\xea\xb5\xad\xec\x96\xb4"},
        {"nl", "Nederlands"},
        {"pl", "Polski"},
        {"pt-BR", "Portugu\xc3\xaas (Brasil)"},
        {"sv", "Svenska"},
        {"tr", "T\xc3\xbcrk\xc3\xa7"
               "e"},
        {"zh-Hans", "\xe7\xae\x80\xe4\xbd\x93\xe4\xb8\xad\xe6\x96\x87"},
    };
    return list;
}

String table(const String& code) {
    if (code == "en") return {};
    // Found by its file's own name (the resource's C++ name is mangled).
    for (int i = 0; i < FaiderTranslations::namedResourceListSize; ++i) {
        const char* resource = FaiderTranslations::namedResourceList[i];
        if (String(FaiderTranslations::getNamedResourceOriginalFilename(resource)) != code + ".txt") continue;
        int size = 0;
        if (const char* data = FaiderTranslations::getNamedResource(resource, size)) return String::fromUTF8(data, size);
    }
    return {};
}

String systemDefault() {
    const String tag = SystemStats::getUserLanguage();  // "de", or "de-DE"
    const String region = SystemStats::getUserRegion();
    // Chinese: simplified only; Portuguese: the Brazilian table serves Portugal too.
    if (tag.startsWithIgnoreCase("zh")) return region.equalsIgnoreCase("TW") || region.equalsIgnoreCase("HK") ? "en" : "zh-Hans";
    if (tag.startsWithIgnoreCase("pt")) return "pt-BR";
    const String base = tag.upToFirstOccurrenceOf("-", false, false).toLowerCase();
    for (const auto& e : all())
        if (base == e.code) return e.code;
    return "en";
}

namespace {
File settingsFile() {
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("settings.json");
}
}  // namespace

String chosen() {
    const var settings = JSON::parse(settingsFile().loadFileAsString());
    const String code = settings.getProperty("language", var()).toString();
    for (const auto& e : all())
        if (code == e.code) return code;
    return systemDefault();
}

void choose(const String& code) {
    const File f = settingsFile();
    f.getParentDirectory().createDirectory();
    var settings = JSON::parse(f.loadFileAsString());
    if (!settings.isObject()) settings = var(new DynamicObject());
    settings.getDynamicObject()->setProperty("language", code);
    f.replaceWithText(JSON::toString(settings));
}

void apply(const String& code) {
    const String text = table(code);
    LocalisedStrings::setCurrentMappings(text.isEmpty() ? nullptr : new LocalisedStrings(text, false));
}

}  // namespace faider::ui::language
