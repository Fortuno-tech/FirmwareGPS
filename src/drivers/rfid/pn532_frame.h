#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fortico {
namespace drivers {
namespace pn532 {

inline bool validateFrame(const uint8_t* frame, std::size_t frameSize,
                          uint8_t responseCommand)
{
    if (frame == nullptr || frameSize < 9U ||
        frame[0] != 0x00U || frame[1] != 0x00U || frame[2] != 0xFFU ||
        frame[5] != 0xD5U || frame[6] != responseCommand) {
        return false;
    }

    const std::size_t payloadLength = frame[3];
    if (payloadLength < 2U || payloadLength + 7U > frameSize ||
        static_cast<uint8_t>(frame[3] + frame[4]) != 0U ||
        frame[6U + payloadLength] != 0U) {
        return false;
    }

    uint8_t checksum = 0U;
    for (std::size_t index = 5U; index <= 5U + payloadLength; ++index) {
        checksum = static_cast<uint8_t>(checksum + frame[index]);
    }
    return checksum == 0U;
}

inline bool extractPassiveTargetUid(const uint8_t* frame,
                                    std::size_t frameSize, uint8_t* uid,
                                    uint8_t& uidLength)
{
    uidLength = 0U;
    if (uid == nullptr || !validateFrame(frame, frameSize, 0x4BU) ||
        frame[7] != 1U) {
        return false;
    }

    const uint8_t length = frame[12];
    if (length == 0U || length > 10U ||
        static_cast<std::size_t>(length) + 14U > frameSize) {
        return false;
    }
    std::memcpy(uid, frame + 13U, length);
    uidLength = length;
    return true;
}

}  // namespace pn532
}  // namespace drivers
}  // namespace fortico
