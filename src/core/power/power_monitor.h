#pragma once

#include <cstdint>

#include "drivers/battery/battery_driver.h"
#include "core/logger/logger.h"
#include "core/power/battery_voltage_policy.h"
#include "interfaces/ipublisher.h"

namespace fortico {
namespace core {

class PowerMonitor {
public:
	explicit PowerMonitor(drivers::BatteryDriver& battery,
						  interfaces::IPublisher* publisher = nullptr,
						  core::Logger* logger = nullptr);
	bool init();
	void update();
	PowerState state() const;
	bool shouldSleep() const;
	bool readVoltage(float& voltage) const;
	float batteryPercentage() const;

private:
	bool publishStateEvent(constants::EventID eventId, uint64_t nowMs);
	void reportSensorFault();

	drivers::BatteryDriver& _battery;
	interfaces::IPublisher* _publisher;
	core::Logger* _logger;
	BatteryVoltagePolicy _voltagePolicy;
	bool _initialized;
	bool _enabled;
	bool _hasSampled;
	bool _lowAlertActive;
	bool _sensorFaultLogged;
	uint64_t _lastSampleMs;
};

}  // namespace core
}  // namespace fortico
