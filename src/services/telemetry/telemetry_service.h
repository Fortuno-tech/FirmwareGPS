#pragma once

#include <cstddef>
#include <cstdint>

#include "core/logger/logger.h"
#include "interfaces/iservice.h"
#include "services/telemetry/itelemetry_sink.h"
#include "services/telemetry/telemetry_state_coalescer.h"
#include "managers/telemetry_manager/telemetry_manager.h"
#include "services/mqtt/mqtt_context.h"
#include "services/gps/gps_service.h"
#include "drivers/rtc/rtc_driver.h"
#include "types/alert_types.h"
#include "types/auth_types.h"
#include "types/fuel_types.h"
#include "types/relay_types.h"
#include "services/temperature/temperature_sensor.h"

namespace fortico {
namespace services {

class TelemetryService : public interfaces::IService {
public:
	TelemetryService(managers::TelemetryManager& manager,
					 ITelemetrySink* sink = nullptr,
					 const GpsService* gpsService = nullptr,
					 const drivers::RtcDriver* rtcDriver = nullptr,
					 ITemperatureSensor* temperatureSensor = nullptr,
					 core::Logger* logger = nullptr);
	bool start() override;
	void stop() override;
	bool isRunning() const override;
	void update();
	const char* lastPayload() const;

	void setActiveTracking(bool active);
	bool isActiveTracking() const;
	void setPublishInterval(uint32_t intervalMs);
	bool forcePublish();
	bool publishBatterySnapshot();

	void setRelay(types::RelayState relay);
	void setAuthentication(types::AuthenticationResult result);
	void setFuel(const types::FuelLevel& fuel);
	bool publishRfid(const char* uid, bool authorized,
					const drivers::RtcDateTime* eventTime = nullptr);
	bool publishEngine(types::RelayState relay, bool authorized);
	bool publishCommandExecution(const char* id, const char* command,
							 bool success, const char* error,
							 types::RelayState relayState);
	bool publishAlarm(const types::AlertEvent& alert);
	bool publishButtonPress();
	bool publishStatus(bool mqttConnected, bool simConnected,
					   bool gpsConnected, bool sdMounted);

private:
	bool enqueueChannel(const char* channel, const char* payload,
						std::size_t length, bool highPriority);
	bool enqueuePeriodicState(const char* channel, const char* payload,
							  std::size_t length, const char* signature,
							  TelemetryStateCoalescer& coalescer,
							  uint32_t& suppressedCount,
							  uint64_t nowMs,
							  uint64_t maxSilenceMs);

	managers::TelemetryManager& _manager;
	ITelemetrySink* _sink;
	core::Logger* _logger;
	const GpsService* _gpsService;
	const drivers::RtcDriver* _rtcDriver;
	ITemperatureSensor* _temperatureSensor;
	MqttDeviceContext _mqttContext;
	char _payload[1024];
	char _pendingPayload[1024];
	bool _running;
	bool _hasPendingPayload;
	uint32_t _publishIntervalMs;
	uint64_t _lastPublishMs;
	uint64_t _lastEnqueueAttemptMs;
	uint64_t _lastSlowPublishMs;
	uint64_t _lastFuelPublishMs;
	uint64_t _lastBatteryPublishMs;
	TelemetryStateCoalescer _fuelStateCoalescer;
	TelemetryStateCoalescer _batteryStateCoalescer;
	uint32_t _fuelSuppressedCount = 0U;
	uint32_t _batterySuppressedCount = 0U;
	bool _activeTracking;
};

}  // namespace services
}  // namespace fortico
