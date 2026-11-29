#pragma once

// What happened, for when something goes wrong: %APPDATA%\Faider-next\logs\faider-<date>.log, a line
// each ("14:02:11  text", a problem marked "!"), the newest 14 days kept. And crashes: a minidump
// in crashes\ (Windows' own format, for a debugger), said at the next start.

#include <juce_core/juce_core.h>

namespace faider::ui {

class EventLog {
public:
    explicit EventLog(juce::File folder);
    void add(const juce::String& text, bool problem = false);
    juce::File today() const;
    juce::StringArray tail(int lines) const;
    static constexpr int kDays = 14;

private:
    juce::File folder_;
};

namespace crash {
// From now on a crash writes folder\crash-<time>.dmp before Faider closes.
void install(const juce::File& folder);
// A minidump of this process now (a crash passes its exception; checks pass none).
bool writeDump(const juce::File& file, void* exceptionPointers = nullptr);
// The newest dump in folder, or none.
juce::File newest(const juce::File& folder);
}  // namespace crash

}  // namespace faider::ui
