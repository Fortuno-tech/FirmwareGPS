#include <unity.h>

#include <cstring>

#include "services/mqtt/payload_builder.h"

using fortico::services::MqttDeviceContext;
using fortico::services::PayloadBuilder;
using fortico::types::TelemetryPacket;

void setUp() {}
void tearDown() {}

void testUnavailableBatteryUsesNullMeasurements()
{
    TelemetryPacket packet{};
    MqttDeviceContext context{};
    std::strncpy(context.deviceId, "device-1", sizeof(context.deviceId) - 1U);
    context.vehicleId = "VEH001";
    context.firmware = "1.0.0";
    context.timestampValid = false;
    char payload[512]{};

    TEST_ASSERT_TRUE(PayloadBuilder::battery(
        packet, context, payload, sizeof(payload)));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"available\":false"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"voltage\":null"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"percentage\":null"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"critical\":false"));
}

void testAvailableBatteryIncludesVoltageAndEstimatedPercentage()
{
    TelemetryPacket packet{};
    packet.battery.available = true;
    packet.battery.voltage = 11.4F;
    packet.battery.percentage = 42.8F;
    packet.battery.isCritical = false;
    MqttDeviceContext context{};
    std::strncpy(context.deviceId, "device-1", sizeof(context.deviceId) - 1U);
    context.vehicleId = "VEH001";
    context.firmware = "1.0.0";
    context.timestampValid = false;
    char payload[512]{};

    TEST_ASSERT_TRUE(PayloadBuilder::battery(
        packet, context, payload, sizeof(payload)));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"available\":true"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"voltage\":11.40"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"percentage\":42.80"));
}

void testAggregateTelemetryMarksBatteryUnavailable()
{
    TelemetryPacket packet{};
    MqttDeviceContext context{};
    std::strncpy(context.deviceId, "device-1", sizeof(context.deviceId) - 1U);
    context.vehicleId = "VEH001";
    context.firmware = "1.0.0";
    context.timestampValid = false;
    char payload[1024]{};

    TEST_ASSERT_TRUE(PayloadBuilder::telemetry(
        packet, context, payload, sizeof(payload)));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"available\":false"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"voltage\":null"));
    TEST_ASSERT_NOT_NULL(std::strstr(payload, "\"percentage\":null"));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testUnavailableBatteryUsesNullMeasurements);
    RUN_TEST(testAvailableBatteryIncludesVoltageAndEstimatedPercentage);
    RUN_TEST(testAggregateTelemetryMarksBatteryUnavailable);
    return UNITY_END();
}
