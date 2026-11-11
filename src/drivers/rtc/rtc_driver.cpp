#include "drivers/rtc/rtc_driver.h"

#include <Arduino.h>

#include "config/hardware_config.h"
#include "config/logging_config.h"
#include "config/pin_config.h"
#include "utils/timer_utils.h"

namespace fortico {
namespace drivers {
namespace {
constexpr uint8_t kAddress = 0x68U;
constexpr uint8_t kStatusRegister = 0x0FU;
constexpr uint8_t kOscillatorStopFlag = 0x80U;
}

RtcDriver::RtcDriver(hal::I2cHal& i2cHal)
	: _i2cHal(i2cHal), _initialized(false), _healthy(false), _active(false),
	  _networkTimeTrusted(false), _oscillatorStopped(false),
	  _lastReadStatus(RtcReadStatus::NOT_READY),
	  _timeVersion(0U),
	  _networkTimeEpochSeconds(0U), _networkTimeAnchorMs(0U),
	  _lastPollMs(0U) {}

constants::ErrorCode RtcDriver::init()
{
	if (_initialized) return constants::ErrorCode::OK;

	if (!_i2cHal.lock(hardware::I2C_MUTEX_TIMEOUT_MS)) {
		_lastReadStatus = RtcReadStatus::BUS_LOCK_TIMEOUT;
		return constants::ErrorCode::I2C_BUS_TIMEOUT;
	}

	uint8_t probe = 0U;
	const bool present = _i2cHal.write(
		kAddress, &probe, 0U, hardware::I2C_TRANSACTION_MAX_MS);
	_i2cHal.unlock();

	if (!present) {
		_lastReadStatus = RtcReadStatus::I2C_TRANSACTION_FAILED;
		return constants::ErrorCode::RTC_FAILURE;
	}

	_initialized = true;
	_active = true;
	_healthy = true;
	RtcDateTime initialDateTime{};
	if (!readDateTime(initialDateTime) &&
		_lastReadStatus != RtcReadStatus::OSCILLATOR_STOPPED) {
		_initialized = false;
		_active = false;
		_healthy = false;
		return constants::ErrorCode::RTC_FAILURE;
	}
	return constants::ErrorCode::OK;
}

bool RtcDriver::readDateTime(RtcDateTime& dateTime)
{
	const uint64_t readStartMs = utils::Timer::millis();
	if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
		Serial.printf("[PERF][RTC] readDateTime START t=%llu\n",
				  static_cast<unsigned long long>(readStartMs));
	}
	if (!_initialized || !_active) {
		_lastReadStatus = RtcReadStatus::NOT_READY;
		return false;
	}

	if (!_i2cHal.lock(hardware::I2C_MUTEX_TIMEOUT_MS)) {
		_lastReadStatus = RtcReadStatus::BUS_LOCK_TIMEOUT;
		return false;
	}

	uint8_t reg = 0U;
	uint8_t registers[16]{};
	const bool dateRead = _i2cHal.writeRead(
		kAddress, &reg, 1U, registers, sizeof(registers),
		hardware::I2C_TRANSACTION_MAX_MS);
	_i2cHal.unlock();

	if (!dateRead) {
		_lastReadStatus = RtcReadStatus::I2C_TRANSACTION_FAILED;
		if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
			Serial.printf("[PERF][RTC] readDateTime END duration=%llu result=false\n",
					  static_cast<unsigned long long>(utils::Timer::millis() - readStartMs));
		}
		return false;
	}

	const uint8_t* const data = registers;
	const uint8_t status = registers[kStatusRegister];
	if ((status & kOscillatorStopFlag) != 0U) {
		_oscillatorStopped.store(true, std::memory_order_release);
		_networkTimeTrusted.store(false, std::memory_order_release);
		_lastReadStatus = RtcReadStatus::OSCILLATOR_STOPPED;
		return false;
	}

	_oscillatorStopped.store(false, std::memory_order_release);
	if (!isValidBcd(data[0] & 0x7FU) ||
		!isValidBcd(data[1] & 0x7FU) ||
		!isValidBcd(data[2] & 0x3FU) ||
		!isValidBcd(data[4] & 0x3FU) ||
		!isValidBcd(data[5] & 0x1FU) ||
		!isValidBcd(data[6])) {
		_lastReadStatus = RtcReadStatus::INVALID_BCD;
		return false;
	}

