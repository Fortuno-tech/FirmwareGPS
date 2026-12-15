#include "services/telemetry/telemetry_service.h"

#include <Arduino.h>
#include <cstring>
#include <cstdio>

#include "config/logging_config.h"
#include "services/mqtt/payload_builder.h"
#include "services/mqtt/mqtt_timestamp.h"
#include "utils/timer_utils.h"

namespace fortico {
namespace services {
namespace {

constexpr uint64_t kPeriodicStateMaxSilenceMs = 300000U;
constexpr uint64_t kCriticalBatteryMaxSilenceMs = 3600000U;
constexpr uint32_t kGpsPublishIntervalMs = 5000U;
constexpr uint32_t kTelemetryPublishIntervalMs = 10000U;

}  // namespace

TelemetryService::TelemetryService(managers::TelemetryManager& manager,
								   ITelemetrySink* sink,
								   const GpsService* gpsService,
								   const drivers::RtcDriver* rtcDriver,
								   ITemperatureSensor* temperatureSensor,
								   core::Logger* logger)
	: _manager(manager), _sink(sink), _logger(logger), _gpsService(gpsService),
	  _rtcDriver(rtcDriver), _temperatureSensor(temperatureSensor),
	  _mqttContext{}, _payload{}, _pendingPayload{},
	  _running(false), _hasPendingPayload(false),
	  _publishIntervalMs(kTelemetryPublishIntervalMs), _lastPublishMs(0U),
	  _lastEnqueueAttemptMs(0U),
	  _lastGpsPublishMs(0U), _lastFuelPublishMs(0U),
	  _lastBatteryPublishMs(0U),
	  _activeTracking(false) {}

bool TelemetryService::start()
{
	_manager.init();
	if (_sink != nullptr && !_sink->begin()) {
		Serial.println("[TELEMETRY][ERROR] telemetry handoff initialization failed");
		return false;
	}
	_running = true;
	_lastPublishMs = 0U;
	_lastEnqueueAttemptMs = 0U;
	_lastGpsPublishMs = 0U;
	_lastFuelPublishMs = 0U;
	_lastBatteryPublishMs = 0U;
	_fuelStateCoalescer.reset();
	_batteryStateCoalescer.reset();
	_fuelSuppressedCount = 0U;
	_batterySuppressedCount = 0U;
	_hasPendingPayload = false;
	return true;
}

void TelemetryService::stop()
{
	_running = false;
	_activeTracking = false;
}

bool TelemetryService::isRunning() const { return _running; }

void TelemetryService::setActiveTracking(bool active)
{
	_activeTracking = active;
}

bool TelemetryService::isActiveTracking() const
{
	return _activeTracking;
}

void TelemetryService::setPublishInterval(uint32_t intervalMs)
{
	_publishIntervalMs = intervalMs;
}

bool TelemetryService::forcePublish()
{
	const uint64_t publishStartMs = utils::Timer::millis();
	if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
		Serial.printf("[PERF][TELEMETRY] forcePublish START t=%llu\n",
				  static_cast<unsigned long long>(publishStartMs));
	}
	if (!_running) return false;
	if (_gpsService != nullptr) _manager.setGps(_gpsService->data());
	_manager.update();
	if (!_hasPendingPayload) {
		if (_rtcDriver == nullptr ||
			!MqttContext::build(_mqttContext, *_rtcDriver) ||
			!PayloadBuilder::telemetry(_manager.packet(), _mqttContext,
										_pendingPayload, sizeof(_pendingPayload))) {
			return false;
		}
		_hasPendingPayload = true;
		std::strncpy(_payload, _pendingPayload, sizeof(_payload) - 1U);
	}
	if (_sink != nullptr) {
		const uint64_t enqueueStartMs = utils::Timer::millis();
		_lastEnqueueAttemptMs = enqueueStartMs;
		if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
			Serial.printf("[PERF][MQTT_BUILD] handoff START t=%llu\n",
					  static_cast<unsigned long long>(enqueueStartMs));
		}
		const bool enqueued = _sink->publish(
			_pendingPayload, std::strlen(_pendingPayload), true);
		if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
			Serial.printf("[PERF][MQTT_BUILD] handoff END duration=%llu result=%s\n",
					  static_cast<unsigned long long>(utils::Timer::millis() - enqueueStartMs),
					  enqueued ? "true" : "false");
		}
		if (enqueued) {
			_lastPublishMs = utils::Timer::millis();
			_hasPendingPayload = false;
		} else {
			Serial.println("[TELEMETRY][ERROR] handoff queue rejected payload; retaining for retry");
		}
		if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
			Serial.printf("[PERF][TELEMETRY] forcePublish END duration=%llu result=%s\n",
					  static_cast<unsigned long long>(utils::Timer::millis() - publishStartMs),
					  enqueued ? "true" : "false");
		}
		return enqueued;
	}
	Serial.println("[TELEMETRY][ERROR] no telemetry sink; payload was not persisted");
	if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
		Serial.printf("[PERF][TELEMETRY] forcePublish END duration=%llu result=false\n",
				  static_cast<unsigned long long>(utils::Timer::millis() - publishStartMs));
	}
	return false;
}

