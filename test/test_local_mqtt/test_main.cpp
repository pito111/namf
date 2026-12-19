#include <unity.h>
#include <string>
#include "../../src/system/local_mqtt.h"

using namespace LocalMqtt;
void setUp() {}
void tearDown() {}

void test_migration_and_local_broker_validation() {
    JsonDocument doc;
    Settings config;
    config.load(doc.as<JsonObjectConst>());
    TEST_ASSERT_FALSE(config.enabled());
    TEST_ASSERT_FALSE(config.discovery);
    for (auto host : {"8.8.8.8", "192.168.01.2", "broker.local", "127.0.0.1"})
        TEST_ASSERT_TRUE(config.apply({host, "1883", "", "", true, false, false}) != ConfigError::None);
    for (auto port : {"", "0", "1883x", "-1", "65536", "999999999"})
        TEST_ASSERT_TRUE(config.apply({"192.168.0.5", port, "", "", true, false, false}) != ConfigError::None);
    TEST_ASSERT_FALSE(config.enabled());
    TEST_ASSERT_TRUE(config.apply({"172.16.0.5", "65535", "", "", true, false, false}) == ConfigError::None);
    TEST_ASSERT_EQUAL_UINT16(65535, config.port);
}

void test_credentials_stay_bound_to_destination() {
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.0.3", "1883", "test", "secret", true, false, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.3", "1883", "test", "", true, false, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.4", "1883", "test", "", true, false, false}) != ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.3", "1884", "test", "", true, false, false}) != ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.3", "1883", "other", "", true, false, false}) != ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.3", "1883", "", "secret", true, false, false}) != ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.3", "1883", "test", std::string(97, 'a').c_str(), true, false, false}) != ConfigError::None);
    TEST_ASSERT_EQUAL_STRING("10.0.0.3", config.broker);
    TEST_ASSERT_EQUAL_STRING("secret", config.password);
    TEST_ASSERT_TRUE(config.apply({"", "", "", "", false, false, true}) == ConfigError::None);
    TEST_ASSERT_FALSE(config.enabled());
    TEST_ASSERT_EQUAL_STRING("", config.password);
}

void test_private_storage_and_export() {
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"192.168.1.7", "8881", "user", "a\\b\"c", true, false, false}) == ConfigError::None);
    config.discovery = true;
    std::string out;
    config.appendToConfig(out, true);
    TEST_ASSERT_TRUE(out.empty());
    out = R"({"existing":true,)";
    config.appendToConfig(out, false);
    out += "\"local_ntp\":\"\"}";
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, out));
    TEST_ASSERT_TRUE(doc["existing"].as<bool>());
    Settings restored;
    restored.load(doc.as<JsonObjectConst>());
    TEST_ASSERT_TRUE(restored.discovery);
    TEST_ASSERT_EQUAL_STRING(config.broker, restored.broker);
    TEST_ASSERT_EQUAL_UINT16(config.port, restored.port);
    TEST_ASSERT_EQUAL_STRING(config.user, restored.user);
    TEST_ASSERT_EQUAL_STRING(config.password, restored.password);
    doc["mqtt"]["host"] = "8.8.8.8";
    restored.load(doc.as<JsonObjectConst>());
    TEST_ASSERT_FALSE(restored.enabled());
}

struct MockClient {
    bool online = false, accept = true, partial = false, retain = true;
    unsigned attempts = 0, timeout = 0, length = 0, port = 0;
    std::string topic, id, body, username, configTopic, configBody;
    unsigned configCount = 0, onlineCount = 0;
    std::string willTopic, willPayload, onlineTopic;
    bool retainedWill = false, acceptOnline = true;
    bool connected() { return online; }
    int state() const { return online ? 0 : 5; }
    void setServer(int, unsigned value) { port = value; }
    void setSocketTimeout(unsigned value) { timeout = value; }
    bool connect(const char *name, const char *user, const char *, const char *topic,
                 unsigned qos, bool retained, const char *payload) {
        willTopic = topic;
        willPayload = payload;
        retainedWill = retained && qos == 0;
        ++attempts;
        id = name;
        username = user ? user : "";
        online = accept;
        return online;
    }
    bool publish(const char *name, const char *payload, bool retained) {
        if (!retained || strcmp(payload, "online") ||
            (topic.find("/state") == std::string::npos && topic.find("/pm") == std::string::npos))
            return false;
        ++onlineCount;
        onlineTopic = name;
        return acceptOnline;
    }
    bool beginPublish(const char *name, unsigned size, bool retained) {
        body.clear();
        topic = name;
        length = size;
        retain = retained;
        return true;
    }
    size_t write(const uint8_t *data, size_t size) {
        body.append(reinterpret_cast<const char *>(data), size);
        return partial ? size - 1 : size;
    }
    bool endPublish() {
        if (body.size() != length) return false;
        if (retain && topic.find("homeassistant/") == 0) {
            configBody = body;
            configTopic = topic;
            ++configCount;
        }
        return true;
    }
};

