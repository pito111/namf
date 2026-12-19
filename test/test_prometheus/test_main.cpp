#include <unity.h>
#include <string>
#include "../../src/system/prometheus.h"

void setUp() {}
void tearDown() {}

static std::string render(const char *input) {
    JsonDocument doc;
    if (deserializeJson(doc, input)) return "invalid fixture";
    std::string out;
    appendPrometheusSamples(out, std::string("node=\"test\""), doc.as<JsonArrayConst>());
    return out;
}

void test_last_sample_is_exported_once() {
    const auto out = render(R"([{"value_type":"SDS_P1","value":"2.20"},{"value_type":"signal","value":"-46"}])");
    TEST_ASSERT_EQUAL_STRING("SDS_P1{node=\"test\"} 2.20\nsignal{node=\"test\"} -46\n", out.c_str());
}

void test_single_sample() {
    const auto out = render(R"([{"value_type":"signal","value":"-50"}])");
    TEST_ASSERT_EQUAL_STRING("signal{node=\"test\"} -50\n", out.c_str());
}

void test_empty_and_incomplete_samples() {
    TEST_ASSERT_TRUE(render("[]").empty());
    TEST_ASSERT_TRUE(render(R"([{},{"value":"1"},{"value_type":"signal"}])").empty());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_last_sample_is_exported_once);
    RUN_TEST(test_single_sample);
    RUN_TEST(test_empty_and_incomplete_samples);
    return UNITY_END();
}
