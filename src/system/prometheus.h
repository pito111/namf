#pragma once

#include <ArduinoJson.h>

// The measurement snapshot ends with a real sample (normally Wi-Fi RSSI).
// Use iteration so an empty array works and no sample is treated as a sentinel.
template<typename Text>
void appendPrometheusSamples(Text &output, const Text &labels, JsonArrayConst samples) {
    for (JsonObjectConst sample : samples) {
        const char *name = sample["value_type"];
        const char *value = sample["value"];
        if (!name || !*name || !value || !*value) continue;
        output += name;
        output += '{';
        output += labels;
        output += "} ";
        output += value;
        output += '\n';
    }
}
