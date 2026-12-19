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
    std::string topic, id, body, username;
    bool connected() { return online; }
    void setServer(int, unsigned value) { port = value; }
    void setSocketTimeout(unsigned value) { timeout = value; }
    bool connect(const char *name, const char *user, const char *) {
        ++attempts;
        id = name;
        username = user ? user : "";
        online = accept;
        return online;
    }
    bool beginPublish(const char *name, unsigned size, bool retained) {
        topic = name;
        length = size;
        retain = retained;
        return true;
    }
    size_t write(const uint8_t *data, size_t size) {
        body.assign(reinterpret_cast<const char *>(data), size);
        return partial ? size - 1 : size;
    }
    bool endPublish() { return true; }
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
    TEST_ASSERT_EQUAL(1883, client.port);
    TEST_ASSERT_EQUAL_STRING("nam-1234567", client.id.c_str());
    TEST_ASSERT_EQUAL_STRING("user", client.username.c_str());
    TEST_ASSERT_EQUAL_STRING("nam/1234567/state", client.topic.c_str());
    TEST_ASSERT_EQUAL(body.size(), client.length);
    TEST_ASSERT_EQUAL_STRING(body.c_str(), client.body.c_str());
    TEST_ASSERT_FALSE(client.retain);
    client.partial = true;
    TEST_ASSERT_TRUE(send() == Result::PublishFailed);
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
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_migration_and_local_broker_validation);
    RUN_TEST(test_credentials_stay_bound_to_destination);
    RUN_TEST(test_private_storage_and_export);
    RUN_TEST(test_stream_full_measurements_and_reuse_connection);
    RUN_TEST(test_broker_failure_and_retry_across_millis_wrap);
    return UNITY_END();
}
