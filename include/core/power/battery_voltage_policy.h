#pragma once

#include <cstdint>

#include "config/battery_config.h"

namespace fortico {
namespace core {

enum class PowerState {
	MONITORING_DISABLED,
	NORMAL,
	LOW_POWER,
	CRITICAL,
	SENSOR_FAULT
};

class BatteryVoltagePolicy {
public:
	BatteryVoltagePolicy()
		: _state(PowerState::SENSOR_FAULT), _lowVoltageSamples(0U),
		  _criticalVoltageSamples(0U), _recoverySamples(0U) {}

	void reset()
	{
		_state = PowerState::SENSOR_FAULT;
		_lowVoltageSamples = 0U;
		_criticalVoltageSamples = 0U;
		_recoverySamples = 0U;
	}

	void markSensorFault()
	{
		_state = PowerState::SENSOR_FAULT;
		_lowVoltageSamples = 0U;
		_criticalVoltageSamples = 0U;
		_recoverySamples = 0U;
	}

	PowerState state() const { return _state; }

	PowerState update(float voltage)
	{
		if (voltage <= hardware::BATTERY_3S_CRITICAL_VOLTAGE) {
			_lowVoltageSamples = 0U;
			_recoverySamples = 0U;
			if (_criticalVoltageSamples < hardware::BATTERY_CRITICAL_CONFIRM_SAMPLES) {
				++_criticalVoltageSamples;
			}
			if (_criticalVoltageSamples >= hardware::BATTERY_CRITICAL_CONFIRM_SAMPLES) {
				_state = PowerState::CRITICAL;
			}
			return _state;
		}

		_criticalVoltageSamples = 0U;
		switch (_state) {
			case PowerState::CRITICAL:
				if (voltage >= hardware::BATTERY_3S_CRITICAL_RECOVERY_VOLTAGE) {
					if (_recoverySamples < hardware::BATTERY_RECOVERY_CONFIRM_SAMPLES) {
						++_recoverySamples;
					}
					if (_recoverySamples >= hardware::BATTERY_RECOVERY_CONFIRM_SAMPLES) {
						_state = voltage >= hardware::BATTERY_3S_LOW_RECOVERY_VOLTAGE
							? PowerState::NORMAL : PowerState::LOW_POWER;
					}
				} else {
					_recoverySamples = 0U;
				}
				break;
			case PowerState::LOW_POWER:
				if (voltage >= hardware::BATTERY_3S_LOW_RECOVERY_VOLTAGE) {
					if (_recoverySamples < hardware::BATTERY_RECOVERY_CONFIRM_SAMPLES) {
						++_recoverySamples;
					}
					if (_recoverySamples >= hardware::BATTERY_RECOVERY_CONFIRM_SAMPLES) {
						_state = PowerState::NORMAL;
					}
				} else {
					_recoverySamples = 0U;
				}
				break;
			case PowerState::NORMAL:
			case PowerState::SENSOR_FAULT:
			case PowerState::MONITORING_DISABLED:
				_recoverySamples = 0U;
				if (voltage <= hardware::BATTERY_3S_LOW_VOLTAGE) {
					if (_lowVoltageSamples < hardware::BATTERY_LOW_CONFIRM_SAMPLES) {
						++_lowVoltageSamples;
					}
					if (_lowVoltageSamples >= hardware::BATTERY_LOW_CONFIRM_SAMPLES) {
						_state = PowerState::LOW_POWER;
					}
				} else {
					_lowVoltageSamples = 0U;
					_state = PowerState::NORMAL;
				}
				break;
		}
		return _state;
	}

private:
	PowerState _state;
	uint8_t _lowVoltageSamples;
	uint8_t _criticalVoltageSamples;
	uint8_t _recoverySamples;
};

}  // namespace core
}  // namespace fortico
