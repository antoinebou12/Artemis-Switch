#ifdef NDEBUG
#undef NDEBUG // Run all checks in Release CI as well.
#endif
#include <cassert>
#include <limits>
#include "../app/src/features/input/ConsoleMotion.hpp"

using namespace artemis::input;

// Switch OLED probe-20261116-174447-eb70f116.csv, two records from each
// rotation (stages 4, 5, 6). Times and sequence numbers are from the HID ring.
// https://github.com/antoinebou12/Artemis-Switch/pull/15#issuecomment-7240494414
const ConsoleSample capture[] = {
    {145413797344ULL, 263779,
     {0.0584213398f, -0.59924525f, -0.835449219f, 0.207306758f, 0.0158831812f,
      -0.00217282143f, 0.332557976f, -0.0649036318f, -0.208473369f, 0.917459249f}},
    {145435798021ULL, 263801,
     {-0.0382760502f, -0.648183107f, -0.738769531f, 0.211121798f, 0.0189318433f,
      0.0018143882f, 0.346620828f, -0.0670092851f, -0.206819355f, 0.912463427f}},
    {171626836719ULL, 289992,
     {-0.0495085754f, -0.96104449f, 0.0190429688f, -0.0248933658f, 0.266240478f,
      0.014209725f, 0.679119647f, -0.254683435f, -0.233043596f, 0.647783518f}},
    {171648798021ULL, 290014,
     {-0.0585434325f, -1.00438249f, 0.0307617188f, -0.0198914092f, 0.268865705f,
      0.0135310516f, 0.681800604f, -0.243095204f, -0.220163643f, 0.653896451f}},
    {186442797136ULL, 304808,
     {0.594652295f, -0.752145588f, -0.0578613281f, -0.0369503275f, 0.00990546495f,
      0.365406007f, 0.683525026f, 0.0774195939f, -0.379534811f, 0.618670344f}},
    {186463797500ULL, 304829,
     {0.561687291f, -0.784040391f, -0.0463867188f, -0.0453434438f, 0.0154099921f,
      0.370580882f, 0.683911979f, 0.0621348135f, -0.363758236f, 0.629351735f}}
};

struct Device {
    bool available = true, starts = true, finishes = true;
    int init = 0, start = 0, stop = 0, fini = 0;
    ConsoleSample sample{};
    bool initialize() { ++init; return available; }
    bool begin() { ++start; return starts; }
    void end() { ++stop; }
    bool finalize() { ++fini; return finishes; }
    bool read(ConsoleSample& out) { out = sample; return true; }
};

void testCapture() {
    const ConsoleVectors expected[] = {
        {{0.37536f, 7.24485f, -6.35650f}, {76.00385f, 0.65318f, -6.81546f}},
        {{0.57411f, -0.30167f, -9.84963f}, {-7.16091f, 4.87118f, -96.79165f}},
        {{-5.50827f, 0.45490f, -7.68881f}, {-16.32364f, 133.40912f, -5.54760f}},
    };
    Device device;
    ConsoleMotionSession<Device> sensor(device);
    ConsoleVectors out{};
    for (unsigned stage = 0; stage < 3; ++stage) {
        const auto now = stage * 1000u;
        device.sample = capture[stage * 2];
        assert(!sensor.poll(now, out));
        device.sample = capture[stage * 2 + 1];
        assert(sensor.poll(now + 22, out));
        for (unsigned axis = 0; axis < 3; ++axis) {
            assert(std::abs(out.accel[axis] - expected[stage].accel[axis]) < .0001f);
            assert(std::abs(out.gyro[axis] - expected[stage].gyro[axis]) < .0001f);
        }
        assert(!sensor.poll(now + 30, out));
        sensor.reset();
    }
}

