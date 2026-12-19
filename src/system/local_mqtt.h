#pragma once

#include <ArduinoJson.h>
#include <testable.h>
#include "mqtt_discovery.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace LocalMqtt {

struct Settings {
    char broker[16] = {};
    uint16_t port = 1883;
    bool discovery = false;
    char user[49] = {};
    char password[97] = {};

    bool enabled() const { return broker[0] != '\0'; }

    // Only keep an existing secret for the same broker, port and account.
    bool update(const char *host, const char *portText, const char *username, const char *secret) {
        if (!*host) {
            *this = Settings{};
            return true;
        }
        if (!isPrivateIPv4(host) || strlen(portText) > 5 ||
            strlen(username) >= sizeof(user) || strlen(secret) >= sizeof(password)) return false;
        uint32_t number = 0;
        for (const char *p = portText; *p; ++p) {
            if (*p < '0' || *p > '9') return false;
            number = number * 10 + (*p - '0');
        }
        if (!number || number > UINT16_MAX) return false;
        if (*username && !*secret) {
            if (strcmp(host, broker) || port != number || strcmp(username, user) || !*password)
                return false;
            return true;
        }
        if (!*username && *secret) return false;
        strcpy(broker, host);
        port = number;
        strcpy(user, username);
        strcpy(password, secret);
        return true;
    }

    // MQTT is device-specific. Exports and web imports omit the entire section.
    template<class Text>
    void appendToConfig(Text &out, bool webExport) const {
        if (webExport || !enabled()) return;
        JsonDocument doc;
        doc["host"] = broker;
        doc["port"] = port;
        doc["discovery"] = discovery;
        doc["user"] = user;
        doc["password"] = password;
        // ArduinoJson 7 replaces the destination string. Preserve earlier fields.
        Text section;
        serializeJson(doc, section);
        out += "\"mqtt\":";
        out += section;
        out += ',';
    }

    void load(JsonObjectConst obj) {
        *this = Settings{};
        if (!obj["port"].is<uint16_t>() || !obj["host"].is<const char *>() ||
            !obj["user"].is<const char *>() || !obj["password"].is<const char *>()) return;
        char text[6];
        snprintf(text, sizeof(text), "%u", unsigned(obj["port"].as<uint16_t>()));
        if (update(obj["host"] | "", text, obj["user"] | "", obj["password"] | "") && enabled())
            discovery = obj["discovery"] | false;
    }
};

enum class Result { Disabled, NoWifi, Waiting, ConnectFailed, PublishFailed, Sent };

struct Stats {
    uint32_t connections = 0;
    uint32_t connectFailures = 0;
    uint32_t statesSent = 0;
    uint32_t publishFailures = 0;
    uint32_t lastSentMs = 0;
};

// Only try connecting when a new measurement is ready. Never queue stale samples.
class Publisher {
    bool failed = false;
    uint32_t failedAt = 0;

    Result failure(Result why, uint32_t now) {
        if (why == Result::ConnectFailed) ++stats.connectFailures;
        else ++stats.publishFailures;
        failed = true;
        failedAt = now;
        return last = why;
    }

public:
    Stats stats;
    Result last = Result::Disabled;

    template<class Client, class Address>
    Result publish(Client &client, const Settings &settings, const Address &ip,
                   uint32_t chip, const char *json, size_t length, uint32_t now,
                   const Device &device = {}) {
        if (!settings.enabled()) return last = Result::Disabled;
        if (failed && uint32_t(now - failedAt) < 30000) return last = Result::Waiting;
        const bool connecting = !client.connected();
        char availability[32];
        if (connecting) {
            availabilityTopic(availability, chip);
            char id[16];
            snprintf(id, sizeof(id), "nam-%lu", static_cast<unsigned long>(chip));
            client.setServer(ip, settings.port);
            client.setSocketTimeout(1);
            if (!client.connect(id, settings.user[0] ? settings.user : nullptr,
                                settings.user[0] ? settings.password : nullptr,
                                availability, 0, true, "offline")) {
                return failure(Result::ConnectFailed, now);
            }
            ++stats.connections;
            if (settings.discovery && !announce(client, chip, device))
                return failure(Result::PublishFailed, now);
        }
        // Stream the existing measurement buffer. The PubSubClient packet buffer
        // only needs to hold CONNECT and the PUBLISH header, not another JSON copy.
        char topic[24];
        snprintf(topic, sizeof(topic), "nam/%lu/state", static_cast<unsigned long>(chip));
        if (!length || length > UINT16_MAX - sizeof(topic) - 2 ||
            !client.beginPublish(topic, length, false) ||
            client.write(reinterpret_cast<const uint8_t *>(json), length) != length ||
            !client.endPublish()) {
            return failure(Result::PublishFailed, now);
        }
        ++stats.statesSent;
        stats.lastSentMs = now;
        // Never announce online before a fresh state has been written.
        if (connecting && !client.publish(availability, "online", true))
            return failure(Result::PublishFailed, now);
        failed = false;
        return last = Result::Sent;
    }
};

#ifdef NAM_LOCAL_ONLY
extern Settings settings;
const Stats &statistics();
void service();
void sendMeasurement(const String &data);
const __FlashStringHelper *status();
#endif

} // namespace LocalMqtt
