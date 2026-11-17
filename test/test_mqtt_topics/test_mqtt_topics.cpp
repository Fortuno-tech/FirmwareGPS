#include <cstring>
#include <unity.h>

#include "config/pin_config.h"
#include "config/sim7600_mqtt_config.h"
#include "services/mqtt/mqtt_identity.h"
#include "services/mqtt/mqtt_topics.h"

#include "../../src/services/mqtt/mqtt_topics.cpp"

using fortico::services::MqttTopics;
using fortico::services::MqttIdentity;

void setUp() {}
void tearDown() {}

void testBuildsVehicleTopic()
{
    char topic[96]{};
    TEST_ASSERT_TRUE(MqttTopics::build("VEH001", "battery",
                                       topic, sizeof(topic)));
    TEST_ASSERT_EQUAL_STRING("fleet/VEH001/battery", topic);
}

void testConsolidatedMqttAndPinConfiguration()
{
    TEST_ASSERT_EQUAL_STRING("fleet/%s/telemetry",
                             fortico::topics::TELEMETRY);
    TEST_ASSERT_EQUAL_STRING("fleet/%s/cmd/ack",
                             fortico::topics::CMD_ACK);
    TEST_ASSERT_EQUAL_UINT8(1U, fortico::mqtt_qos::COMMAND);
    TEST_ASSERT_EQUAL_UINT8(2U, fortico::mqtt_qos::SOS_ALERT);
    TEST_ASSERT_EQUAL_STRING("I2C_SDA",
                             fortico::constants::gpioToName(
                                 fortico::pins::I2C_SDA));
    TEST_ASSERT_EQUAL_STRING("UNKNOWN_GPIO",
                             fortico::constants::gpioToName(255U));
}

void testVehicleIdentityCanBeLoadedFromProvisioning()
{
    char topic[96]{};
    TEST_ASSERT_TRUE(MqttIdentity::setVehicleId("TRUCK_42"));
    TEST_ASSERT_EQUAL_STRING("TRUCK_42", MqttIdentity::vehicleId());
    TEST_ASSERT_TRUE(MqttTopics::build(MqttIdentity::vehicleId(), "cmd",
                                       topic, sizeof(topic)));
    TEST_ASSERT_EQUAL_STRING("fleet/TRUCK_42/cmd", topic);
    TEST_ASSERT_TRUE(MqttIdentity::setVehicleId("VEH001"));
}

void testInvalidVehicleIdentityIsRejectedWithoutChangingCurrentId()
{
    TEST_ASSERT_FALSE(MqttIdentity::setVehicleId("TRUCK/42"));
    TEST_ASSERT_FALSE(MqttIdentity::setVehicleId(""));
    TEST_ASSERT_FALSE(MqttIdentity::setVehicleId(
        "12345678901234567890123456789012"));
    TEST_ASSERT_EQUAL_STRING("VEH001", MqttIdentity::vehicleId());
}

void testDeviceIdentityUsesProvisioningCharacterRules()
{
    TEST_ASSERT_TRUE(MqttIdentity::isValidDeviceId("ESP32_A1B2C3D4E5F6"));
    TEST_ASSERT_TRUE(MqttIdentity::isValidDeviceId("DEVICE-1"));
    TEST_ASSERT_FALSE(MqttIdentity::isValidDeviceId(""));
    TEST_ASSERT_FALSE(MqttIdentity::isValidDeviceId("DEVICE:1"));
    TEST_ASSERT_FALSE(MqttIdentity::isValidDeviceId(
        "1234567890123456789012345678901234567890123456789012345678901234"));
}

void testBuildsNestedCommandAckTopic()
{
    char topic[96]{};
    TEST_ASSERT_TRUE(MqttTopics::build("VEH001", "cmd/ack",
                                       topic, sizeof(topic)));
    TEST_ASSERT_EQUAL_STRING("fleet/VEH001/cmd/ack", topic);
}

void testRejectsMalformedTopicSegments()
{
    char topic[96]{};
    TEST_ASSERT_FALSE(MqttTopics::build("VEH/001", "cmd",
                                        topic, sizeof(topic)));
    TEST_ASSERT_FALSE(MqttTopics::build("VEH001", "/cmd",
                                        topic, sizeof(topic)));
    TEST_ASSERT_FALSE(MqttTopics::build("VEH001", "cmd/",
                                        topic, sizeof(topic)));
    TEST_ASSERT_FALSE(MqttTopics::build("VEH001", "cmd//ack",
                                        topic, sizeof(topic)));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testBuildsVehicleTopic);
    RUN_TEST(testConsolidatedMqttAndPinConfiguration);
    RUN_TEST(testVehicleIdentityCanBeLoadedFromProvisioning);
    RUN_TEST(testInvalidVehicleIdentityIsRejectedWithoutChangingCurrentId);
    RUN_TEST(testDeviceIdentityUsesProvisioningCharacterRules);
    RUN_TEST(testBuildsNestedCommandAckTopic);
    RUN_TEST(testRejectsMalformedTopicSegments);
    return UNITY_END();
}
