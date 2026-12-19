#include <unity.h>
#include <string>
#include "../../src/system/local_mqtt.h"

using namespace LocalMqtt;
void setUp() {}
void tearDown() {}

void test_migration_and_local_broker_validation() {
    JsonDocument doc;
    Settings config;
    config.load(doc["mqtt"].as<JsonObjectConst>());
    TEST_ASSERT_FALSE(config.enabled());
    TEST_ASSERT_FALSE(config.discovery);
    for (auto host : {"8.8.8.8", "192.168.01.2", "broker.local", "127.0.0.1"})
        TEST_ASSERT_FALSE(config.update(host, "1883", "", ""));
    for (auto port : {"", "0", "1883x", "-1", "65536", "999999999"})
        TEST_ASSERT_FALSE(config.update("192.168.0.5", port, "", ""));
    TEST_ASSERT_FALSE(config.enabled());
    TEST_ASSERT_TRUE(config.update("172.16.0.5", "65535", "", ""));
    TEST_ASSERT_EQUAL_UINT16(65535, config.port);
}

void test_credentials_stay_bound_to_destination() {
    Settings config;
    TEST_ASSERT_TRUE(config.update("10.0.0.3", "1883", "test", "secret"));
    TEST_ASSERT_TRUE(config.update("10.0.0.3", "1883", "test", ""));
    TEST_ASSERT_FALSE(config.update("10.0.0.4", "1883", "test", ""));
    TEST_ASSERT_FALSE(config.update("10.0.0.3", "1884", "test", ""));
    TEST_ASSERT_FALSE(config.update("10.0.0.3", "1883", "other", ""));
    TEST_ASSERT_FALSE(config.update("10.0.0.3", "1883", "", "secret"));
    TEST_ASSERT_FALSE(config.update("10.0.0.3", "1883", "test", std::string(97, 'a').c_str()));
    TEST_ASSERT_EQUAL_STRING("10.0.0.3", config.broker);
    TEST_ASSERT_EQUAL_STRING("secret", config.password);
    TEST_ASSERT_TRUE(config.update("", "", "", ""));
    TEST_ASSERT_FALSE(config.enabled());
    TEST_ASSERT_EQUAL_STRING("", config.password);
}

void test_private_storage_and_export() {
    Settings config;
    TEST_ASSERT_TRUE(config.update("192.168.1.7", "8881", "user", "a\\b\"c"));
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
    restored.load(doc["mqtt"].as<JsonObjectConst>());
    TEST_ASSERT_TRUE(restored.discovery);
    TEST_ASSERT_EQUAL_STRING(config.broker, restored.broker);
    TEST_ASSERT_EQUAL_UINT16(config.port, restored.port);
    TEST_ASSERT_EQUAL_STRING(config.user, restored.user);
    TEST_ASSERT_EQUAL_STRING(config.password, restored.password);
    doc["mqtt"]["host"] = "8.8.8.8";
    restored.load(doc["mqtt"].as<JsonObjectConst>());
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
        if (!retained || strcmp(payload, "online") || topic.find("/state") == std::string::npos)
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
    TEST_ASSERT_TRUE(config.update("192.168.1.3", "1883", "user", "pass"));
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
    TEST_ASSERT_TRUE(config.update("10.0.1.2", "1883", "", ""));
    client.accept = false;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "old", 3, UINT32_MAX-999) == Result::ConnectFailed);
    client.accept = true;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "old", 3, 28999) == Result::Waiting);
    TEST_ASSERT_EQUAL(1, client.attempts);
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "new", 3, 29000) == Result::Sent);
    TEST_ASSERT_EQUAL(2, client.attempts);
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
    TEST_ASSERT_TRUE(config.update("192.168.1.3", "1883", "user", "private-secret"));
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

void test_partial_discovery_stops_before_state() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.update("10.0.0.1", "1883", "", ""));
    config.discovery = true;
    client.partial = true;
    const Device device{"v1", true, true, true};
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 0, device) == Result::PublishFailed);
    TEST_ASSERT_EQUAL(0, client.configCount);
    TEST_ASSERT_EQUAL_STRING("homeassistant/device/nam_42/config", client.topic.c_str());
}

void test_failed_first_state_never_marks_online() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.update("192.168.1.3", "1883", "", ""));
    client.partial = true;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 0) == Result::PublishFailed);
    TEST_ASSERT_EQUAL(0, client.onlineCount);
    TEST_ASSERT_EQUAL(0, publisher.stats.statesSent);
}

void test_failed_online_is_retried_on_reconnect() {
    MockClient client;
    Publisher publisher;
    Settings config;
    TEST_ASSERT_TRUE(config.update("192.168.1.3", "1883", "", ""));
    client.acceptOnline = false;
    TEST_ASSERT_TRUE(publisher.publish(client, config, 1, 42, "{}", 2, 0) == Result::PublishFailed);
    TEST_ASSERT_EQUAL(1, publisher.stats.publishFailures);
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

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_migration_and_local_broker_validation);
    RUN_TEST(test_credentials_stay_bound_to_destination);
    RUN_TEST(test_private_storage_and_export);
    RUN_TEST(test_stream_full_measurements_and_reuse_connection);
    RUN_TEST(test_broker_failure_and_retry_across_millis_wrap);
    RUN_TEST(test_discovery_on_connection_and_reconnect);
    RUN_TEST(test_discovery_for_registered_sensors_only);
    RUN_TEST(test_partial_discovery_stops_before_state);
    RUN_TEST(test_failed_first_state_never_marks_online);
    RUN_TEST(test_failed_online_is_retried_on_reconnect);
    RUN_TEST(test_expiry_tracks_interval);
    return UNITY_END();
}
