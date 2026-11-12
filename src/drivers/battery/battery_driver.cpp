#include "drivers/battery/battery_driver.h"

#include "config/battery_config.h"

#ifdef ESP32_TARGET
#include <Arduino.h>
#endif

namespace fortico {
namespace drivers {
namespace {
constexpr uint8_t kIna219Address = 0x40U;
constexpr uint8_t kConfigurationRegister = 0x00U;
constexpr uint8_t kBusVoltageRegister = 0x02U;
constexpr uint16_t kIna219Configuration = 0x399FU;
constexpr float kBusVoltageLsbVolts = 0.004F;
constexpr uint32_t kIna219TransactionTimeoutMs = 20U;
constexpr uint32_t kIna219ConversionReadyMask = 0x0002U;
constexpr uint32_t kIna219MathOverflowMask = 0x0001U;
}

BatteryDriver::BatteryDriver(hal::I2cHal& i2cHal)
	: _i2cHal(i2cHal), _initialized(false), _healthy(false), _active(false),
	  _voltage(0.0F), _percentage(0.0F)
{
}

constants::ErrorCode BatteryDriver::init()
{
	if (_initialized) return constants::ErrorCode::OK;
	uint16_t config = 0U;
	if (!readRegister(kConfigurationRegister, config) ||
		!writeRegister(kConfigurationRegister, kIna219Configuration)) {
		_healthy = false;
		return constants::ErrorCode::BATTERY_SENSOR_FAILURE;
	}
	_initialized = true;
	_active = true;
#ifdef ESP32_TARGET
	delay(2U);
#endif
	return poll();
}

constants::ErrorCode BatteryDriver::poll()
{
	if (!_initialized) return constants::ErrorCode::NOT_INITIALIZED;
	if (!_active) return constants::ErrorCode::OK;

	uint16_t busRegister = 0U;
	if (!readRegister(kBusVoltageRegister, busRegister) ||
		(busRegister & kIna219ConversionReadyMask) == 0U ||
		(busRegister & kIna219MathOverflowMask) != 0U) {
		_healthy = false;
		return constants::ErrorCode::BATTERY_SENSOR_FAILURE;
	}

	const uint16_t busMillivolts = static_cast<uint16_t>(busRegister >> 3U);
	_voltage = static_cast<float>(busMillivolts) * kBusVoltageLsbVolts;

	_percentage = (_voltage - hardware::BATTERY_3S_EMPTY_ESTIMATE_VOLTAGE) *
		(100.0F / (hardware::BATTERY_3S_FULL_VOLTAGE -
				   hardware::BATTERY_3S_EMPTY_ESTIMATE_VOLTAGE));
	if (_percentage < 0.0F) _percentage = 0.0F;
	if (_percentage > 100.0F) _percentage = 100.0F;
	_healthy = _voltage >= hardware::BATTERY_3S_MIN_VALID_VOLTAGE &&
			   _voltage <= hardware::BATTERY_3S_MAX_VALID_VOLTAGE;
	return _healthy ? constants::ErrorCode::OK
					: constants::ErrorCode::BATTERY_SENSOR_FAILURE;
}

bool BatteryDriver::start() { return _initialized ? (_active = true) : false; }
bool BatteryDriver::stop() { return _initialized ? (_active = false, true) : false; }
bool BatteryDriver::isHealthy() const { return _initialized && _healthy; }
bool BatteryDriver::isInitialized() const { return _initialized; }
void BatteryDriver::reset()
{
	_healthy = false;
	_active = _initialized;
}
bool BatteryDriver::readVoltage(float& voltage) const
{
	if (!isHealthy() || !_active) return false;
	voltage = _voltage;
	return true;
}
float BatteryDriver::readPercentage() const { return _percentage; }
bool BatteryDriver::isCritical() const
{
	return _initialized &&
		   _voltage < hardware::BATTERY_3S_CRITICAL_VOLTAGE;
}

bool BatteryDriver::readRegister(uint8_t reg, uint16_t& value)
{
	uint8_t bytes[2]{};
	if (!_i2cHal.writeRead(kIna219Address, &reg, sizeof(reg), bytes,
						   sizeof(bytes), kIna219TransactionTimeoutMs)) {
		return false;
	}
	value = static_cast<uint16_t>(
		(static_cast<uint16_t>(bytes[0]) << 8U) |
		static_cast<uint16_t>(bytes[1]));
	return true;
}

bool BatteryDriver::writeRegister(uint8_t reg, uint16_t value)
{
	const uint8_t bytes[] = {
		reg, static_cast<uint8_t>(value >> 8U), static_cast<uint8_t>(value)};
	return _i2cHal.write(kIna219Address, bytes, sizeof(bytes),
						 kIna219TransactionTimeoutMs);
}

}  // namespace drivers
}  // namespace fortico