	dateTime.second = bcdToDecimal(data[0] & 0x7FU);
	dateTime.minute = bcdToDecimal(data[1] & 0x7FU);
	if ((data[2] & 0x40U) != 0U) {
		const uint8_t hour12 = bcdToDecimal(data[2] & 0x1FU);
		if (hour12 == 0U || hour12 > 12U) {
			_lastReadStatus = RtcReadStatus::INVALID_DATE_TIME;
			return false;
		}
		dateTime.hour = static_cast<uint8_t>(
			(hour12 % 12U) + ((data[2] & 0x20U) != 0U ? 12U : 0U));
	} else {
		dateTime.hour = bcdToDecimal(data[2] & 0x3FU);
	}
	dateTime.day = bcdToDecimal(data[4] & 0x3FU);
	dateTime.month = bcdToDecimal(data[5] & 0x1FU);
	dateTime.year = static_cast<uint16_t>(2000U + bcdToDecimal(data[6]));
	const bool validDateTime = valid(dateTime);
	_lastReadStatus = validDateTime
		? RtcReadStatus::OK : RtcReadStatus::INVALID_DATE_TIME;
	if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
		Serial.printf("[PERF][RTC] readDateTime END duration=%llu result=%s\n",
				  static_cast<unsigned long long>(utils::Timer::millis() - readStartMs),
				  validDateTime ? "true" : "false");
	}
	return validDateTime;
}
constants::ErrorCode RtcDriver::poll()
{
	if (!_initialized) return constants::ErrorCode::NOT_INITIALIZED;
	if (!_active) return constants::ErrorCode::OK;
	const uint64_t now = utils::Timer::millis();
	if (now - _lastPollMs < hardware::RTC_POLL_INTERVAL_MS) {
		return _healthy ? constants::ErrorCode::OK : constants::ErrorCode::RTC_FAILURE;
	}
	_lastPollMs = now;
	RtcDateTime value{};
	const bool readable = readDateTime(value);
	_healthy = readable ||
		_lastReadStatus == RtcReadStatus::OSCILLATOR_STOPPED;
	return _healthy ? constants::ErrorCode::OK : constants::ErrorCode::RTC_FAILURE;
}

bool RtcDriver::start() { return _initialized ? (_active = true) : false; }
bool RtcDriver::stop() { return _initialized ? (_active = false, true) : false; }
bool RtcDriver::isHealthy() const { return _initialized && _healthy; }
bool RtcDriver::isInitialized() const { return _initialized; }
void RtcDriver::reset() { _healthy = _initialized; _active = _initialized; _lastPollMs = 0U; }

