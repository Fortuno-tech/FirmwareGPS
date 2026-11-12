#include <cstdint>
#include <cstring>
#include <unity.h>

#include "services/mqtt/latest_telemetry_mailbox.h"

using fortico::services::LatestTelemetryMailbox;
using fortico::services::MqttPublishMessage;

void setUp() {}
void tearDown() {}

void testNewValueReplacesWaitingSnapshotAndOldAckCannotClearIt()
{
    LatestTelemetryMailbox mailbox;
    const char first[] = "{\"value\":1}";
    const char latest[] = "{\"value\":2}";
    MqttPublishMessage pending{};
    uint32_t firstGeneration = 0U;
    uint32_t latestGeneration = 0U;

    TEST_ASSERT_TRUE(mailbox.store("fleet/unit/fuel", first,
                                   sizeof(first) - 1U));
    TEST_ASSERT_TRUE(mailbox.hasPending("fleet/unit/fuel"));
    TEST_ASSERT_TRUE(mailbox.peek(pending, firstGeneration));
    TEST_ASSERT_EQUAL_STRING(first, pending.payload);

    TEST_ASSERT_TRUE(mailbox.store("fleet/unit/fuel", latest,
                                   sizeof(latest) - 1U));
    TEST_ASSERT_FALSE(mailbox.acknowledge(
        "fleet/unit/fuel", firstGeneration));
    TEST_ASSERT_TRUE(mailbox.peek(pending, latestGeneration));
    TEST_ASSERT_EQUAL_STRING(latest, pending.payload);
    TEST_ASSERT_TRUE(mailbox.acknowledge(
        "fleet/unit/fuel", latestGeneration));
    TEST_ASSERT_FALSE(mailbox.hasPending("fleet/unit/fuel"));
    TEST_ASSERT_FALSE(mailbox.peek(pending, latestGeneration));
}

void testFuelAndBatterySnapshotsAreIndependentAndFair()
{
    LatestTelemetryMailbox mailbox;
    const char fuel[] = "{\"value\":1}";
    const char battery[] = "{\"value\":2}";
    MqttPublishMessage pending{};
    uint32_t generation = 0U;

    TEST_ASSERT_TRUE(mailbox.store("fleet/unit/fuel", fuel,
                                   sizeof(fuel) - 1U));
    TEST_ASSERT_TRUE(mailbox.store("fleet/unit/battery", battery,
                                   sizeof(battery) - 1U));
    TEST_ASSERT_TRUE(mailbox.hasPending("fleet/unit/battery"));
    TEST_ASSERT_TRUE(mailbox.peek(pending, generation));
    TEST_ASSERT_EQUAL_STRING("fleet/unit/fuel", pending.topic);
    TEST_ASSERT_TRUE(mailbox.peek(pending, generation));
    TEST_ASSERT_EQUAL_STRING("fleet/unit/battery", pending.topic);
}

void testMailboxRejectsUnsupportedChannels()
{
    LatestTelemetryMailbox mailbox;
    const char payload[] = "{}";
    TEST_ASSERT_FALSE(mailbox.store("fleet/unit/status", payload,
                                    sizeof(payload) - 1U));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testNewValueReplacesWaitingSnapshotAndOldAckCannotClearIt);
    RUN_TEST(testFuelAndBatterySnapshotsAreIndependentAndFair);
    RUN_TEST(testMailboxRejectsUnsupportedChannels);
    return UNITY_END();
}
