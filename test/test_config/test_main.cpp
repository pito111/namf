#include <unity.h>
#include <fstream>
#include <string>
#include "../../src/system/config_input.h"
#include "../../src/system/home_profile.h"

void setUp() {}
void tearDown() {}

void test_namf47_saved_config() {
    std::ifstream input("test/test_config/namf47.json");
    TEST_ASSERT_TRUE(input.good());
    JsonDocument doc;
    TEST_ASSERT_TRUE(ConfigInput::read(doc, input, false));
    TEST_ASSERT_EQUAL_STRING("fixture-only", doc["wlanssid"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("dummy-wifi", doc["wlanpwd"].as<const char *>());
    TEST_ASSERT_TRUE(ConfigInput::flag(doc["www_basicauth_enabled"]));
    TEST_ASSERT_EQUAL_UINT32(60000, doc["sending_intervall_ms"].as<uint32_t>());
    for (auto key : {"has_display", "has_lcd1602", "has_lcd2004", "has_ledbar_32"}) {
        TEST_ASSERT_FALSE(ConfigInput::flag(doc[key], true));
    }
    const JsonObject sensors = doc["sensors"];
    for (auto key : {"SDS011", "HECA", "BME280"}) {
        TEST_ASSERT_TRUE(ConfigInput::flag(sensors[key]["e"]));
        TEST_ASSERT_FALSE(ConfigInput::flag(sensors[key]["d"]));
    }
    TEST_ASSERT_EQUAL(17000, sensors["SDS011"]["w"].as<int>());
    TEST_ASSERT_EQUAL(6000, sensors["SDS011"]["r"].as<int>());
    TEST_ASSERT_EQUAL(65, sensors["HECA"]["s"].as<int>());
    TEST_ASSERT_EQUAL(61, sensors["HECA"]["c"].as<int>());
    TEST_ASSERT_FALSE(ConfigInput::flag(sensors["NTW_WTD"]["e"]));
    TEST_ASSERT_TRUE(ConfigInput::flag(doc["send2influx"]));
    TEST_ASSERT_TRUE(ConfigInput::flag(doc["auto_update"]));
    TEST_ASSERT_TRUE(ConfigInput::flag(doc["send_diag"]));
    // These are the same immutable output flags used by the home build.
    static_assert(!cfg::send2influx && !cfg::auto_update && !cfg::send_diag &&
                  !cfg::send2dusti && !cfg::send2madavi && !cfg::send2custom &&
                  !cfg::send2fsapp && !cfg::send2aqi && !cfg::send2sensemap &&
                  !cfg::send2lora, "External output enabled");
}

void test_masked_export_versus_flash() {
    const std::string input = R"({"SOFTWARE_VERSION":"NAMF-47","wlanpwd":"****","fbpwd":"****","fs_pwd":"****","www_password":"dummy"})";
    JsonDocument doc;
    TEST_ASSERT_TRUE(ConfigInput::read(doc, input, true));
    for (auto key : {"wlanpwd", "fbpwd", "fs_pwd"}) TEST_ASSERT_TRUE(doc[key].isUnbound());
    TEST_ASSERT_EQUAL_STRING("dummy", doc["www_password"].as<const char *>());
    TEST_ASSERT_TRUE(ConfigInput::read(doc, input, false));
    TEST_ASSERT_EQUAL_STRING("****", doc["fs_pwd"].as<const char *>());
}

void test_legacy_flags_and_interval() {
    const std::string input = R"({"sending_intervall_ms":75000,"flags":[true,1,"1","true",false,0,"0","false"]})";
    JsonDocument doc;
    TEST_ASSERT_TRUE(ConfigInput::read(doc, input, true));
    TEST_ASSERT_EQUAL_UINT32(75000, doc["sending_intervall_ms"].as<uint32_t>());
    for (int i = 0; i < 8; ++i) {
        TEST_ASSERT_EQUAL(i < 4, ConfigInput::flag(doc["flags"][i], i >= 4));
    }
    TEST_ASSERT_TRUE(ConfigInput::flag(doc["missing"], true));
}

void test_invalid_config() {
    JsonDocument doc;
    for (const char *input : {"{", "[]", "{}", R"({"sensors":[]})", R"({"sensors":{"HECA":"bad"}})",
                              R"({"sending_intervall_ms":"oops"})",
                              R"({"sending_intervall_ms":-1})", R"({"sending_intervall_ms":"4294967296"})",
                              R"({"sending_intervall_ms":0})"}) {
        TEST_ASSERT_FALSE_MESSAGE(ConfigInput::read(doc, input, true), input);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_namf47_saved_config);
    RUN_TEST(test_masked_export_versus_flash);
    RUN_TEST(test_legacy_flags_and_interval);
    RUN_TEST(test_invalid_config);
    return UNITY_END();
}
