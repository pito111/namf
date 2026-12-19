#pragma once

#include <ArduinoJson.h>
#include <testable.h>
#include "mqtt_discovery.h"
#include "../sensors/sds011/fast_pm.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace LocalMqtt {

enum class ConfigError { None, MissingBroker, InvalidBroker, InvalidPort, UserLength,
                         PasswordLength, MissingUser, MissingPassword, ForgetWhileEnabled,
                         DiscoveryWhileDisabled };

struct Form {
    const char *host;
    const char *port;
    const char *user;
    const char *password;
    bool enabled;
    bool discovery;
    bool forget;
    bool fastPm = false;
};

struct Settings {
    char broker[16] = {};
    uint16_t port = 1883;
    bool active = false;
    bool discovery = false;
    bool fastPm = false;
    char user[49] = {};
    char password[97] = {};

    bool configured() const { return broker[0] != '\0'; }
    bool enabled() const { return active && configured(); }
    bool fastPmEnabled() const { return enabled() && fastPm; }

    // Disabled controls are absent from a browser POST. Ignore their values
    // while paused and keep the saved destination and discovery preference.
    ConfigError apply(const Form &form) {
        if (!form.enabled) {
            if (form.discovery) return ConfigError::DiscoveryWhileDisabled;
            if (form.forget) *this = Settings{};
            active = false;
            return ConfigError::None;
        }
        if (form.forget) return ConfigError::ForgetWhileEnabled;
        if (!*form.host) return ConfigError::MissingBroker;
        if (!isPrivateIPv4(form.host)) return ConfigError::InvalidBroker;
        if (strlen(form.port) > 5) return ConfigError::InvalidPort;
        uint32_t number = 0;
        for (const char *p = form.port; *p; ++p) {
            if (*p < '0' || *p > '9') return ConfigError::InvalidPort;
            number = number * 10 + (*p - '0');
        }
        if (!number || number > UINT16_MAX) return ConfigError::InvalidPort;
        if (strlen(form.user) >= sizeof(user)) return ConfigError::UserLength;
        if (strlen(form.password) >= sizeof(password)) return ConfigError::PasswordLength;
        if (!*form.user && *form.password) return ConfigError::MissingUser;
        const bool keepPassword = *form.user && !*form.password;
        if (keepPassword && (strcmp(form.host, broker) || port != number ||
                             strcmp(form.user, user) || !*password))
            return ConfigError::MissingPassword;

        // Validate the entire form before changing any live setting.
        strcpy(broker, form.host);
        port = number;
        strcpy(user, form.user);
        if (!keepPassword) strcpy(password, form.password);
        discovery = form.discovery;
        fastPm = form.fastPm;
        active = true;
        return ConfigError::None;
    }

    // Only the active key is understood by 6267d95. A downgrade therefore
    // cannot accidentally start a paused publisher.
    template<class Text>
    void appendToConfig(Text &out, bool webExport) const {
        if (webExport || !configured()) return;
        JsonDocument doc;
        doc["host"] = broker;
        doc["port"] = port;
        doc["discovery"] = discovery;
        if (fastPm) doc["fast_pm"] = true;
        doc["user"] = user;
        doc["password"] = password;
        // ArduinoJson 7 replaces the destination string. Preserve earlier fields.
        Text section;
        serializeJson(doc, section);
        out += enabled() ? "\"mqtt\":" : "\"mqtt_paused\":";
        out += section;
        out += ',';
    }

    void load(JsonObjectConst root) {
        *this = Settings{};
        const bool paused = !root["mqtt_paused"].isUnbound();
        const auto obj = root[paused ? "mqtt_paused" : "mqtt"].as<JsonObjectConst>();
        if (!obj["port"].is<uint16_t>() || !obj["host"].is<const char *>() ||
            !obj["user"].is<const char *>() || !obj["password"].is<const char *>()) return;
        char text[6];
        snprintf(text, sizeof(text), "%u", unsigned(obj["port"].as<uint16_t>()));
        apply({obj["host"] | "", text, obj["user"] | "", obj["password"] | "",
               true, obj["discovery"] | false, false, obj["fast_pm"] | false});
        if (paused) active = false;
    }
};

