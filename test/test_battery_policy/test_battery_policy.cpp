#include <unity.h>

#include "core/power/battery_voltage_policy.h"

using fortico::core::BatteryVoltagePolicy;
using fortico::core::PowerState;

void setUp() {}
void tearDown() {}

void testLowVoltageRequiresConsecutiveSamples()
{
    BatteryVoltagePolicy policy;
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(12.0F));
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(11.4F));
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(11.4F));
    TEST_ASSERT_EQUAL(PowerState::LOW_POWER, policy.update(11.4F));
}

void testLowVoltageRecoveryUsesHysteresisAndConfirmation()
{
    BatteryVoltagePolicy policy;
    policy.update(12.0F);
    policy.update(11.4F);
    policy.update(11.4F);
    policy.update(11.4F);

    TEST_ASSERT_EQUAL(PowerState::LOW_POWER, policy.update(11.6F));
    TEST_ASSERT_EQUAL(PowerState::LOW_POWER, policy.update(11.7F));
    TEST_ASSERT_EQUAL(PowerState::LOW_POWER, policy.update(11.7F));
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(11.7F));
}

void testCriticalVoltageAndRecoveryAreConfirmed()
{
    BatteryVoltagePolicy policy;
    policy.update(12.0F);
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(10.5F));
    TEST_ASSERT_EQUAL(PowerState::CRITICAL, policy.update(10.5F));
    TEST_ASSERT_EQUAL(PowerState::CRITICAL, policy.update(10.8F));
    TEST_ASSERT_EQUAL(PowerState::CRITICAL, policy.update(10.8F));
    TEST_ASSERT_EQUAL(PowerState::LOW_POWER, policy.update(10.8F));
}

void testSensorFaultResetsPendingLowSamples()
{
    BatteryVoltagePolicy policy;
    policy.update(12.0F);
    policy.update(11.4F);
    policy.markSensorFault();
    TEST_ASSERT_EQUAL(PowerState::SENSOR_FAULT, policy.state());
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(12.0F));
    TEST_ASSERT_EQUAL(PowerState::NORMAL, policy.update(11.4F));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testLowVoltageRequiresConsecutiveSamples);
    RUN_TEST(testLowVoltageRecoveryUsesHysteresisAndConfirmation);
    RUN_TEST(testCriticalVoltageAndRecoveryAreConfirmed);
    RUN_TEST(testSensorFaultResetsPendingLowSamples);
    return UNITY_END();
}
