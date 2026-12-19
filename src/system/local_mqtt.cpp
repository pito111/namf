#ifdef NAM_LOCAL_ONLY
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include "local_mqtt.h"
#include "variables.h"

namespace LocalMqtt {
Settings settings;
static Publisher publisher;
static WiFiClient socketClient;
static PubSubClient client(socketClient);

const Stats &statistics() { return publisher.stats; }

void service() {
    if (!settings.enabled()) return;
    if (!WiFi.isConnected()) {
        if (socketClient.connected()) socketClient.abort();
        publisher.last = Result::NoWifi;
        return;
    }
    if (client.connected()) client.loop();
}

static bool brokerAddress(IPAddress &address) {
    if (!settings.enabled() || !WiFi.isConnected() ||
        !isPrivateIPv4(settings.broker) || !address.fromString(settings.broker)) return false;
    socketClient.setTimeout(500);
    return true;
}

static Device deviceInfo() {
    const bool sds = scheduler.isRegistered(SimpleScheduler::SDS011);
    return {SOFTWARE_VERSION, sds, scheduler.isRegistered(SimpleScheduler::HECA),
            scheduler.isRegistered(SimpleScheduler::BME280),
            static_cast<uint32_t>(cfg::sending_intervall_ms), sds && settings.fastPmEnabled()};
}

static void finishPublish(Result result) {
    // A partial PUBLISH must never be followed by another packet on this stream.
    if (result == Result::PublishFailed || result == Result::ConnectFailed)
        socketClient.abort();
}

void sendMeasurement(const String &data) {
    IPAddress address;
    if (!brokerAddress(address)) return;
    finishPublish(publisher.publish(client, settings, address, ESP.getChipId(),
                                   data.c_str(), data.length(), millis(), deviceInfo()));
}

void sendFastPm(const SDS011::FastPmSample &sample) {
    IPAddress address;
    if (!settings.fastPmEnabled() || !brokerAddress(address)) return;
    finishPublish(publisher.publishFastPm(client, settings, address, ESP.getChipId(),
                                         sample, millis(), deviceInfo()));
}

const __FlashStringHelper *configMessage(ConfigError error) {
    switch (error) {
        case ConfigError::MissingBroker: return F("Enter the broker's private IPv4 address or turn off MQTT.");
        case ConfigError::InvalidBroker: return F("Enter a private IPv4 address such as 192.168.1.10 without a URL or port.");
        case ConfigError::InvalidPort: return F("Enter an MQTT port from 1 to 65535.");
        case ConfigError::UserLength: return F("Use at most 48 bytes for the MQTT username.");
        case ConfigError::PasswordLength: return F("Use at most 96 bytes for the MQTT password.");
        case ConfigError::MissingUser: return F("Enter the MQTT username for this password.");
        case ConfigError::MissingPassword: return F("Enter the MQTT password for this broker, port and username.");
        case ConfigError::ForgetWhileEnabled: return F("Turn off MQTT before removing the saved broker.");
        case ConfigError::DiscoveryWhileDisabled: return F("Enable MQTT before turning on Home Assistant discovery.");
        default: return F("Check the MQTT settings.");
    }
}

static const __FlashStringHelper *connectionError(int code) {
    switch (code) {
        case MQTT_CONNECTION_TIMEOUT: return F("Broker timed out. Check the address and port.");
        case MQTT_CONNECTION_LOST: return F("Broker connection lost. Waiting to reconnect.");
        case MQTT_CONNECT_FAILED: return F("Cannot reach broker. Check the address, port and LAN access.");
        case MQTT_CONNECT_BAD_PROTOCOL: return F("Broker rejected MQTT 3.1.1.");
        case MQTT_CONNECT_BAD_CLIENT_ID: return F("Broker rejected the device's client ID.");
        case MQTT_CONNECT_UNAVAILABLE: return F("Broker unavailable. Check the MQTT service.");
        case MQTT_CONNECT_BAD_CREDENTIALS: return F("Broker rejected the username or password.");
        case MQTT_CONNECT_UNAUTHORIZED: return F("Access denied. Check credentials and topic permissions.");
        default: return F("Connection failed. Check the broker log.");
    }
}

const __FlashStringHelper *status() {
    if (!settings.enabled()) return settings.configured() ? F("Paused") : F("Disabled");
    if (!WiFi.isConnected()) return F("Wi-Fi offline");
    switch (publisher.last) {
        case Result::ConnectFailed: return connectionError(publisher.connectCode);
        case Result::PublishFailed:
            if (publisher.step == PublishStep::Discovery) return F("Could not send discovery configuration.");
            if (publisher.step == PublishStep::Availability) return F("Could not send availability.");
            if (publisher.step == PublishStep::FastPm) return F("Could not send fast PM measurement.");
            return F("Could not send measurement.");
        case Result::Waiting: return F("Waiting to retry");
        case Result::Sent: return client.connected() ? F("Connected") : F("Disconnected. Waiting for the next measurement.");
        default: return settings.fastPmEnabled() ? F("Waiting for the first fresh measurement")
                                                 : F("Waiting for the first measurement");
    }
}
} // namespace LocalMqtt
#endif