void test_stream_full_measurements_and_reuse_connection() {
    MockClient client;
    Publisher publisher;
    Settings config;
    const std::string body = "{\"samples\":\"" + std::string(800, '2') + "\"}";
    auto send = [&]() {return publisher.publish(client, config, 1, 1234567, body.c_str(), body.size(), 0);};
    TEST_ASSERT_TRUE(send() == Result::Disabled);
    TEST_ASSERT_EQUAL(0, client.attempts);
    TEST_ASSERT_TRUE(config.apply({"192.168.1.3", "1883", "user", "pass", true, false, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(send() == Result::Sent);
    TEST_ASSERT_TRUE(send() == Result::Sent);
    TEST_ASSERT_EQUAL(1, client.attempts);
    TEST_ASSERT_EQUAL(1, client.timeout);
    TEST_ASSERT_EQUAL(1, client.onlineCount);
    TEST_ASSERT_EQUAL_STRING("nam/1234567/availability", client.willTopic.c_str());
    TEST_ASSERT_EQUAL_STRING("offline", client.willPayload.c_str());
    TEST_ASSERT_TRUE(client.retainedWill);
    TEST_ASSERT_EQUAL_STRING(client.willTopic.c_str(), client.onlineTopic.c_str());
    TEST_ASSERT_EQUAL(1883, client.port);
    TEST_ASSERT_EQUAL_STRING("nam-1234567", client.id.c_str());
    TEST_ASSERT_EQUAL_STRING("user", client.username.c_str());
    TEST_ASSERT_EQUAL_STRING("nam/1234567/state", client.topic.c_str());
    TEST_ASSERT_EQUAL(body.size(), client.length);
    TEST_ASSERT_EQUAL_STRING(body.c_str(), client.body.c_str());
    TEST_ASSERT_FALSE(client.retain);
    TEST_ASSERT_EQUAL(0, client.configCount);
    client.partial = true;
    TEST_ASSERT_TRUE(send() == Result::PublishFailed);
    TEST_ASSERT_EQUAL(2, publisher.stats.statesSent);
    TEST_ASSERT_EQUAL(1, publisher.stats.publishFailures);
}

void test_broker_failure_and_retry_across_millis_wrap() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.1.2", "1883", "", "", true, false, false}) == ConfigError::None);
    client.accept = false;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "old", 3, UINT32_MAX-999) == Result::ConnectFailed);
    TEST_ASSERT_EQUAL(5, publisher.connectCode);
    client.accept = true;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "old", 3, 28999) == Result::Waiting);
    TEST_ASSERT_EQUAL(1, client.attempts);
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "new", 3, 29000) == Result::Sent);
    TEST_ASSERT_EQUAL(2, client.attempts);
    TEST_ASSERT_EQUAL(0, publisher.connectCode);
    TEST_ASSERT_EQUAL_STRING("new", client.body.c_str());
    TEST_ASSERT_EQUAL(1, publisher.stats.connections);
    TEST_ASSERT_EQUAL(1, publisher.stats.connectFailures);
    TEST_ASSERT_EQUAL(1, publisher.stats.statesSent);
    TEST_ASSERT_EQUAL(29000, publisher.stats.lastSentMs);
}