bool TelemetryService::publishBatterySnapshot()
{
	if (!_running || _rtcDriver == nullptr) return false;
	if (_gpsService != nullptr) _manager.setGps(_gpsService->data());
	_manager.update();
	if (!MqttContext::build(_mqttContext, *_rtcDriver)) return false;

	char batteryPayload[512]{};
	char batteryState[TelemetryStateCoalescer::kSignatureCapacity]{};
	const auto& battery = _manager.packet().battery;
	const int stateLength = std::snprintf(
		batteryState, sizeof(batteryState), "%u|%.2f|%.2f|%u",
		battery.available ? 1U : 0U,
		static_cast<double>(battery.voltage),
		static_cast<double>(battery.percentage),
		battery.isCritical ? 1U : 0U);
	if (stateLength < 0 ||
		static_cast<std::size_t>(stateLength) >= sizeof(batteryState)) {
		Serial.println("[TELEMETRY][ERROR] unable to format battery snapshot");
		return false;
	}
	if (!PayloadBuilder::battery(_manager.packet(), _mqttContext,
								 batteryPayload, sizeof(batteryPayload))) {
		return false;
	}
	return enqueuePeriodicState(
		"battery", batteryPayload, std::strlen(batteryPayload), batteryState,
		_batteryStateCoalescer, _batterySuppressedCount,
		utils::Timer::millis(), battery.isCritical
			? kCriticalBatteryMaxSilenceMs
			: kPeriodicStateMaxSilenceMs);
}

void TelemetryService::setRelay(types::RelayState relay)
{
	_manager.setRelay(relay);
}

void TelemetryService::setAuthentication(types::AuthenticationResult result)
{
	_manager.setAuthentication(result);
}

void TelemetryService::setFuel(const types::FuelLevel& fuel)
{
	_manager.setFuel(fuel);
}

bool TelemetryService::enqueueChannel(const char* channel, const char* payload,
									  std::size_t length, bool highPriority)
{
	const bool accepted = _sink != nullptr &&
		_sink->publishChannel(channel, payload, length, highPriority);
	if (!accepted) {
		Serial.printf("[TELEMETRY][ERROR] handoff queue rejected channel=%s\n",
				  channel == nullptr ? "(null)" : channel);
	}
	return accepted;
}

bool TelemetryService::enqueuePeriodicState(
	const char* channel, const char* payload, std::size_t length,
	const char* signature, TelemetryStateCoalescer& coalescer,
	uint32_t& suppressedCount, uint64_t nowMs, uint64_t maxSilenceMs)
{
	if (!coalescer.shouldPublish(signature, nowMs,
								 maxSilenceMs)) {
		++suppressedCount;
		return true;
	}
	if (_sink == nullptr ||
		!_sink->publishLatestChannel(channel, payload, length)) {
		Serial.printf("[TELEMETRY][ERROR] latest-state mailbox rejected channel=%s\n",
					  channel == nullptr ? "(null)" : channel);
		return false;
	}
	if (suppressedCount > 0U) {
		Serial.printf("[TELEMETRY][COALESCE] channel=%s suppressed=%lu\n",
					  channel,
					  static_cast<unsigned long>(suppressedCount));
		suppressedCount = 0U;
	}
	if (!coalescer.recordPublished(signature, nowMs)) {
		coalescer.reset();
		Serial.printf("[TELEMETRY][ERROR] state signature too long for channel=%s\n",
					  channel == nullptr ? "(null)" : channel);
		return true;
	}
	if (_logger != nullptr) {
		_logger->debug(logging::TAG_TELEMETRY,
					   "snapshot queued channel=%s state=%s", channel, signature);
	}
	return true;
}

