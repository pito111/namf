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

void sendMeasurement(const String &data) {
    if (!settings.enabled() || !WiFi.isConnected()) return;
    IPAddress address;
    if (!isPrivateIPv4(settings.broker) || !address.fromString(settings.broker)) return;
    socketClient.setTimeout(500);
    const Device device{SOFTWARE_VERSION, scheduler.isRegistered(SimpleScheduler::SDS011),
                        scheduler.isRegistered(SimpleScheduler::HECA),
                        scheduler.isRegistered(SimpleScheduler::BME280),
                        static_cast<uint32_t>(cfg::sending_intervall_ms)};
    const auto result = publisher.publish(client, settings, address, ESP.getChipId(),
                                          data.c_str(), data.length(), millis(), device);
    // A partial PUBLISH must never be followed by another packet on this stream.
    if (result == Result::PublishFailed || result == Result::ConnectFailed)
        socketClient.abort();
}

const __FlashStringHelper *status() {
    if (!settings.enabled()) return F("Disabled");
    switch (publisher.last) {
        case Result::NoWifi: return WiFi.isConnected() ? F("Waiting for measurement") : F("Wi-Fi offline");
        case Result::ConnectFailed: return F("Connection failed");
        case Result::PublishFailed: return F("Publish failed");
        case Result::Waiting: return F("Waiting to retry");
        case Result::Sent: return client.connected() ? F("Connected") : F("Disconnected");
        default: return F("Waiting for measurement");
    }
}
} // namespace LocalMqtt
#endif
