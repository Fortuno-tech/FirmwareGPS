#pragma once

#include <atomic>
#include <cstdint>

#include "constants/errors.h"
#include "hal/i2c/i2c_hal.h"
#include "interfaces/idriver.h"

namespace fortico {
namespace drivers {

struct RtcDateTime {
	uint16_t year;
	uint8_t month;
	uint8_t day;
	uint8_t hour;
	uint8_t minute;
	uint8_t second;
};

enum class RtcReadStatus : uint8_t {
	NOT_READY,
	BUS_LOCK_TIMEOUT,
	I2C_TRANSACTION_FAILED,
	OSCILLATOR_STOPPED,
	INVALID_BCD,
	INVALID_DATE_TIME,
	TIME_NOT_SYNCHRONIZED,
	OK,
};

class RtcDriver : public interfaces::IDriver {
public:
	explicit RtcDriver(hal::I2cHal& i2cHal);
	constants::ErrorCode init() override;
	constants::ErrorCode poll() override;
	bool start() override;
	bool stop() override;
	bool isHealthy() const override;
	bool isInitialized() const override;
	void reset() override;
	bool readDateTime(RtcDateTime& dateTime);
	bool setDateTime(const RtcDateTime& dateTime);
	uint64_t timestamp() const;
	bool hasReliableTime() const;
	bool getTrustedDateTime(RtcDateTime& dateTime) const;
	RtcReadStatus lastReadStatus() const;
	static const char* readStatusName(RtcReadStatus status);

private:
	static uint8_t bcdToDecimal(uint8_t value);
	static uint8_t decimalToBcd(uint8_t value);
	static bool isValidBcd(uint8_t value);
	static uint64_t toEpochSeconds(const RtcDateTime& dateTime);
	static bool fromEpochSeconds(uint64_t epochSeconds, RtcDateTime& dateTime);
	bool valid(const RtcDateTime& dateTime) const;
	hal::I2cHal& _i2cHal;
	bool _initialized;
	bool _healthy;
	bool _active;
	std::atomic<bool> _networkTimeTrusted;
	std::atomic<bool> _oscillatorStopped;
	std::atomic<RtcReadStatus> _lastReadStatus;
	std::atomic<uint32_t> _timeVersion;
	std::atomic<uint64_t> _networkTimeEpochSeconds;
	std::atomic<uint64_t> _networkTimeAnchorMs;
	uint64_t _lastPollMs;
};

}  // namespace drivers
}  // namespace fortico