enum class PublishStep { Discovery, Measurement, FastPm, Availability };

enum class Result { Disabled, NoWifi, Waiting, ConnectFailed, PublishFailed, Sent };

struct Stats {
    uint32_t connections = 0;
    uint32_t connectFailures = 0;
    uint32_t statesSent = 0;
    uint32_t publishFailures = 0;
    uint32_t lastSentMs = 0;
    uint32_t fastPmSent = 0;
    uint32_t lastFastPmMs = 0;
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
    int connectCode = 0;
    PublishStep step = PublishStep::Measurement;
    Result last = Result::Disabled;

    template<class Client, class Address>
    Result publish(Client &client, const Settings &settings, const Address &ip,
                   uint32_t chip, const char *json, size_t length, uint32_t now,
                   const Device &device = {}) {
        char topic[24];
        snprintf(topic, sizeof(topic), "nam/%lu/state", static_cast<unsigned long>(chip));
        return publishPacket(client, settings, ip, chip, topic, json, length, now,
                             device, PublishStep::Measurement);
    }

    template<class Client, class Address>
    Result publishFastPm(Client &client, const Settings &settings, const Address &ip,
                         uint32_t chip, const SDS011::FastPmSample &sample, uint32_t now,
                         const Device &device) {
        if (!settings.fastPmEnabled() || !device.fastPm) return Result::Disabled;
        char topic[24], json[96];
        fastPmTopic(topic, chip);
        const int length = snprintf(json, sizeof(json),
                                    "{\"pm10\":%u.%u,\"pm25\":%u.%u,\"sample_ms\":%lu}",
                                    unsigned(sample.pm10 / 10), unsigned(sample.pm10 % 10),
                                    unsigned(sample.pm25 / 10), unsigned(sample.pm25 % 10),
                                    static_cast<unsigned long>(sample.receivedMs));
        if (length <= 0 || size_t(length) >= sizeof(json)) return Result::PublishFailed;
        return publishPacket(client, settings, ip, chip, topic, json, length, now,
                             device, PublishStep::FastPm);
    }

private:
    template<class Client, class Address>
    Result publishPacket(Client &client, const Settings &settings, const Address &ip,
                         uint32_t chip, const char *topic, const char *json, size_t length,
                         uint32_t now, const Device &device, PublishStep messageStep) {
        if (!settings.enabled()) return last = Result::Disabled;
        const uint32_t retryDelay = device.fastPm ? 5000 : 30000;
        if (failed && uint32_t(now - failedAt) < retryDelay) return last = Result::Waiting;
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
                connectCode = client.state();
                return failure(Result::ConnectFailed, now);
            }
            connectCode = 0;
            ++stats.connections;
            step = PublishStep::Discovery;
            if (settings.discovery && !announce(client, chip, device))
                return failure(Result::PublishFailed, now);
        }
        // Stream the existing measurement buffer. The PubSubClient packet buffer
        // only needs to hold CONNECT and the PUBLISH header, not another JSON copy.
        step = messageStep;
        if (!length || length > UINT16_MAX - strlen(topic) - 2 ||
            !client.beginPublish(topic, length, false) ||
            client.write(reinterpret_cast<const uint8_t *>(json), length) != length ||
            !client.endPublish()) {
            return failure(Result::PublishFailed, now);
        }
        if (messageStep == PublishStep::FastPm) {
            ++stats.fastPmSent;
            stats.lastFastPmMs = now;
        } else {
            ++stats.statesSent;
            stats.lastSentMs = now;
        }
        // Never announce online before a fresh state has been written.
        if (connecting && !client.publish(availability, "online", true)) {
            step = PublishStep::Availability;
            return failure(Result::PublishFailed, now);
        }
        failed = false;
        return last = Result::Sent;
    }
};

#ifdef NAM_LOCAL_ONLY
extern Settings settings;
const Stats &statistics();
void service();
void sendMeasurement(const String &data);
void sendFastPm(const SDS011::FastPmSample &sample);
const __FlashStringHelper *status();
const __FlashStringHelper *configMessage(ConfigError error);
#endif

} // namespace LocalMqtt
