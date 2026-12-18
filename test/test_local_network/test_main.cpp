#include <unity.h>
#include <testable.h>

void setUp() {}
void tearDown() {}

void test_private_networks() {
    const char *allowed[] = {
        "10.0.0.1", "10.255.255.254", "172.16.0.1", "172.31.255.254", "192.168.1.1"
    };
    for (const char *ip : allowed) TEST_ASSERT_TRUE_MESSAGE(isPrivateIPv4(ip), ip);
}

void test_non_private_networks() {
    const char *denied[] = {
        "0.0.0.0", "8.8.8.8", "11.0.0.1", "127.0.0.1", "169.254.1.1",
        "172.15.255.255", "172.32.0.0", "192.167.1.1", "192.169.1.1", "224.0.0.1"
    };
    for (const char *ip : denied) TEST_ASSERT_FALSE_MESSAGE(isPrivateIPv4(ip), ip);
}

void test_malformed_targets() {
    TEST_ASSERT_FALSE(isPrivateIPv4(nullptr));
    const char *denied[] = {
        "", "pool.ntp.org", "10.1", "10.1.2.", "10..1.1", "10.01.2.3", "010.1.2.3",
        "10.256.0.1", "10.1.-2.3", "10.1.2.3.4", "10.1.2.3:123", "192.168.1.1.example"
    };
    for (const char *ip : denied) TEST_ASSERT_FALSE_MESSAGE(isPrivateIPv4(ip), ip);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_private_networks);
    RUN_TEST(test_non_private_networks);
    RUN_TEST(test_malformed_targets);
    return UNITY_END();
}
