#pragma once

// MIDI mapping: a controller's CC or note drives a fader, a parameter, a mute or a bypass. The
// mapping turns a message into the same checked command anything else would send.

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace faider::control {

struct MidiMessage {
    std::string device;  // the input's name
    uint8_t status = 0, data1 = 0, data2 = 0;
    int channel() const { return (status & 0x0F) + 1; }
    bool isCc() const { return (status & 0xF0) == 0xB0; }
    bool isNoteOn() const { return (status & 0xF0) == 0x90 && data2 > 0; }
    bool isNote() const { return (status & 0xF0) == 0x90 || (status & 0xF0) == 0x80; }  // on or off
};

struct MidiSource {
    std::string device;  // empty: any input
    int channel = 0;     // 0: any, 1..16
    bool note = false;   // a note (on) rather than a CC
    int number = 0;      // the CC or note number
    bool matches(const MidiMessage& m) const;
    bool operator==(const MidiSource&) const = default;
};

struct MidiTarget {
    std::string action;  // "fader", "pan", "param", "mute", "bypass", "pad"
    uint32_t node = 0, slot = 0, param = 0;
    bool operator==(const MidiTarget&) const = default;
};

struct MidiMapping {
    MidiSource source;
    MidiTarget target;
    double movedAt = 0.0;  // when its control last moved (steady seconds; not saved)
};

nlohmann::json toJson(const MidiMapping& m);
// A mapping from its JSON (as toJson writes it); throws std::runtime_error saying what's wrong.
MidiMapping mappingFromJson(const nlohmann::json& j);
MidiTarget targetFromJson(const nlohmann::json& j);

// A fader position from a 0..127 control: 0 is off, 127 is +12 dB, about 106 is 0 dB.
float faderDbFor(int value);

}  // namespace faider::control