void test_discovery_on_connection_and_reconnect() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"192.168.1.3", "1883", "user", "private-secret", true, false, false}) == ConfigError::None);
    config.discovery = true;
    const Device device{"test-fw", true, true, true};
    auto send = [&]() {return publisher.publish(client, config, 1, 1234567, "{}", 2, 0, device);};
    TEST_ASSERT_TRUE(send() == Result::Sent);
    TEST_ASSERT_TRUE(send() == Result::Sent);
    TEST_ASSERT_EQUAL(1, client.configCount);
    TEST_ASSERT_EQUAL_STRING("homeassistant/device/nam_1234567/config", client.configTopic.c_str());
    TEST_ASSERT_EQUAL_STRING("nam/1234567/state", client.topic.c_str());
    TEST_ASSERT_TRUE(client.configBody.find("private-secret") == std::string::npos);
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, client.configBody));
    TEST_ASSERT_EQUAL_STRING("nam_1234567", doc["device"]["identifiers"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("test-fw", doc["device"]["sw_version"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("nam/1234567/state", doc["state_topic"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("nam/1234567/availability", doc["availability_topic"].as<const char *>());
    auto components = doc["components"].as<JsonObjectConst>();
    TEST_ASSERT_EQUAL(11, components.size());
    TEST_ASSERT_EQUAL_STRING("pm25", components["SDS_P2"]["device_class"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("Pa", components["BME280_pressure"]["unit_of_measurement"].as<const char *>());
    for (JsonPairConst field : components) {
        TEST_ASSERT_EQUAL(180, field.value()["expire_after"].as<int>());
        const auto id = std::string("nam_1234567_") + field.key().c_str();
        TEST_ASSERT_EQUAL_STRING(id.c_str(), field.value()["unique_id"].as<const char *>());
        TEST_ASSERT_NOT_NULL(strstr(field.value()["value_template"].as<const char *>(), field.key().c_str()));
    }
    client.online = false;
    TEST_ASSERT_TRUE(send() == Result::Sent);
    TEST_ASSERT_EQUAL(2, client.configCount);
    TEST_ASSERT_EQUAL(2, client.onlineCount);
}

void test_discovery_for_registered_sensors_only() {
    JsonDocument doc;
    TEST_ASSERT_TRUE(discoveryPayload(doc, 42, {"v1", true, false, false}));
    TEST_ASSERT_EQUAL(3, doc["components"].size());
    TEST_ASSERT_FALSE(doc["components"]["signal"].isNull());
    TEST_ASSERT_TRUE(doc["components"]["HECA_dc"].isNull());
}

void test_fast_pm_buffer_accepts_only_fresh_valid_frames() {
    SDS011::FastPmBuffer buffer;
    SDS011::FastPmSample sample{};
    buffer.reset(UINT32_MAX - 1000);
    TEST_ASSERT_FALSE(buffer.take(0, sample));
    TEST_ASSERT_FALSE(buffer.add(34, 12, UINT32_MAX-1001));
    TEST_ASSERT_FALSE(buffer.add(-1, 23, 0));
    TEST_ASSERT_FALSE(buffer.add(10000, 23, 0));
    TEST_ASSERT_FALSE(buffer.stalled(8998));
    TEST_ASSERT_TRUE(buffer.stalled(8999));
    TEST_ASSERT_TRUE(buffer.add(34, 12, 10000));
    TEST_ASSERT_TRUE(buffer.add(49, 25, 11000));
    TEST_ASSERT_TRUE(buffer.take(11010, sample));
    TEST_ASSERT_EQUAL(49, sample.pm10);
    TEST_ASSERT_EQUAL(25, sample.pm25);
    TEST_ASSERT_EQUAL(11000, sample.receivedMs);
    TEST_ASSERT_FALSE(buffer.take(11011, sample));
    TEST_ASSERT_TRUE(buffer.add(0, 0, 12000));
    TEST_ASSERT_FALSE(buffer.take(14001, sample));
    buffer.reset(UINT32_MAX-101);
    TEST_ASSERT_TRUE(buffer.add(5, 2, UINT32_MAX-100));
    TEST_ASSERT_TRUE(buffer.take(200, sample));
    buffer.reset(201);
    TEST_ASSERT_FALSE(buffer.take(202, sample));
}

void test_fast_pm_mode_migrates_and_survives_pause() {
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "u", "p", true, true, false}) == ConfigError::None);
    TEST_ASSERT_FALSE(config.fastPmEnabled());
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "u", "", true, true, false, true}) == ConfigError::None);
    TEST_ASSERT_TRUE(config.fastPmEnabled());
    TEST_ASSERT_TRUE(config.apply({"", "", "", "", false, false, false}) == ConfigError::None);
    TEST_ASSERT_FALSE(config.fastPmEnabled());
    TEST_ASSERT_TRUE(config.fastPm);
    std::string out = "{";
    config.appendToConfig(out, false);
    out += "\"dummy\":true}";
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, out));
    Settings migrated;
    migrated.load(doc.as<JsonObjectConst>());
    TEST_ASSERT_FALSE(migrated.fastPmEnabled());
    TEST_ASSERT_TRUE(migrated.fastPm);
    TEST_ASSERT_TRUE(migrated.apply({"10.0.0.1", "1883", "u", "", true, true, false, true}) == ConfigError::None);
    TEST_ASSERT_TRUE(migrated.fastPmEnabled());
    TEST_ASSERT_TRUE(migrated.apply({"", "", "", "", false, false, true}) == ConfigError::None);
    TEST_ASSERT_FALSE(migrated.fastPm);
}

