#pragma once

#include "SwitchMotionPolicy.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace artemis::input {

struct ConsoleSample {
    uint64_t timestamp, number;
    float raw[10];
};

struct ConsoleVectors {
    float accel[3], gyro[3];
};

// Owned and polled by the streaming UI thread. libnx owns the transfer memory
// from initialize() through finalize(), even if begin() fails.
template<class Device>
class ConsoleMotionSession {
public:
    explicit ConsoleMotionSession(Device& device) : device(device) {}
    ConsoleMotionSession(const ConsoleMotionSession&) = delete;
    ConsoleMotionSession& operator=(const ConsoleMotionSession&) = delete;

    void reset() {
        if (running) {
            device.end();
            usable = device.finalize();
        }
        running = haveBaseline = false;
        retryAt = 0;
    }

    bool poll(uint64_t now, ConsoleVectors& out) {
        if (!running) {
            if (!usable || now < retryAt) return false;
            retryAt = now + 1000;
            if (!device.initialize()) return false;
            if (!device.begin()) {
                usable = device.finalize();
                return false;
            }
            running = true;
            lastFresh = now;
        }

        ConsoleSample s{};
        if (device.read(s) && s.timestamp != 0 && valid(s)) {
            const bool advancing = haveBaseline && s.number > number && s.timestamp > timestamp;
            // Keep the published watermark across partial resets and out-of-order
            // records. A persistent reset is recovered by the stale-stream timeout.
            if (!haveBaseline || advancing) {
                number = s.number;
                timestamp = s.timestamp;
                haveBaseline = true;
            }
            if (advancing) {
                out = decode(s);
                lastFresh = now;
                return true;
            }
        }
        if (now - lastFresh >= 1000) {
            reset();
            retryAt = now + 1000;
        }
        return false;
    }

private:
    static bool valid(const ConsoleSample& s) {
        for (float value : s.raw)
            if (!std::isfinite(value)) return false;
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (std::abs(s.raw[axis]) > 32.f || std::abs(s.raw[axis + 3]) > 20.f)
                return false;
        }
        float norm = 0.f;
        for (unsigned i = 6; i < 10; ++i) norm += s.raw[i] * s.raw[i];
        return norm >= 0.8f && norm <= 1.2f;
    }

    static ConsoleVectors decode(const ConsoleSample& s) {
        // Match Borealis' handheld frame, converting g and turns/s directly
        // into the units expected by LiSendControllerMotionEvent.
        constexpr float gravity = 9.80665f;
        return {{-s.raw[0] * gravity, -s.raw[2] * gravity, s.raw[1] * gravity},
               {s.raw[3] * 360.f, s.raw[5] * 360.f, -s.raw[4] * 360.f}};
    }

    Device& device;
    bool usable = true, running = false, haveBaseline = false;
    uint64_t retryAt = 0, lastFresh = 0, timestamp = 0, number = 0;
};

// Only request() may run on the Moonlight control thread. The input thread
// owns both the sensor registration and the report timers.
template<class Device>
class ConsoleMotionRouter {
public:
    explicit ConsoleMotionRouter(Device& device) : sensor(device) {}

    void request(unsigned index, uint16_t hz) { rates[index].store(hz); }

    void release() {
        sensor.reset();
        missing = false;
        lastReport[0] = lastReport[1] = 0;
    }

    void resetHost() {
        release();
        for (auto& rate : rates) rate.store(0);
    }

    void observeMissing(uint64_t now) {
        if (!missing || now - lastMissing > 250) missingSince = now;
        lastMissing = now;
        missing = true;
    }

    void observeNative() {
        if (missing) release();
    }

    template<class Send>
    void poll(uint64_t now, bool enabled, Send send) {
        if (!missing) return;
        const uint16_t hz[] = {rates[0].load(), rates[1].load()};
        if (!enabled || (!hz[0] && !hz[1]) || now - lastMissing > 250) {
            release();
            return;
        }
        if (now - missingSince < MotionFallbackGate::FALLBACK_DELAY_MS) return;
        ConsoleVectors values{};
        if (!sensor.poll(now, values)) return;
        for (unsigned i = 0; i < 2; ++i) {
            if (!hz[i]) {
                lastReport[i] = 0;
                continue;
            }
            const uint64_t period = (1000u + hz[i] - 1) / hz[i];
            if (lastReport[i] && now - lastReport[i] < period) continue;
            lastReport[i] = now;
            send(i, i ? values.gyro : values.accel);
        }
    }

private:
    ConsoleMotionSession<Device> sensor;
    std::atomic<uint16_t> rates[2]{};
    uint64_t lastReport[2]{};
    uint64_t lastMissing = 0, missingSince = 0;
    bool missing = false;
};
} // namespace artemis::input
