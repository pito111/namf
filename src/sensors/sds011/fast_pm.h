#pragma once

#include <cstdint>

namespace SDS011 {

// SDS011 reports PM values in tenths of a microgram per cubic metre.
struct FastPmSample {
    uint16_t pm10;
    uint16_t pm25;
    uint32_t receivedMs;
};

// Keep only the newest frame. Missed frames are never replayed after an outage.
class FastPmBuffer {
    FastPmSample latest{};
    uint32_t lastValidMs = 0;
    bool pending = false;
public:
    void reset(uint32_t now) {
        lastValidMs = now;
        pending = false;
    }

    bool add(int pm10, int pm25, uint32_t receivedMs) {
        if (pm10 < 0 || pm10 > 9999 || pm25 < 0 || pm25 > 9999) return false;
        // A buffered frame from before the end of warmup is never eligible.
        if (uint32_t(receivedMs - lastValidMs) >= 0x80000000u) return false;
        latest = {static_cast<uint16_t>(pm10), static_cast<uint16_t>(pm25), receivedMs};
        lastValidMs = receivedMs;
        pending = true;
        return true;
    }

    bool take(uint32_t now, FastPmSample &sample) {
        if (!pending) return false;
        pending = false;
        if (uint32_t(now - latest.receivedMs) > 2000) return false;
        sample = latest;
        return true;
    }

    bool stalled(uint32_t now) const { return uint32_t(now - lastValidMs) >= 10000; }
};

} // namespace SDS011
