// Pads and tape against a stand-in decoder whose files hold known values.

#include "Check.h"
#include "faider/engine/Players.h"

#include <chrono>
#include <cmath>
#include <map>
#include <thread>

using namespace faider::engine;

namespace {

// "file:<value>:<frames>": every sample is <value> (right channel: -value).
struct Fake : AudioReader {
    float value;
    uint32_t left;
    Fake(float v, uint32_t frames) : value(v), left(frames) {}
    uint32_t read(float* l, float* r, uint32_t frames) override {
        const uint32_t n = std::min(frames, left);
        for (uint32_t i = 0; i < n; ++i) l[i] = value, r[i] = -value;
        left -= n;
        return n;
    }
    double seconds() const override { return 0.0; }
};

std::unique_ptr<AudioReader> open(const std::string& path, double, std::string& error) {
    float v = 0;
    unsigned frames = 0;
    if (sscanf_s(path.c_str(), "file:%f:%u", &v, &frames) != 2) {
        error = "not found";
        return nullptr;
    }
    return std::make_unique<Fake>(v, frames);
}

struct Block {
    std::vector<float> l, r;
    float* ch[2];
    explicit Block(uint32_t n) : l(n, 0.0f), r(n, 0.0f) { ch[0] = l.data(), ch[1] = r.data(); }
    void clear() { std::fill(l.begin(), l.end(), 0.0f), std::fill(r.begin(), r.end(), 0.0f); }
};

void pads() {
    PadPlayer p(open, 48000.0);
    std::string error;
    CHECK(p.load(0, "file:0.5:1000", error));
    CHECK(p.load(1, "file:0.25:300", error));
    CHECK(!p.load(2, "nowhere", error) && error == "not found");
    CHECK(!p.load(99, "file:1:1", error));
    CHECK(!p.trigger(5));  // empty pad
    Block b(256);
    p.read(b.ch, 2, 256);  // (the loads reach the audio side)
    CHECK(b.l[0] == 0.0f);

    CHECK(p.trigger(0));
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.5f && b.r[255] == -0.5f && p.voices() == 1);
    // A second pad on top: they sum.
    p.trigger(1);
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(std::fabs(b.l[0] - 0.75f) < 1e-6f && p.voices() == 2);
    // Pad 1 (300 frames) ends 44 frames into the next block.
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(std::fabs(b.l[43] - 0.75f) < 1e-6f && b.l[44] == 0.5f && p.voices() == 1);
    // Pad 0 again: from the start (still one voice).
    p.trigger(0, 2.0f);
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 1.0f && p.voices() == 1);
    // Mono: both sides averaged (here they cancel).
    p.trigger(1);
    Block mono(256);
    float* m[1] = {mono.l.data()};
    p.read(m, 1, 256);
    CHECK(mono.l[0] == 0.0f);
    p.stop(PadPlayer::kPads);
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.0f && p.voices() == 0);
    // Reloading a playing pad stops it.
    p.trigger(0);
    p.read(b.ch, 2, 256);
    CHECK(p.load(0, "file:0.1:500", error));
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.0f);
    CHECK(p.path(0) == "file:0.1:500" && std::fabs(p.seconds(0) - 500.0 / 48000.0) < 1e-9);
}

void tape() {
    TapePlayer t(open, 48000.0);
    t.add("file:0.1:1000");
    t.add("missing");
    t.add("file:0.2:1000");
    CHECK(t.playlist().size() == 3);
    Block b(256);
    // Give the decoder a moment (it runs on its own thread).
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    t.read(b.ch, 2, 256);  // not playing: silence
    CHECK(b.l[0] == 0.0f);
    t.play(true);
    std::vector<float> heard;
    for (int i = 0; i < 12; ++i) {
        b.clear();
        t.read(b.ch, 2, 256);
        heard.insert(heard.end(), b.l.begin(), b.l.end());
        if (i == 1) CHECK(t.current() == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Gapless: 1000 frames of 0.1, then straight into 0.2 (the missing file skipped).
    CHECK(heard[999] == 0.1f && heard[1000] == 0.2f && heard[1999] == 0.2f && heard[2000] == 0.0f);
    CHECK(t.current() == 2);
    CHECK(t.lastError().find("missing") != std::string::npos);

    // Clear: silence, and adding starts again.
    t.clear();
    t.read(b.ch, 2, 256);
    t.add("file:0.3:100000");
    t.add("file:0.4:100000");
    t.play(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    t.read(b.ch, 2, 256);  // (starting over takes one block: the ring is emptied)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    b.clear();
    t.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.3f);
    t.next();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (int i = 0; i < 3; ++i) {
        b.clear();
        t.read(b.ch, 2, 256);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    b.clear();
    t.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.4f);
    CHECK(t.current() == 1);
    t.play(false);
    b.clear();
    t.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.0f);
}

}  // namespace

int main() {
    pads();
    tape();
    return finish("PlayersTest");
}
