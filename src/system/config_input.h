#pragma once

#include <ArduinoJson.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace ConfigInput {

// NAMF-47 stores many top-level values as strings and sensor flags as numbers.
inline bool flag(JsonVariantConst value, bool fallback = false) {
    if (value.is<bool>()) return value.as<bool>();
    if (value.is<unsigned char>()) return value.as<unsigned char>() != 0;
    const char *text = value.as<const char *>();
    if (text) {
        if (!strcmp(text, "true") || !strcmp(text, "1")) return true;
        if (!strcmp(text, "false") || !strcmp(text, "0")) return false;
    }
    return fallback;
}

inline bool validInterval(JsonVariantConst value) {
    if (value.is<uint32_t>()) return value.as<uint32_t>() != 0;
    const char *text = value.as<const char *>();
    if (!text || !*text) return false;
    uint32_t interval = 0;
    while (*text) {
        if (*text < '0' || *text > '9') return false;
        const unsigned digit = *text++ - '0';
        if (interval > (UINT32_MAX - digit) / 10) return false;
        interval = interval * 10 + digit;
    }
    return interval != 0;
}

// Validate before changing live settings. A missing password keeps its current
// value. Only a web export can contain placeholders; flash stores real values.
template<typename Source>
bool read(JsonDocument &doc, Source &source, bool webImport) {
    if (deserializeJson(doc, source) || !doc.is<JsonObject>() || !doc.size()) return false;
    JsonObject root = doc.as<JsonObject>();
    if (!root["sensors"].isUnbound() && !root["sensors"].is<JsonObject>()) return false;
    for (JsonPairConst sensor : root["sensors"].as<JsonObjectConst>()) {
        if (!sensor.value().is<JsonObjectConst>()) return false;
    }
    if (!root["sending_intervall_ms"].isUnbound() &&
        !validInterval(root["sending_intervall_ms"])) return false;
    if (webImport && root["SOFTWARE_VERSION"] == "NAMF-47") {
        for (const char *key : {"wlanpwd", "fbpwd", "fs_pwd"}) {
            if (root[key] == "****") root.remove(key);
        }
    }
    return true;
}

} // namespace ConfigInput