bool RtcDriver::setDateTime(const RtcDateTime& value)
{
	if (!_initialized || !_active) {
		_lastReadStatus = RtcReadStatus::NOT_READY;
		return false;
	}
	if (!valid(value)) {
		_lastReadStatus = RtcReadStatus::INVALID_DATE_TIME;
		return false;
	}
	if (!_i2cHal.lock(hardware::I2C_MUTEX_TIMEOUT_MS)) {
		_lastReadStatus = RtcReadStatus::BUS_LOCK_TIMEOUT;
		return false;
	}
	uint8_t data[8] = {0U, decimalToBcd(value.second), decimalToBcd(value.minute),
		decimalToBcd(value.hour), 1U, decimalToBcd(value.day),
		decimalToBcd(value.month), decimalToBcd(static_cast<uint8_t>(value.year - 2000U))};
	const bool dateWritten = _i2cHal.write(
		kAddress, data, sizeof(data), hardware::I2C_TRANSACTION_MAX_MS);
	uint8_t status = 0U;
	bool statusRead = false;
	bool statusUpdated = false;
	if (dateWritten) {
		uint8_t statusRegister = kStatusRegister;
		statusRead = _i2cHal.writeRead(
			kAddress, &statusRegister, 1U, &status, 1U,
			hardware::I2C_TRANSACTION_MAX_MS);
		statusUpdated = statusRead;
		if (statusRead) {
			_oscillatorStopped.store(
				(status & kOscillatorStopFlag) != 0U,
				std::memory_order_release);
		}
		if (statusRead &&
			_oscillatorStopped.load(std::memory_order_acquire)) {
			const uint8_t clearOscillatorStop[] = {
				kStatusRegister,
				static_cast<uint8_t>(status & static_cast<uint8_t>(~kOscillatorStopFlag))};
			statusUpdated = _i2cHal.write(
				kAddress, clearOscillatorStop, sizeof(clearOscillatorStop),
				hardware::I2C_TRANSACTION_MAX_MS);
			if (statusUpdated) {
				uint8_t verifyRegister = kStatusRegister;
				statusUpdated = _i2cHal.writeRead(
					kAddress, &verifyRegister, 1U, &status, 1U,
					hardware::I2C_TRANSACTION_MAX_MS) &&
					(status & kOscillatorStopFlag) == 0U;
				if (statusUpdated) {
					_oscillatorStopped.store(false, std::memory_order_release);
				}
			}
		}
	}
	_i2cHal.unlock();
	const bool success = dateWritten && statusUpdated;
	if (success) {
		_timeVersion.fetch_add(1U, std::memory_order_acq_rel);
		_networkTimeTrusted.store(false, std::memory_order_release);
		_networkTimeEpochSeconds.store(
			toEpochSeconds(value), std::memory_order_relaxed);
		_networkTimeAnchorMs.store(
			utils::Timer::millis(), std::memory_order_relaxed);
		_networkTimeTrusted.store(true, std::memory_order_release);
		_timeVersion.fetch_add(1U, std::memory_order_release);
		_healthy = true;
		_lastReadStatus = RtcReadStatus::OK;
	} else {
		_lastReadStatus = statusRead &&
			_oscillatorStopped.load(std::memory_order_acquire)
			? RtcReadStatus::OSCILLATOR_STOPPED
			: RtcReadStatus::I2C_TRANSACTION_FAILED;
	}
	return success;
}

bool RtcDriver::hasReliableTime() const
{
	return _initialized && _active &&
		_networkTimeTrusted.load(std::memory_order_acquire) &&
		!_oscillatorStopped.load(std::memory_order_acquire);
}

bool RtcDriver::getTrustedDateTime(RtcDateTime& dateTime) const
{
	const uint64_t epochSeconds = timestamp();
	return epochSeconds != 0U && fromEpochSeconds(epochSeconds, dateTime);
}

RtcReadStatus RtcDriver::lastReadStatus() const
{
	if (_lastReadStatus.load(std::memory_order_acquire) ==
			RtcReadStatus::OK && !hasReliableTime()) {
		return RtcReadStatus::TIME_NOT_SYNCHRONIZED;
	}
	return _lastReadStatus.load(std::memory_order_acquire);
}

const char* RtcDriver::readStatusName(RtcReadStatus status)
{
	switch (status) {
	case RtcReadStatus::NOT_READY: return "RTC non initialise ou inactif";
	case RtcReadStatus::BUS_LOCK_TIMEOUT: return "expiration du mutex I2C";
	case RtcReadStatus::I2C_TRANSACTION_FAILED: return "echec transaction I2C";
	case RtcReadStatus::OSCILLATOR_STOPPED: return "OSF actif: heure non fiable";
	case RtcReadStatus::INVALID_BCD: return "registre RTC avec BCD invalide";
	case RtcReadStatus::INVALID_DATE_TIME: return "date/heure hors plage";
	case RtcReadStatus::TIME_NOT_SYNCHRONIZED: return "heure non synchronisee depuis le reseau";
	case RtcReadStatus::OK: return "lecture valide";
	}
	return "statut RTC inconnu";
}

