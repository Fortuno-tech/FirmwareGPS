#include <unity.h>

#include "services/telemetry/telemetry_state_coalescer.h"

using fortico::services::TelemetryStateCoalescer;

void setUp() {}
void tearDown() {}

void testFirstAndChangedStatesArePublished()
{
    TelemetryStateCoalescer coalescer;
    TEST_ASSERT_TRUE(coalescer.shouldPublish("fuel:20.0:20.0:0", 100U,
                                             300000U));
    TEST_ASSERT_TRUE(coalescer.recordPublished("fuel:20.0:20.0:0", 100U));
    TEST_ASSERT_TRUE(coalescer.shouldPublish("fuel:19.9:19.9:0", 200U,
                                             300000U));
}

void testIdenticalStateIsSuppressedUntilMaximumSilence()
{
    TelemetryStateCoalescer coalescer;
    TEST_ASSERT_TRUE(coalescer.recordPublished("battery:12.10:0.000", 100U));
    TEST_ASSERT_FALSE(coalescer.shouldPublish(
        "battery:12.10:0.000", 299999U, 300000U));
    TEST_ASSERT_TRUE(coalescer.shouldPublish(
        "battery:12.10:0.000", 300100U, 300000U));
}

void testResetAllowsImmediateRepublish()
{
    TelemetryStateCoalescer coalescer;
    TEST_ASSERT_TRUE(coalescer.recordPublished("same", 100U));
    coalescer.reset();
    TEST_ASSERT_TRUE(coalescer.shouldPublish("same", 101U, 300000U));
}

void testOversizedSignatureIsNotRecorded()
{
    TelemetryStateCoalescer coalescer;
    char signature[TelemetryStateCoalescer::kSignatureCapacity + 1U]{};
    for (std::size_t i = 0U; i < sizeof(signature) - 1U; ++i) {
        signature[i] = 'x';
    }
    TEST_ASSERT_FALSE(coalescer.recordPublished(signature, 100U));
    TEST_ASSERT_TRUE(coalescer.shouldPublish(signature, 101U, 300000U));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testFirstAndChangedStatesArePublished);
    RUN_TEST(testIdenticalStateIsSuppressedUntilMaximumSilence);
    RUN_TEST(testResetAllowsImmediateRepublish);
    RUN_TEST(testOversizedSignatureIsNotRecorded);
    return UNITY_END();
}