void test_fast_pm_keeps_entity_ids_and_splits_topics() {
    JsonDocument doc;
    TEST_ASSERT_TRUE(discoveryPayload(doc, 42, {"v1", true, true, true, 60000, true}));
    TEST_ASSERT_TRUE(doc["state_topic"].isNull());
    auto components = doc["components"].as<JsonObjectConst>();
    TEST_ASSERT_EQUAL(11, components.size());
    for (JsonPairConst field : components) {
        const auto id = std::string("nam_42_") + field.key().c_str();
        TEST_ASSERT_EQUAL_STRING(id.c_str(), field.value()["unique_id"].as<const char *>());
        const bool pm = field.key() == "SDS_P1" || field.key() == "SDS_P2";
        TEST_ASSERT_EQUAL_STRING(pm ? "nam/42/pm" : "nam/42/state", field.value()["state_topic"].as<const char *>());
        TEST_ASSERT_EQUAL(pm ? 10 : 180, field.value()["expire_after"].as<int>());
        TEST_ASSERT_EQUAL(pm, field.value()["force_update"] | false);
    }
    TEST_ASSERT_NOT_NULL(strstr(components["SDS_P1"]["value_template"].as<const char *>(), "value_json.pm10"));
    TEST_ASSERT_NOT_NULL(strstr(components["SDS_P2"]["value_template"].as<const char *>(), "value_json.pm25"));
}

void test_fast_pm_publishes_with_same_connection_and_recovers_quickly() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "", "", true, true, false, true}) == ConfigError::None);
    const Device device{"v1", true, true, true, 60000, true};
    auto send = [&](uint32_t t, uint16_t pm10) {
        return publisher.publishFastPm(client, config, 1, 42, {pm10, 12, t}, t, device);
    };
    TEST_ASSERT_TRUE(send(1000, 34) == Result::Sent);
    TEST_ASSERT_EQUAL_STRING("nam/42/pm", client.topic.c_str());
    TEST_ASSERT_EQUAL_STRING("{\"pm10\":3.4,\"pm25\":1.2,\"sample_ms\":1000}", client.body.c_str());
    TEST_ASSERT_FALSE(client.retain);
    TEST_ASSERT_EQUAL(1, client.onlineCount);
    TEST_ASSERT_EQUAL(1, client.configCount);
    TEST_ASSERT_TRUE(send(2000, 37) == Result::Sent);
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 2001, device) == Result::Sent);
    TEST_ASSERT_EQUAL(1, client.attempts);
    TEST_ASSERT_EQUAL(2, publisher.stats.fastPmSent);
    TEST_ASSERT_EQUAL(1, publisher.stats.statesSent);
    client.online = false;
    client.accept = false;
    TEST_ASSERT_TRUE(send(3000, 40) == Result::ConnectFailed);
    client.accept = true;
    TEST_ASSERT_TRUE(send(7999, 50) == Result::Waiting);
    TEST_ASSERT_TRUE(send(8000, 60) == Result::Sent);
    TEST_ASSERT_EQUAL_STRING("{\"pm10\":6.0,\"pm25\":1.2,\"sample_ms\":8000}", client.body.c_str());
    TEST_ASSERT_EQUAL(3, publisher.stats.fastPmSent);
    TEST_ASSERT_EQUAL(8000, publisher.stats.lastFastPmMs);
    config.fastPm = false;
    TEST_ASSERT_TRUE(send(9000, 70) == Result::Disabled);
}