void testStreamTransitions() {
    Device device;
    ConsoleMotionRouter<Device> router(device);
    int reports[2]{};
    float lastX[2]{};
    auto send = [&](unsigned index, const float* values) {
        ++reports[index];
        lastX[index] = values[0];
    };
    auto missing = [&](uint64_t now, bool enabled = true) {
        router.observeMissing(now);
        router.poll(now, enabled, send);
    };
    unsigned run = 0;
    // Each host asks only for its own sensor. A's ring values repeat on return.
    for (unsigned index : {1u, 0u, 1u}) {
        const auto now = 5000u * run;
        const auto stage = index == 1 ? 0u : 2u;
        const int before = reports[index];
        device.sample = capture[stage];
        router.resetHost();
        missing(now);
        missing(now + 500);
        assert(device.init == static_cast<int>(run));
        router.request(index, 100);
        for (unsigned t = 600; t <= 1000; t += 100) missing(now + t);
        assert(device.init == static_cast<int>(run));
        missing(now + 1100); // register and discard the initial ring entry
        device.sample = capture[stage + 1];
        missing(now + 1122);
        assert(reports[index] == before + 1);
        missing(now + 1123);
        assert(reports[index] == before + 1);
        assert(lastX[index] > 0);
        device.sample = capture[4];
        missing(now + 1150);
        assert(reports[index] == before + 2 && lastX[index] < 0);
        // A genuine controller sample immediately gives ownership back.
        router.observeNative();
        assert(device.stop == static_cast<int>(run + 1));
        ++run;
    }
    assert(reports[0] == 2 && reports[1] == 4);
    // Same host after focus loss: keep the requested rate and reacquire.
    router.release();
    for (unsigned t = 16000; t <= 16500; t += 100) missing(t);
    device.sample.number++;
    device.sample.timestamp++;
    missing(16520);
    assert(reports[1] == 5);
    missing(16530, false); // docked, disabled, or input policy disabled
    assert(device.stop == 4 && device.fini == 4);
    // Replacing a host while its sensor is still active releases it once.
    for (unsigned t = 17000; t <= 17500; t += 100) missing(t);
    router.resetHost();
    router.resetHost();
    assert(device.stop == 5 && device.fini == 5);
    for (unsigned t = 18000; t <= 19000; t += 100) missing(t);
    assert(device.init == 5);
}

void testRequestRates() {
    Device device;
    ConsoleMotionRouter<Device> router(device);
    int reports[2]{};
    auto tick = [&](uint64_t now) {
        ++device.sample.number;
        ++device.sample.timestamp;
        router.poll(now, true, [&](unsigned i, const float*) { ++reports[i]; });
    };
    device.sample = capture[0];
    router.request(0, 10);
    router.request(1, 50);
    for (unsigned t = 0; t <= 650; t += 10) {
        router.observeMissing(t);
        tick(t);
    }
    assert(reports[0] == 2 && reports[1] == 8);
    router.request(1, 0);
    router.observeMissing(660);
    tick(660);
    assert(reports[1] == 8);
    tick(920); // Borealis stopped reporting handheld entirely
    assert(device.stop == 1);
    router.request(0, 0);
    for (unsigned t = 1000; t <= 1700; t += 100) {
        router.observeMissing(t);
        tick(t);
    }
    assert(device.init == 1);
}

void testFailures() {
    Device device;
    ConsoleMotionSession<Device> sensor(device);
    ConsoleVectors out{};
    device.available = false;
    assert(!sensor.poll(0, out) && !sensor.poll(900, out));
    assert(device.init == 1 && device.fini == 0);
    device.available = true;
    device.starts = false;
    assert(!sensor.poll(1000, out));
    assert(device.start == 1 && device.fini == 1 && device.stop == 0);
    device.starts = true;
    device.sample = capture[0];
    assert(!sensor.poll(2000, out));
    device.sample = capture[1];
    assert(sensor.poll(2022, out));
    device.sample = capture[0];
    assert(!sensor.poll(2030, out));
    device.sample = capture[1];
    assert(!sensor.poll(2035, out));
    // A malformed record ahead of the ring must not poison its watermark.
    device.sample = capture[5];
    device.sample.raw[0] = std::numeric_limits<float>::quiet_NaN();
    assert(!sensor.poll(2040, out));
    device.sample = capture[5];
    device.sample.raw[4] = std::numeric_limits<float>::max();
    assert(!sensor.poll(2045, out));
    device.sample = capture[2];
    assert(sensor.poll(2050, out));
    assert(!sensor.poll(3050, out)); // stalled, release and back off
    assert(device.stop == 1 && device.fini == 2);
    assert(!sensor.poll(3100, out) && device.init == 3);
    device.sample = capture[0]; // genuine counter reset
    assert(!sensor.poll(4050, out));
    device.sample = capture[1];
    assert(sensor.poll(4072, out));
    device.finishes = false;
    sensor.reset();
    assert(!sensor.poll(6000, out) && device.init == 4);
}

int main() {
    testCapture();
    testStreamTransitions();
    testRequestRates();
    testFailures();
}
