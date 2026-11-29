#include "Settings.h"

namespace faider::ui::settings {

using namespace juce;

namespace {
File& file() {
    static File f = File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("settings.json");
    return f;
}
var load() {
    var v = JSON::parse(file().loadFileAsString());
    return v.isObject() ? v : var(new DynamicObject());
}
}  // namespace

void setFile(const File& f) { file() = f; }

String get(const String& key, const String& fallback) {
    const var v = load().getProperty(Identifier(key), var());
    return v.isVoid() ? fallback : v.toString();
}

int getInt(const String& key, int fallback) {
    const var v = load().getProperty(Identifier(key), var());
    return v.isVoid() ? fallback : static_cast<int>(v);
}

void set(const String& key, const var& value) {
    var v = load();
    v.getDynamicObject()->setProperty(Identifier(key), value);
    file().getParentDirectory().createDirectory();
    file().replaceWithText(JSON::toString(v));
}

}  // namespace faider::ui::settings