bool TelemetryService::publishRfid(const char* uid, bool authorized,
							   const drivers::RtcDateTime* eventTime)
{
	if (_sink == nullptr || _rtcDriver == nullptr ||
		!MqttContext::build(_mqttContext, *_rtcDriver)) return false;
	if (eventTime != nullptr && MqttTimestamp::format(
			*eventTime, _mqttContext.timestamp, sizeof(_mqttContext.timestamp))) {
		_mqttContext.timestampValid = true;
	}
	char payload[512]{};
	if (!PayloadBuilder::rfid(uid, authorized, _mqttContext,
							 payload, sizeof(payload))) return false;
	return enqueueChannel("rfid", payload, std::strlen(payload), true);
}

bool TelemetryService::publishEngine(types::RelayState relay, bool authorized)
{
	if (_sink == nullptr || _rtcDriver == nullptr ||
		!MqttContext::build(_mqttContext, *_rtcDriver)) return false;
	char payload[512]{};
	if (!PayloadBuilder::engine(relay, authorized, _mqttContext,
								payload, sizeof(payload))) return false;
	return enqueueChannel("engine", payload, std::strlen(payload), true);
}

bool TelemetryService::publishCommandExecution(const char* id,
											  const char* command,
											  bool success,
											  const char* error,
											  types::RelayState relayState)
{
	if (_sink == nullptr || _rtcDriver == nullptr ||
		!MqttContext::build(_mqttContext, *_rtcDriver)) return false;
	char payload[768]{};
	if (!PayloadBuilder::commandExecution(
			_mqttContext, id, command, success, error, relayState,
			payload, sizeof(payload))) return false;
	return enqueueChannel("engine", payload, std::strlen(payload), true);
}

bool TelemetryService::publishAlarm(const types::AlertEvent& alert)
{
	if (_sink == nullptr || _rtcDriver == nullptr ||
		!MqttContext::build(_mqttContext, *_rtcDriver)) return false;
	char payload[512]{};
	if (!PayloadBuilder::alarm(alert, _mqttContext,
							 payload, sizeof(payload))) return false;
	return enqueueChannel("alarm", payload, std::strlen(payload), true);
}

bool TelemetryService::publishButtonPress()
{
	if (_sink == nullptr || _rtcDriver == nullptr ||
		!MqttContext::build(_mqttContext, *_rtcDriver)) return false;
	char payload[384]{};
	if (!PayloadBuilder::buttonPress(_mqttContext, payload, sizeof(payload))) {
		return false;
	}
	return enqueueChannel("button", payload, std::strlen(payload), true);
}

bool TelemetryService::publishStatus(bool mqttConnected, bool simConnected,
								 bool gpsConnected, bool sdMounted)
{
	if (_sink == nullptr || _rtcDriver == nullptr ||
		!MqttContext::build(_mqttContext, *_rtcDriver)) return false;
	float temperature = 0.0F;
	const bool temperatureValid = _temperatureSensor != nullptr &&
		_temperatureSensor->readCelsius(temperature);
	char payload[768]{};
	if (!PayloadBuilder::status(
			_mqttContext, millis() / 1000U, ESP.getFreeHeap(), mqttConnected,
			simConnected, gpsConnected, sdMounted, temperatureValid, temperature,
			payload, sizeof(payload))) return false;
	return enqueueChannel("status", payload, std::strlen(payload), false);
}

