#pragma once

namespace cfg {
    // Neither saved settings nor web requests can enable outbound services.
    constexpr bool send2dusti = false;
    constexpr bool send2madavi = false;
    constexpr bool send2sensemap = false;
    constexpr bool send2fsapp = false;
    constexpr bool send2custom = false;
    constexpr bool send2aqi = false;
    constexpr bool send2lora = false;
    constexpr bool send2influx = false;
    constexpr bool auto_update = false;
    constexpr bool send_diag = false;
}
