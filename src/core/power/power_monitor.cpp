#include "core/power/power_monitor.h"

#include "config/battery_config.h"
#include "config/logging_config.h"
#include "config/project_config.h"
#include "core/power/critical_sleep.h"
#include "utils/timer_utils.h"

namespace fortico {
namespace core {

PowerMonitor::PowerMonitor(drivers::BatteryDriver& battery,
						   interfaces::IPublisher* publisher,
						   core::Logger* logger)
	: _battery(battery), _publisher(publisher), _logger(logger),
	  _voltagePolicy(), _initialized(false), _enabled(false),
	  _hasSampled(false), _lowAlertActive(false), _sensorFaultLogged(false),
	  _lastSampleMs(0U) {}

bool PowerMonitor::init()
{
	_enabled = project::FEATURE_BATTERY_MONITORING_ENABLED;
	if (!_enabled) {
		_initialized = false;
		_voltagePolicy.reset();
		_sensorFaultLogged = false;
		return true;
	}
	_initialized = true;
	_voltagePolicy.reset();
	_hasSampled = false;
	_lowAlertActive = false;
	_sensorFaultLogged = false;
	update();
	return true;
}

void PowerMonitor::update()
{
	if (!_initialized || !_enabled) return;
	const uint64_t nowMs = utils::Timer::millis();
	if (_hasSampled &&
		nowMs - _lastSampleMs < hardware::BATTERY_SAMPLE_INTERVAL_MS) return;
	_hasSampled = true;
	_lastSampleMs = nowMs;

	const constants::ErrorCode sampleResult = _battery.isInitialized()
		? _battery.poll()
		: _battery.init();
	if (sampleResult != constants::ErrorCode::OK) {
		_voltagePolicy.markSensorFault();
		reportSensorFault();
		return;
	}

	float voltage = 0.0F;
	if (!_battery.readVoltage(voltage)) {
		_voltagePolicy.markSensorFault();
		reportSensorFault();
		return;
	}
	_sensorFaultLogged = false;
	const PowerState current = _voltagePolicy.update(voltage);
	if (current == PowerState::NORMAL) CriticalSleep::clearHourlyWake();

	if ((current == PowerState::LOW_POWER || current == PowerState::CRITICAL) &&
		!_lowAlertActive) {
		_lowAlertActive = publishStateEvent(constants::EventID::BATTERY_LOW, nowMs);
	} else if (current == PowerState::NORMAL && _lowAlertActive) {
		_lowAlertActive = !publishStateEvent(
			constants::EventID::BATTERY_NORMAL, nowMs);
	}
}

bool PowerMonitor::publishStateEvent(constants::EventID eventId, uint64_t nowMs)
{
	if (_publisher == nullptr) return true;
	const constants::PublishResult result =
		_publisher->publish({eventId, nowMs, 0U});
	if (result != constants::PublishResult::OK && _logger != nullptr) {
		_logger->warn(logging::TAG_POWER,
					  "publication evenement batterie echouee: id=%u result=%u",
					  static_cast<unsigned int>(eventId),
					  static_cast<unsigned int>(result));
	}
	return result == constants::PublishResult::OK;
}

void PowerMonitor::reportSensorFault()
{
	if (_sensorFaultLogged || _logger == nullptr) return;
	_logger->warn(logging::TAG_POWER,
				  "mesure batterie INA219 indisponible; nouvelle tentative en cours");
	_sensorFaultLogged = true;
}

PowerState PowerMonitor::state() const
{
	return _enabled ? _voltagePolicy.state() : PowerState::MONITORING_DISABLED;
}
bool PowerMonitor::shouldSleep() const
{
	return project::FEATURE_POWER_MANAGER_ENABLED &&
		   state() == PowerState::CRITICAL;
}
bool PowerMonitor::readVoltage(float& voltage) const
{
	return _battery.readVoltage(voltage);
}
float PowerMonitor::batteryPercentage() const
{
	return _battery.readPercentage();
}

}  // namespace core
}  // namespace fortico