void TelemetryService::update()
{
	if (!_running) return;
	if (_gpsService != nullptr) _manager.setGps(_gpsService->data());
	_manager.update();

	const uint64_t nowMs = utils::Timer::millis();
	const bool hasValidClock = _rtcDriver != nullptr &&
		MqttContext::build(_mqttContext, *_rtcDriver) &&
		_mqttContext.timestampValid;
	if (!hasValidClock) return;

	if (nowMs - _lastFuelPublishMs >= 30000U) {
		_lastFuelPublishMs = nowMs;
		{
			char fuelPayload[512]{};
			char fuelState[TelemetryStateCoalescer::kSignatureCapacity]{};
			const auto& fuel = _manager.packet().fuel;
			const int stateLength = std::snprintf(
				fuelState, sizeof(fuelState), "%.2f|%.2f|%u",
				static_cast<double>(fuel.liters),
				static_cast<double>(fuel.percentage),
				fuel.anomalyDetected ? 1U : 0U);
			if (stateLength < 0 ||
				static_cast<std::size_t>(stateLength) >= sizeof(fuelState)) {
				Serial.println("[TELEMETRY][ERROR] unable to format fuel state signature");
				_fuelStateCoalescer.reset();
				_fuelSuppressedCount = 0U;
				if (PayloadBuilder::fuel(_manager.packet(), _mqttContext,
										 fuelPayload, sizeof(fuelPayload))) {
					enqueueChannel("fuel", fuelPayload,
								   std::strlen(fuelPayload), false);
				}
			} else if (PayloadBuilder::fuel(
						   _manager.packet(), _mqttContext,
						   fuelPayload, sizeof(fuelPayload))) {
				enqueuePeriodicState("fuel", fuelPayload,
									 std::strlen(fuelPayload), fuelState,
									 _fuelStateCoalescer,
									 _fuelSuppressedCount, nowMs,
									 kPeriodicStateMaxSilenceMs);
			}
		}
	}
	if (nowMs - _lastBatteryPublishMs >= 30000U) {
		_lastBatteryPublishMs = nowMs;
		{
			char batteryPayload[512]{};
			char batteryState[TelemetryStateCoalescer::kSignatureCapacity]{};
			const auto& battery = _manager.packet().battery;
			const int stateLength = std::snprintf(
				batteryState, sizeof(batteryState), "%u|%.2f|%.2f|%u",
				battery.available ? 1U : 0U,
				static_cast<double>(battery.voltage),
				static_cast<double>(battery.percentage),
				battery.isCritical ? 1U : 0U);
			if (stateLength < 0 ||
				static_cast<std::size_t>(stateLength) >= sizeof(batteryState)) {
				Serial.println("[TELEMETRY][ERROR] unable to format battery state signature");
				_batteryStateCoalescer.reset();
				_batterySuppressedCount = 0U;
				if (PayloadBuilder::battery(
						_manager.packet(), _mqttContext,
						batteryPayload, sizeof(batteryPayload))) {
					enqueueChannel("battery", batteryPayload,
								   std::strlen(batteryPayload), false);
				}
			} else if (PayloadBuilder::battery(
						   _manager.packet(), _mqttContext,
						   batteryPayload, sizeof(batteryPayload))) {
				enqueuePeriodicState("battery", batteryPayload,
									 std::strlen(batteryPayload), batteryState,
									 _batteryStateCoalescer,
									 _batterySuppressedCount, nowMs,
									 battery.isCritical
										? kCriticalBatteryMaxSilenceMs
										: kPeriodicStateMaxSilenceMs);
			}
		}
	}

	// Publication GPS independante toutes les 5 s uniquement si fix valide != (0, 0).
	if (nowMs - _lastGpsPublishMs >= kGpsPublishIntervalMs) {
		_lastGpsPublishMs = nowMs;
		const auto& gpsData = _manager.packet().gps;
		const bool hasPosition = gpsData.fixValid &&
			(gpsData.latitude != 0.0 || gpsData.longitude != 0.0);
		if (hasPosition) {
			char gpsPayload[1024]{};
			if (PayloadBuilder::gps(_manager.packet(), _mqttContext,
									gpsPayload, sizeof(gpsPayload))) {
				enqueueChannel("gps", gpsPayload,
							   std::strlen(gpsPayload), false);
			}
		}
	}

	// Publication telemetry toutes les 10 s (_publishIntervalMs par defaut).
	if (!_hasPendingPayload && nowMs - _lastPublishMs < _publishIntervalMs) return;
	if (_hasPendingPayload &&
		nowMs - _lastEnqueueAttemptMs < 1000U) return;

	if (!_hasPendingPayload) {
		if (_rtcDriver == nullptr ||
			!MqttContext::build(_mqttContext, *_rtcDriver) ||
			!PayloadBuilder::telemetry(_manager.packet(), _mqttContext,
										_pendingPayload, sizeof(_pendingPayload))) {
			return;
		}
		_hasPendingPayload = true;
		std::strncpy(_payload, _pendingPayload, sizeof(_payload) - 1U);
	}
	_lastEnqueueAttemptMs = nowMs;
	if (_sink == nullptr) {
		Serial.println("[TELEMETRY][ERROR] no telemetry sink; retaining payload");
		return;
	}
	if (!_sink->publish(_pendingPayload, std::strlen(_pendingPayload), false)) {
		Serial.println("[TELEMETRY][ERROR] handoff queue rejected payload; retaining for retry");
		return;
	}
	_hasPendingPayload = false;
	_lastPublishMs = nowMs;
}

const char* TelemetryService::lastPayload() const { return _payload; }

}  // namespace services
}  // namespace fortico