void test_partial_discovery_stops_before_state() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "", "", true, false, false}) == ConfigError::None);
    config.discovery = true;
    client.partial = true;
    const Device device{"v1", true, true, true};
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 0, device) == Result::PublishFailed);
    TEST_ASSERT_EQUAL(0, client.configCount);
    TEST_ASSERT_TRUE(publisher.step == PublishStep::Discovery);
    TEST_ASSERT_EQUAL_STRING("homeassistant/device/nam_42/config", client.topic.c_str());
}

void test_failed_first_state_never_marks_online() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"192.168.1.3", "1883", "", "", true, false, false}) == ConfigError::None);
    client.partial = true;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 0) == Result::PublishFailed);
    TEST_ASSERT_TRUE(publisher.step == PublishStep::Measurement);
    TEST_ASSERT_EQUAL(0, client.onlineCount);
    TEST_ASSERT_EQUAL(0, publisher.stats.statesSent);
}

void test_failed_online_is_retried_on_reconnect() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"192.168.1.3", "1883", "", "", true, false, false}) == ConfigError::None);
    client.acceptOnline = false;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 0) == Result::PublishFailed);
    TEST_ASSERT_EQUAL(1, publisher.stats.publishFailures);
    TEST_ASSERT_TRUE(publisher.step == PublishStep::Availability);
    client.online = false;
    client.acceptOnline = true;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 60000) == Result::Sent);
    TEST_ASSERT_EQUAL(2, client.onlineCount);
    TEST_ASSERT_EQUAL(2, publisher.stats.connections);
}

void test_expiry_tracks_interval() {
    JsonDocument doc;
    TEST_ASSERT_TRUE(discoveryPayload(doc, 42, {"v1", false, false, false, 120001}));
    TEST_ASSERT_EQUAL(363, doc["components"]["signal"]["expire_after"].as<int>());
    doc.clear();
    TEST_ASSERT_TRUE(discoveryPayload(doc, 42, {"v1", false, false, false, 5000}));
    TEST_ASSERT_EQUAL(90, doc["components"]["signal"]["expire_after"].as<int>());
}

void test_existing_mqtt_config_remains_active() {
    JsonDocument doc;
    const char *old = R"({"mqtt":{"host":"10.1.2.3","port":1883,"discovery":true,"user":"nam","password":"fixture"}})";
    TEST_ASSERT_FALSE(deserializeJson(doc, old));
    Settings config;
    config.load(doc.as<JsonObjectConst>());
    TEST_ASSERT_TRUE(config.enabled());
    TEST_ASSERT_TRUE(config.discovery);
    TEST_ASSERT_EQUAL_STRING("fixture", config.password);
    TEST_ASSERT_TRUE(config.apply({"10.1.2.3", "1883", "nam", "", true, false, false}) == ConfigError::None);
    TEST_ASSERT_FALSE(config.discovery);
    TEST_ASSERT_EQUAL_STRING("fixture", config.password);
}

