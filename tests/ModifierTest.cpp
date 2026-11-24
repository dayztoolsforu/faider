#include "Check.h"
#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include <cmath>
#include <string>
#include <vector>

extern "C" const faider_modifier_descriptor* test_c_modifier(void);

using namespace faider::modifiers;

namespace {

struct Buffer {
    std::vector<float> left, right;
    float* channels[2];
    explicit Buffer(size_t frames, float value = 1.0f) : left(frames, value), right(frames, value) {
        channels[0] = left.data();
        channels[1] = right.data();
    }
};

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

void builtinGain() {
    CHECK(checkDescriptor(faider_builtin_gain()) == LoadError::None);
    Stack stack(48000.0, 256, 2);
    CHECK(stack.insert(0, faider_builtin_gain()) == LoadError::None);
    CHECK(stack.at(0).setParam(0, 6.0f));
    Buffer b(256);
    stack.process(b.channels, 256);
    CHECK(near(b.left[0], 1.99526f));
    CHECK(near(b.right[255], 1.99526f));

    CHECK(stack.at(0).setParam(0, 100.0f));  // clamped to +24 dB
    CHECK(near(stack.at(0).param(0), 24.0f));
    CHECK(!stack.at(0).setParam(0, std::nanf("")));
    CHECK(!stack.at(0).setParam(7, 1.0f));
}

void orderBypassAndLatency() {
    Stack stack(48000.0, 64, 2);
    CHECK(stack.insert(0, faider_builtin_gain()) == LoadError::None);
    CHECK(stack.insert(1, test_c_modifier()) == LoadError::None);
    stack.at(0).setParam(0, 6.0206f);  // x2
    CHECK(stack.latencyFrames() == 32);

    Buffer gainThenAdd(10, 1.0f);
    stack.process(gainThenAdd.channels, 10);
    CHECK(near(gainThenAdd.left[0], 3.0f));  // 1*2 + 1

    CHECK(stack.move(1, 0));
    CHECK(std::string(stack.at(0).id()) == "test.c.add-one");
    Buffer addThenGain(10, 1.0f);
    stack.process(addThenGain.channels, 10);
    CHECK(near(addThenGain.left[0], 4.0f));  // (1+1) * 2

    CHECK(stack.setBypassed(0, true));
    CHECK(stack.latencyFrames() == 0);
    Buffer bypassed(10, 1.0f);
    stack.process(bypassed.channels, 10);
    CHECK(near(bypassed.left[0], 2.0f));

    CHECK(stack.remove(0));
    CHECK(stack.size() == 1);
    CHECK(!stack.remove(5));
    CHECK(!stack.move(0, 3));
}

void longBlocksAreSplit() {
    Stack stack(48000.0, 64, 2);
    stack.insert(0, test_c_modifier());
    Buffer b(1000, 0.0f);
    stack.process(b.channels, 1000);
    bool all = true;
    for (float v : b.left) all = all && near(v, 1.0f);
    for (float v : b.right) all = all && near(v, 1.0f);
    CHECK(all);
}

void refusesBrokenModifiers() {
    CHECK(checkDescriptor(nullptr) == LoadError::Null);

    faider_modifier_descriptor wrongVersion = *faider_builtin_gain();
    wrongVersion.api_version = 2;
    CHECK(checkDescriptor(&wrongVersion) == LoadError::ApiVersion);

    faider_modifier_descriptor small = *faider_builtin_gain();
    small.struct_size = 8;
    CHECK(checkDescriptor(&small) == LoadError::StructSize);

    faider_modifier_descriptor noId = *faider_builtin_gain();
    noId.id = "";
    CHECK(checkDescriptor(&noId) == LoadError::EmptyId);

    faider_modifier_vtable missing = *faider_builtin_gain()->vtable;
    missing.process = nullptr;
    faider_modifier_descriptor noProcess = *faider_builtin_gain();
    noProcess.vtable = &missing;
    CHECK(checkDescriptor(&noProcess) == LoadError::MissingFunction);

    faider_modifier_vtable failing = *faider_builtin_gain()->vtable;
    failing.create = [](const faider_modifier_descriptor*, double, uint32_t, uint32_t) -> void* { return nullptr; };
    faider_modifier_descriptor cantStart = *faider_builtin_gain();
    cantStart.vtable = &failing;
    Stack stack(48000.0, 64, 2);
    CHECK(stack.insert(0, &cantStart) == LoadError::CreateFailed);
    CHECK(stack.size() == 0);

    Stack tooWide(48000.0, 64, kMaxChannels + 1);
    CHECK(tooWide.insert(0, faider_builtin_gain()) == LoadError::BadFormat);
}

}  // namespace

int main() {
    builtinGain();
    orderBypassAndLatency();
    longBlocksAreSplit();
    refusesBrokenModifiers();
    return finish("ModifierTest");
}