uint64_t RtcDriver::timestamp() const
{
	if (!_initialized || !_active) return 0U;
	if (!hasReliableTime()) return 0U;
	const uint32_t versionBefore =
		_timeVersion.load(std::memory_order_acquire);
	if ((versionBefore & 1U) != 0U) return 0U;
	const uint64_t epochSeconds =
		_networkTimeEpochSeconds.load(std::memory_order_relaxed);
	const uint64_t anchorMs =
		_networkTimeAnchorMs.load(std::memory_order_relaxed);
	if (_timeVersion.load(std::memory_order_acquire) != versionBefore ||
		!hasReliableTime()) {
		return 0U;
	}
	const uint64_t nowMs = utils::Timer::millis();
	if (nowMs < anchorMs) return 0U;
	return epochSeconds + (nowMs - anchorMs) / 1000U;
}

uint64_t RtcDriver::toEpochSeconds(const RtcDateTime& value)
{
	uint64_t days = 0U;
	for (uint16_t year = 1970U; year < value.year; ++year) {
		days += ((year % 4U == 0U && year % 100U != 0U) ||
				 (year % 400U == 0U)) ? 366U : 365U;
	}
	static constexpr uint8_t daysPerMonth[] =
		{31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};
	for (uint8_t month = 1U; month < value.month; ++month) {
		days += daysPerMonth[month - 1U];
		if (month == 2U && value.year % 4U == 0U &&
			(value.year % 100U != 0U || value.year % 400U == 0U)) {
			++days;
		}
	}
	days += static_cast<uint64_t>(value.day - 1U);
	return days * 86400ULL + static_cast<uint64_t>(value.hour) * 3600ULL +
		   static_cast<uint64_t>(value.minute) * 60ULL + value.second;
}

bool RtcDriver::fromEpochSeconds(
	uint64_t epochSeconds, RtcDateTime& dateTime)
{
	uint64_t days = epochSeconds / 86400ULL;
	uint32_t secondsOfDay =
		static_cast<uint32_t>(epochSeconds % 86400ULL);
	uint16_t year = 1970U;
	while (year <= 2099U) {
		const bool leap = (year % 4U == 0U && year % 100U != 0U) ||
			(year % 400U == 0U);
		const uint16_t daysInYear = leap ? 366U : 365U;
		if (days < daysInYear) break;
		days -= daysInYear;
		++year;
	}
	if (year > 2099U) return false;

	static constexpr uint8_t daysPerMonth[] =
		{31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};
	uint8_t month = 1U;
	while (month <= 12U) {
		uint8_t monthDays = daysPerMonth[month - 1U];
		if (month == 2U &&
			(year % 4U == 0U &&
			 (year % 100U != 0U || year % 400U == 0U))) {
			++monthDays;
		}
		if (days < monthDays) break;
		days -= monthDays;
		++month;
	}
	if (month > 12U) return false;

	dateTime.year = year;
	dateTime.month = month;
	dateTime.day = static_cast<uint8_t>(days + 1U);
	dateTime.hour = static_cast<uint8_t>(secondsOfDay / 3600U);
	secondsOfDay %= 3600U;
	dateTime.minute = static_cast<uint8_t>(secondsOfDay / 60U);
	dateTime.second = static_cast<uint8_t>(secondsOfDay % 60U);
	return true;
}
uint8_t RtcDriver::bcdToDecimal(uint8_t value) { return static_cast<uint8_t>((value >> 4U) * 10U + (value & 0x0FU)); }
uint8_t RtcDriver::decimalToBcd(uint8_t value) { return static_cast<uint8_t>((value / 10U << 4U) | (value % 10U)); }
bool RtcDriver::isValidBcd(uint8_t value)
{
	return (value & 0x0FU) <= 9U && ((value >> 4U) & 0x0FU) <= 9U;
}
bool RtcDriver::valid(const RtcDateTime& value) const
{
	if (value.year < 2000U || value.year > 2099U || value.month < 1U ||
		value.month > 12U || value.hour > 23U || value.minute > 59U ||
		value.second > 59U) {
		return false;
	}
	static constexpr uint8_t daysPerMonth[] =
		{31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};
	uint8_t maxDay = daysPerMonth[value.month - 1U];
	if (value.month == 2U &&
		(value.year % 4U == 0U &&
		 (value.year % 100U != 0U || value.year % 400U == 0U))) {
		++maxDay;
	}
	return value.day >= 1U && value.day <= maxDay;
}

}  // namespace drivers
}  // namespace fortico
