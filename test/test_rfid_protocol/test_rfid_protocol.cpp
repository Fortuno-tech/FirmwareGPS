#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <unity.h>

#include "drivers/rfid/pn532_frame.h"

namespace {

std::array<uint8_t, 25> makeTargetFrame(const uint8_t* uid,
                                       uint8_t uidLength,
                                       std::size_t& frameSize)
{
    std::array<uint8_t, 25> frame{};
    const uint8_t payloadLength = static_cast<uint8_t>(8U + uidLength);
    frameSize = static_cast<std::size_t>(payloadLength) + 7U;
    frame[0] = 0x00U;
    frame[1] = 0x00U;
    frame[2] = 0xFFU;
    frame[3] = payloadLength;
    frame[4] = static_cast<uint8_t>(~payloadLength + 1U);
    frame[5] = 0xD5U;
    frame[6] = 0x4BU;
    frame[7] = 1U;
    frame[8] = 1U;
    frame[9] = 0x04U;
    frame[10] = 0x00U;
    frame[11] = 0x08U;
    frame[12] = uidLength;
    if (uidLength > 0U) {
        std::memcpy(frame.data() + 13U, uid, uidLength);
    }

    uint8_t checksum = 0U;
    for (std::size_t index = 5U; index < 5U + payloadLength; ++index) {
        checksum = static_cast<uint8_t>(checksum + frame[index]);
    }
    frame[5U + payloadLength] = static_cast<uint8_t>(~checksum + 1U);
    frame[6U + payloadLength] = 0x00U;
    return frame;
}

void testExtractsVariableLengthUids()
{
    const uint8_t sourceUid[] = {
        0x12U, 0x34U, 0x56U, 0x78U, 0x9AU,
        0xBCU, 0xDEU, 0xF0U, 0x11U, 0x22U};
    for (const uint8_t expectedLength : {4U, 7U, 10U}) {
        std::size_t frameSize = 0U;
        const auto frame = makeTargetFrame(
            sourceUid, expectedLength, frameSize);
        uint8_t actualUid[10]{};
        uint8_t actualLength = 0U;

        TEST_ASSERT_TRUE(fortico::drivers::pn532::extractPassiveTargetUid(
            frame.data(), frameSize, actualUid, actualLength));
        TEST_ASSERT_EQUAL_UINT8(expectedLength, actualLength);
        TEST_ASSERT_EQUAL_MEMORY(sourceUid, actualUid, expectedLength);
    }
}

void testRejectsTruncatedOrCorruptResponse()
{
    const uint8_t sourceUid[] = {0x12U, 0x34U, 0x56U, 0x78U};
    std::size_t frameSize = 0U;
    auto frame = makeTargetFrame(sourceUid, sizeof(sourceUid), frameSize);
    uint8_t uid[10]{};
    uint8_t uidLength = 0U;

    TEST_ASSERT_FALSE(fortico::drivers::pn532::extractPassiveTargetUid(
        frame.data(), frameSize - 1U, uid, uidLength));
    frame[17] ^= 0x01U;
    TEST_ASSERT_FALSE(fortico::drivers::pn532::extractPassiveTargetUid(
        frame.data(), frameSize, uid, uidLength));
    TEST_ASSERT_EQUAL_UINT8(0U, uidLength);
}

void testNoTargetDoesNotProduceUid()
{
    std::size_t frameSize = 0U;
    auto frame = makeTargetFrame(nullptr, 0U, frameSize);
    frame[7] = 0U;
    uint8_t checksum = 0U;
    for (std::size_t index = 5U; index < 13U; ++index) {
        checksum = static_cast<uint8_t>(checksum + frame[index]);
    }
    frame[13] = static_cast<uint8_t>(~checksum + 1U);

    uint8_t uid[10]{};
    uint8_t uidLength = 9U;
    TEST_ASSERT_FALSE(fortico::drivers::pn532::extractPassiveTargetUid(
        frame.data(), frameSize, uid, uidLength));
    TEST_ASSERT_EQUAL_UINT8(0U, uidLength);
}

}  // namespace

void setUp() {}
void tearDown() {}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testExtractsVariableLengthUids);
    RUN_TEST(testRejectsTruncatedOrCorruptResponse);
    RUN_TEST(testNoTargetDoesNotProduceUid);
    return UNITY_END();
}
