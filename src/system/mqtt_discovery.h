#pragma once

#include <ArduinoJson.h>
#include <cstdint>
#include <cstdio>

namespace LocalMqtt {

// Registration stays stable across missing samples. A missing numeric value
// renders as None (unknown in Home Assistant), never a fabricated zero.
struct Device {
    const char *version;
    bool sds;
    bool heca;
    bool bme;
    uint32_t intervalMs = 60000;
    bool fastPm = false;
};

inline void availabilityTopic(char (&topic)[32], uint32_t chip) {
    snprintf(topic, sizeof(topic), "nam/%lu/availability", static_cast<unsigned long>(chip));
}

inline void fastPmTopic(char (&topic)[24], uint32_t chip) {
    snprintf(topic, sizeof(topic), "nam/%lu/pm", static_cast<unsigned long>(chip));
}

inline bool discoveryPayload(JsonDocument &doc, uint32_t chip, const Device &device) {
    const auto id = static_cast<unsigned long>(chip);
    char text[180];
    auto dev = doc["device"].to<JsonObject>();
    snprintf(text, sizeof(text), "nam_%lu", id);
    dev["identifiers"] = text;
    snprintf(text, sizeof(text), "NAM %lu", id);
    dev["name"] = text;
    dev["manufacturer"] = "Nettigo";
    dev["model"] = "Nettigo Air Monitor";
    dev["sw_version"] = device.version;
    doc["origin"]["name"] = "NAMF";
    char stateTopic[24];
    snprintf(stateTopic, sizeof(stateTopic), "nam/%lu/state", id);
    char pmTopic[24];
    fastPmTopic(pmTopic, chip);
    if (!device.fastPm) doc["state_topic"] = stateTopic;
    char availability[32];
    availabilityTopic(availability, chip);
    doc["availability_topic"] = availability;
    // The will covers a lost connection. Expiry also covers stalled measurements.
    const uint32_t seconds = device.intervalMs / 1000 + (device.intervalMs % 1000 != 0);
    const uint32_t expiry = seconds < 30 ? 90 : seconds * 3;
    auto components = doc["components"].to<JsonObject>();

    auto sensor = [&](const char *key, const char *name, const char *unit,
                      const char *kind, bool diagnostic = false, const char *fastField = nullptr) {
        auto entity = components[key].to<JsonObject>();
        entity["platform"] = "sensor";
        entity["name"] = name;
        snprintf(text, sizeof(text), "nam_%lu_%s", id, key);
        entity["unique_id"] = text;
        entity["unit_of_measurement"] = unit;
        entity["state_class"] = "measurement";
        const bool fast = device.fastPm && fastField;
        entity["expire_after"] = fast ? 10 : expiry;
        if (device.fastPm) entity["state_topic"] = fast ? pmTopic : stateTopic;
        if (kind) entity["device_class"] = kind;
        if (diagnostic) entity["entity_category"] = "diagnostic";
        if (fast) {
            // Write identical readings as well so InfluxDB receives the full
            // time series. Only the two high-frequency PM entities opt in.
            entity["force_update"] = true;
            snprintf(text, sizeof(text), "{{ value_json.%s | default('None') }}", fastField);
        } else {
            snprintf(text, sizeof(text),
                     "{{ value_json.sensordatavalues | selectattr('value_type','eq','%s') "
                     "| map(attribute='value') | first | default('None') }}", key);
        }
        entity["value_template"] = text;
    };
    if (device.sds) {
        sensor("SDS_P1", "PM10", "μg/m³", "pm10", false, "pm10");
        sensor("SDS_P2", "PM2.5", "μg/m³", "pm25", false, "pm25");
    }
    if (device.bme) {
        sensor("BME280_temperature", "BME280 temperature", "°C", "temperature");
        sensor("BME280_humidity", "BME280 humidity", "%", "humidity");
        sensor("BME280_pressure", "Atmospheric pressure", "Pa", "atmospheric_pressure");
    }
    if (device.heca) {
        sensor("HECA_temperature", "HECA temperature", "°C", "temperature");
        sensor("HECA_humidity", "HECA humidity", "%", "humidity");
        sensor("HECA_dc", "Heater duty cycle", "%", nullptr, true);
        sensor("HECA_Tdc", "Temperature duty cycle", "%", nullptr, true);
        sensor("HECA_RHdc", "Humidity duty cycle", "%", nullptr, true);
    }
    sensor("signal", "Wi-Fi signal", "dBm", "signal_strength", true);
    return !doc.overflowed();
}

// Stream JSON in short blocks instead of holding a second full discovery
// payload in the ESP8266 heap. Never continue a partially written packet.
template<class Client>
class DiscoveryWriter {
    Client &client;
    uint8_t bytes[192];
    size_t used = 0;
    bool ok = true;
public:
    explicit DiscoveryWriter(Client &c) : client(c) {}
    bool flush() {
        if (ok && used) ok = client.write(bytes, used) == used;
        used = 0;
        return ok;
    }
    size_t write(uint8_t b) {
        if (!ok) return 0;
        bytes[used++] = b;
        return used < sizeof(bytes) || flush() ? 1 : 0;
    }
    size_t write(const uint8_t *input, size_t count) {
        size_t n = 0;
        while (n < count && write(input[n])) ++n;
        return n;
    }
};

template<class Client>
bool announce(Client &client, uint32_t chip, const Device &device) {
    JsonDocument doc;
    if (!discoveryPayload(doc, chip, device)) return false;
    char topic[48];
    snprintf(topic, sizeof(topic), "homeassistant/device/nam_%lu/config", static_cast<unsigned long>(chip));
    const size_t size = measureJson(doc);
    DiscoveryWriter<Client> writer(client);
    return client.beginPublish(topic, size, true) &&
           serializeJson(doc, writer) == size && writer.flush() && client.endPublish();
}

} // namespace LocalMqtt