void test_pausing_keeps_credentials_and_preference_private_across_reboot() {
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"192.168.3.8", "1884", "nam", "secret", true, true, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"", "", "", "", false, false, false}) == ConfigError::None);
    TEST_ASSERT_FALSE(config.enabled());
    std::string out;
    config.appendToConfig(out, true);
    TEST_ASSERT_TRUE(out.empty());
    out = "{";
    config.appendToConfig(out, false);
    out += "\"existing\":true}";
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, out));
    // The previous release only checks this key when deciding to connect.
    TEST_ASSERT_TRUE(doc["mqtt"].isUnbound());
    Settings restored;
    restored.load(doc.as<JsonObjectConst>());
    TEST_ASSERT_TRUE(restored.configured());
    TEST_ASSERT_FALSE(restored.enabled());
    TEST_ASSERT_TRUE(restored.discovery);
    TEST_ASSERT_EQUAL_STRING("secret", restored.password);
    MockClient client;
    Publisher publisher;
    TEST_ASSERT_TRUE(publisher.publish(client, restored, 1, 42, "{}", 2, 0) == Result::Disabled);
    TEST_ASSERT_EQUAL(0, client.attempts);
    TEST_ASSERT_TRUE(restored.apply({"192.168.3.8", "1884", "nam", "", true, true, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(restored.enabled());
    TEST_ASSERT_TRUE(restored.discovery);
    TEST_ASSERT_EQUAL_STRING("secret", restored.password);
}

void test_forget_requires_disabled_publishing_and_removes_config() {
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "nam", "secret", true, true, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"", "", "", "", true, false, true}) == ConfigError::ForgetWhileEnabled);
    TEST_ASSERT_TRUE(config.enabled());
    TEST_ASSERT_TRUE(config.apply({"", "", "", "", false, false, true}) == ConfigError::None);
    TEST_ASSERT_FALSE(config.configured());
    TEST_ASSERT_FALSE(config.discovery);
    TEST_ASSERT_EQUAL_STRING("", config.user);
    TEST_ASSERT_EQUAL_STRING("", config.password);
    std::string out;
    config.appendToConfig(out, false);
    TEST_ASSERT_TRUE(out.empty());
}

void test_form_reports_specific_errors_without_changing_saved_settings() {
    Settings config;
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "nam", "secret", true, true, false}) == ConfigError::None);
    TEST_ASSERT_TRUE(config.apply({"", "", "", "", false, true, false}) == ConfigError::DiscoveryWhileDisabled);
    TEST_ASSERT_TRUE(config.apply({"", "1883", "", "", true, true, false}) == ConfigError::MissingBroker);
    TEST_ASSERT_TRUE(config.apply({"8.8.8.8", "1883", "", "", true, false, false}) == ConfigError::InvalidBroker);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "0", "", "", true, false, false}) == ConfigError::InvalidPort);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.1", "1883", "", "abc", true, false, false}) == ConfigError::MissingUser);
    TEST_ASSERT_TRUE(config.apply({"10.0.0.2", "1883", "nam", "", true, false, false}) == ConfigError::MissingPassword);
    TEST_ASSERT_TRUE(config.enabled());
    TEST_ASSERT_TRUE(config.discovery);
    TEST_ASSERT_EQUAL_STRING("10.0.0.1", config.broker);
    TEST_ASSERT_EQUAL_STRING("secret", config.password);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_migration_and_local_broker_validation);
    RUN_TEST(test_credentials_stay_bound_to_destination);
    RUN_TEST(test_private_storage_and_export);
    RUN_TEST(test_stream_full_measurements_and_reuse_connection);
    RUN_TEST(test_broker_failure_and_retry_across_millis_wrap);
    RUN_TEST(test_discovery_on_connection_and_reconnect);
    RUN_TEST(test_discovery_for_registered_sensors_only);
    RUN_TEST(test_fast_pm_buffer_accepts_only_fresh_valid_frames);
    RUN_TEST(test_fast_pm_mode_migrates_and_survives_pause);
    RUN_TEST(test_fast_pm_keeps_entity_ids_and_splits_topics);
    RUN_TEST(test_fast_pm_publishes_with_same_connection_and_recovers_quickly);
    RUN_TEST(test_partial_discovery_stops_before_state);
    RUN_TEST(test_failed_first_state_never_marks_online);
    RUN_TEST(test_failed_online_is_retried_on_reconnect);
    RUN_TEST(test_expiry_tracks_interval);
    RUN_TEST(test_existing_mqtt_config_remains_active);
    RUN_TEST(test_pausing_keeps_credentials_and_preference_private_across_reboot);
    RUN_TEST(test_forget_requires_disabled_publishing_and_removes_config);
    RUN_TEST(test_form_reports_specific_errors_without_changing_saved_settings);
    return UNITY_END();
}
