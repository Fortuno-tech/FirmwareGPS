#include "services/mqtt/payload_builder.h"

#include <cstdio>
#include <cstring>

#include "config/hardware_config.h"
#include "utils/timer_utils.h"

namespace fortico {
namespace services {

namespace {

struct EscapedContext {
	char deviceId[64];
	char vehicleId[40];
	char firmware[64];
};

bool escapeJson(const char* input, char* output, std::size_t outputSize)
{
	if (input == nullptr || output == nullptr || outputSize == 0U) return false;
	std::size_t written = 0U;
	for (std::size_t index = 0U; input[index] != '\0'; ++index) {
		const unsigned char character = static_cast<unsigned char>(input[index]);
		const char* escaped = nullptr;
		char unicode[7]{};
		switch (character) {
			case '"': escaped = "\\\""; break;
			case '\\': escaped = "\\\\"; break;
			case '\b': escaped = "\\b"; break;
			case '\f': escaped = "\\f"; break;
			case '\n': escaped = "\\n"; break;
			case '\r': escaped = "\\r"; break;
			case '\t': escaped = "\\t"; break;
			default: break;
		}
		if (escaped != nullptr) {
			const std::size_t length = std::strlen(escaped);
			if (written + length + 1U > outputSize) return false;
			std::memcpy(output + written, escaped, length);
			written += length;
		} else if (character < 0x20U) {
			std::snprintf(unicode, sizeof(unicode), "\\u%04X", character);
			if (written + 6U + 1U > outputSize) return false;
			std::memcpy(output + written, unicode, 6U);
			written += 6U;
		} else {
			if (written + 2U > outputSize) return false;
			output[written++] = static_cast<char>(character);
		}
	}
	output[written] = '\0';
	return true;
}

bool writeTimestamp(const MqttDeviceContext& context, char* output,
					   std::size_t outputSize)
{
	if (output == nullptr || outputSize == 0U) return false;
	if (!context.timestampValid) {
		return std::snprintf(output, outputSize, "null") > 0;
	}
	const int written = std::snprintf(output, outputSize, "\"%s\"",
									 context.timestamp);
	return written > 0 && static_cast<std::size_t>(written) < outputSize;
}

bool validContext(const MqttDeviceContext& context)
{
	return context.deviceId[0] != '\0' && context.vehicleId != nullptr &&
		context.firmware != nullptr;
}

bool prepareContext(const MqttDeviceContext& context, EscapedContext& output)
{
	return validContext(context) &&
		escapeJson(context.deviceId, output.deviceId, sizeof(output.deviceId)) &&
		escapeJson(context.vehicleId, output.vehicleId, sizeof(output.vehicleId)) &&
		escapeJson(context.firmware, output.firmware, sizeof(output.firmware));
}

bool formatBatteryValues(const types::BatteryState& battery, char* voltage,
						 std::size_t voltageSize, char* percentage,
						 std::size_t percentageSize)
{
	if (voltage == nullptr || voltageSize == 0U || percentage == nullptr ||
		percentageSize == 0U) return false;
	if (!battery.available) {
		return std::snprintf(voltage, voltageSize, "null") > 0 &&
			std::snprintf(percentage, percentageSize, "null") > 0;
	}
	const int voltageLength = std::snprintf(
		voltage, voltageSize, "%.2f", battery.voltage);
	const int percentageLength = std::snprintf(
		percentage, percentageSize, "%.2f", battery.percentage);
	return voltageLength >= 0 &&
		static_cast<std::size_t>(voltageLength) < voltageSize &&
		percentageLength >= 0 &&
		static_cast<std::size_t>(percentageLength) < percentageSize;
}

}  // namespace

bool PayloadBuilder::telemetry(const types::TelemetryPacket& packet,
							   const char* deviceId, const char* vehicleId,
							   const char* timestampIso, char* output,
							   std::size_t outputSize)
{
	if (deviceId == nullptr || vehicleId == nullptr || timestampIso == nullptr ||
		output == nullptr || outputSize == 0U) return false;
	char batteryVoltage[24]{};
	char batteryPercentage[24]{};
	if (!formatBatteryValues(packet.battery, batteryVoltage,
							 sizeof(batteryVoltage), batteryPercentage,
							 sizeof(batteryPercentage))) return false;
	const int written = std::snprintf(output, outputSize,
		"{\"deviceId\":\"%s\",\"vehicleId\":\"%s\",\"timestamp\":\"%s\",\"seq\":%lu,\"gps\":{\"latitude\":%.7f,\"longitude\":%.7f,\"altitude\":%.1f,\"speed\":%.2f,\"heading\":%.1f,\"satellites\":%u,\"hdop\":%.2f,\"pdop\":%.2f,\"fix\":%s},\"fuel\":{\"liters\":%.2f,\"level\":%.2f,\"alarm\":%s},\"battery\":{\"available\":%s,\"voltage\":%s,\"percentage\":%s,\"critical\":%s},\"temperature\":null,\"relay\":%u,\"auth\":%u}",
		deviceId, vehicleId, timestampIso,
		static_cast<unsigned long>(packet.seq),
		packet.gps.latitude, packet.gps.longitude, packet.gps.altitudeMeters,
		packet.gps.speedKmh, packet.gps.headingDeg,
		static_cast<unsigned int>(packet.gps.satellites),
		packet.gps.hdop,
		packet.gps.pdop,
		packet.gps.fixValid ? "true" : "false",
		packet.fuel.liters, packet.fuel.percentage,
		packet.fuel.anomalyDetected ? "true" : "false",
		packet.battery.available ? "true" : "false",
		batteryVoltage, batteryPercentage,
		packet.battery.available && packet.battery.isCritical ? "true" : "false",
		static_cast<unsigned int>(packet.relay),
		static_cast<unsigned int>(packet.lastAuthResult));
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::telemetry(const types::TelemetryPacket& packet,
							   const MqttDeviceContext& context,
							   char* output, std::size_t outputSize)
{
	EscapedContext escaped{};
	if (output == nullptr || outputSize == 0U || !prepareContext(context, escaped)) return false;
	char timestampJson[32]{};
	if (context.timestampValid) {
		const int timestampWritten = std::snprintf(
			timestampJson, sizeof(timestampJson), "\"%s\"", context.timestamp);
		if (timestampWritten < 0 ||
			static_cast<std::size_t>(timestampWritten) >= sizeof(timestampJson)) {
			return false;
		}
	} else {
		std::snprintf(timestampJson, sizeof(timestampJson), "null");
	}
	char batteryVoltage[24]{};
	char batteryPercentage[24]{};
	if (!formatBatteryValues(packet.battery, batteryVoltage,
							 sizeof(batteryVoltage), batteryPercentage,
							 sizeof(batteryPercentage))) return false;
	const float speedKmh = packet.gps.speedKmh < 0.0F ? 0.0F : packet.gps.speedKmh;
	const float headingDeg = packet.gps.headingDeg < 0.0F ? 0.0F : packet.gps.headingDeg;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"gps\":{\"latitude\":%.7f,\"longitude\":%.7f,\"altitude\":%.1f,\"speed\":%.2f,\"heading\":%.1f,\"satellites\":%u,\"fix\":%s},\"fuel\":{\"liters\":%.2f,\"percentage\":%.2f,\"anomaly\":%s},\"battery\":{\"available\":%s,\"voltage\":%s,\"percentage\":%s,\"critical\":%s},\"rfid\":{\"driverId\":null,\"authorized\":%s},\"engine\":{\"relay\":%s,\"engineRunning\":null},\"network\":null,\"sdcard\":null,\"firmware\":\"%s\"}",
		escaped.deviceId,
		timestampJson,
		packet.gps.latitude, packet.gps.longitude, packet.gps.altitudeMeters,
		speedKmh, headingDeg,
		static_cast<unsigned int>(packet.gps.satellites),
		packet.gps.fixValid ? "true" : "false", packet.fuel.liters,
		packet.fuel.percentage, packet.fuel.anomalyDetected ? "true" : "false",
		packet.battery.available ? "true" : "false",
		batteryVoltage, batteryPercentage,
		packet.battery.available && packet.battery.isCritical ? "true" : "false",
		packet.lastAuthResult == types::AuthenticationResult::AUTHORIZED ? "true" : "false",
		packet.relay == types::RelayState::ENGAGED ? "true" : "false",
		escaped.firmware);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::gps(const types::TelemetryPacket& packet,
						 const MqttDeviceContext& context,
						 char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	char fixAgeMs[24]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) || !writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	bool fixUsable = false;
	if (packet.gps.hasLastFix) {
		const uint32_t ageMs = utils::Timer::millis() -
			static_cast<uint32_t>(packet.gps.timestamp);
		std::snprintf(fixAgeMs, sizeof(fixAgeMs), "%lu",
				  static_cast<unsigned long>(ageMs));
		fixUsable = packet.gps.fixValid &&
			ageMs < hardware::GPS_LAST_FIX_MAX_AGE_MS;
	} else {
		std::snprintf(fixAgeMs, sizeof(fixAgeMs), "null");
	}
	const float speedKmh = packet.gps.speedKmh < 0.0F ? 0.0F : packet.gps.speedKmh;
	const float headingDeg = packet.gps.headingDeg < 0.0F ? 0.0F : packet.gps.headingDeg;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"latitude\":%.7f,\"longitude\":%.7f,\"altitude\":%.1f,\"speed\":%.2f,\"heading\":%.1f,\"satellites\":%u,\"fix\":%s,\"fixAgeMs\":%s}",
		escaped.deviceId, timestamp, packet.gps.latitude,
		packet.gps.longitude, packet.gps.altitudeMeters, speedKmh,
		headingDeg, static_cast<unsigned int>(packet.gps.satellites),
		fixUsable ? "true" : "false", fixAgeMs);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::fuel(const types::TelemetryPacket& packet,
						  const MqttDeviceContext& context,
						  char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) || !writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"liters\":%.2f,\"percentage\":%.2f,\"anomaly\":%s}",
		escaped.deviceId, timestamp, packet.fuel.liters,
		packet.fuel.percentage, packet.fuel.anomalyDetected ? "true" : "false");
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::battery(const types::TelemetryPacket& packet,
							 const MqttDeviceContext& context,
							 char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) || !writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	char batteryVoltage[24]{};
	char batteryPercentage[24]{};
	if (!formatBatteryValues(packet.battery, batteryVoltage,
							 sizeof(batteryVoltage), batteryPercentage,
							 sizeof(batteryPercentage))) return false;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"available\":%s,\"voltage\":%s,\"percentage\":%s,\"critical\":%s}",
		escaped.deviceId, timestamp,
		packet.battery.available ? "true" : "false",
		batteryVoltage, batteryPercentage,
		packet.battery.available && packet.battery.isCritical ? "true" : "false");
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::rfid(const char* uid, bool authorized,
						  const MqttDeviceContext& context,
						  char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	char escapedUid[64]{};
	if (!prepareContext(context, escaped) || uid == nullptr ||
		!escapeJson(uid, escapedUid, sizeof(escapedUid)) ||
		!writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"badgeUid\":\"%s\",\"uid\":\"%s\",\"authorized\":%s}",
		escaped.deviceId, timestamp, escapedUid, escapedUid,
		authorized ? "true" : "false");
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::engine(types::RelayState relay, bool authorized,
							const MqttDeviceContext& context,
							char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) || !writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"relay\":%s,\"engineRunning\":null,\"authorized\":%s}",
		escaped.deviceId, timestamp,
		relay == types::RelayState::ENGAGED ? "true" : "false",
		authorized ? "true" : "false");
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::alarm(const types::AlertEvent& alert,
						   const MqttDeviceContext& context,
						   char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) || !writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	const char* type = "UNKNOWN";
	const char* reason = "UNKNOWN";
	switch (alert.code) {
		case types::AlertCode::AUTH_DENIED:
			type = "UNAUTHORIZED_DRIVER";
			reason = "AUTHENTICATION_DENIED";
			break;
		case types::AlertCode::SOS_BUTTON:
			type = "SOS";
			reason = "SOS_BUTTON_PRESSED";
			break;
		case types::AlertCode::BATTERY_LOW:
			type = "LOW_BATTERY";
			reason = "BATTERY_CRITICAL";
			break;
		case types::AlertCode::FUEL_ANOMALY:
			type = "LOW_FUEL";
			reason = "FUEL_ANOMALY";
			break;
		case types::AlertCode::GPS_LOST:
			type = "GPS_LOST";
			reason = "GPS_SIGNAL_LOST";
			break;
		case types::AlertCode::NETWORK_LOST:
			type = "NETWORK_LOST";
			reason = "CELLULAR_NETWORK_LOST";
			break;
		case types::AlertCode::RELAY_FAULT:
			type = "ENGINE_BLOCKED";
			reason = "RELAY_FAULT";
			break;
		case types::AlertCode::DIAGNOSTIC_WARNING:
			type = "DIAGNOSTIC_WARNING";
			reason = "DIAGNOSTIC_WARNING";
			break;
	}
	const char* severity = "LOW";
	if (alert.severity == types::AlertSeverity::MEDIUM) severity = "MEDIUM";
	if (alert.severity == types::AlertSeverity::HIGH_SEVERITY) severity = "HIGH";
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"type\":\"%s\",\"reason\":\"%s\",\"severity\":\"%s\",\"active\":true}",
		escaped.deviceId, timestamp, type, reason, severity);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::buttonPress(const MqttDeviceContext& context,
								 char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) ||
		!writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"timestamp\":%s,\"button\":\"SOS\",\"event\":\"pressed\",\"reason\":\"SOS_BUTTON_PRESSED\",\"pressed\":true}",
		escaped.deviceId, timestamp);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::status(const MqttDeviceContext& context, uint32_t uptime,
							uint32_t freeHeap, bool mqttConnected, bool simConnected,
							bool gpsConnected, bool sdMounted, bool temperatureValid,
							float boxTemperature, char* output, std::size_t outputSize)
{
	char timestamp[32]{};
	EscapedContext escaped{};
	if (!prepareContext(context, escaped) || !writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	char temperature[24]{};
	if (temperatureValid) {
		std::snprintf(temperature, sizeof(temperature), "%.2f", boxTemperature);
	} else {
		std::snprintf(temperature, sizeof(temperature), "null");
	}
	const int written = std::snprintf(
		output, outputSize,
		"{\"deviceId\":\"%s\",\"uptime\":%lu,\"freeHeap\":%lu,\"boxTemperature\":%s,\"wifi\":false,\"mqtt\":%s,\"sim\":\"%s\",\"gps\":\"%s\",\"sd\":\"%s\",\"timestamp\":%s,\"firmware\":\"%s\"}",
		escaped.deviceId,
		static_cast<unsigned long>(uptime), static_cast<unsigned long>(freeHeap),
		temperature,
		mqttConnected ? "true" : "false", simConnected ? "ServiceRunning" : "ServiceStopped",
		gpsConnected ? "ServiceRunning" : "ServiceStopped", sdMounted ? "Healthy" : "Unavailable",
		timestamp, escaped.firmware);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::commandAck(const MqttDeviceContext& context,
								const char* id, const char* command, bool success,
								const char* error, char* output,
								std::size_t outputSize)
{
	(void)id;
	EscapedContext escaped{};
	char timestamp[32]{};
	char escapedCommand[48]{};
	if (!prepareContext(context, escaped) || command == nullptr ||
		!escapeJson(command, escapedCommand, sizeof(escapedCommand)) ||
		!writeTimestamp(context, timestamp, sizeof(timestamp))) return false;

	const char* result = "FAILED";
	if (success) {
		result = "EXECUTED";
	} else if (error != nullptr &&
			   (std::strcmp(error, "LOCAL_AUTH_REQUIRED") == 0 ||
				std::strcmp(error, "KILL_LATCHED") == 0 ||
				std::strcmp(error, "KILL_MOTION_UNSAFE") == 0 ||
				std::strcmp(error, "CONTROL_POLICY_REJECTED") == 0 ||
				std::strcmp(error, "BADGE_ALREADY_PRESENT") == 0 ||
				std::strcmp(error, "BADGE_NOT_FOUND") == 0)) {
		result = "IGNORED";
	}

	const int written = std::snprintf(
		output, outputSize,
		"{\"command\":\"%s\",\"result\":\"%s\",\"timestamp\":%s}",
		escapedCommand, result, timestamp);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

bool PayloadBuilder::commandExecution(const MqttDeviceContext& context,
									  const char* id, const char* command,
									  bool success, const char* error,
									  types::RelayState relayState,
									  char* output, std::size_t outputSize)
{
	EscapedContext escaped{};
	char timestamp[32]{};
	char escapedId[80]{};
	char escapedCommand[48]{};
	char escapedError[80]{};
	if (!prepareContext(context, escaped) || id == nullptr || command == nullptr ||
		!escapeJson(id, escapedId, sizeof(escapedId)) ||
		!escapeJson(command, escapedCommand, sizeof(escapedCommand)) ||
		!writeTimestamp(context, timestamp, sizeof(timestamp))) return false;
	if (error == nullptr) {
		std::snprintf(escapedError, sizeof(escapedError), "null");
	} else if (!escapeJson(error, escapedError, sizeof(escapedError))) {
		return false;
	}
	char errorJson[96]{};
	if (error == nullptr) std::snprintf(errorJson, sizeof(errorJson), "null");
	else std::snprintf(errorJson, sizeof(errorJson), "\"%s\"", escapedError);

	const char* relay = "UNKNOWN";
	switch (relayState) {
		case types::RelayState::LOCKED: relay = "LOCKED"; break;
		case types::RelayState::ENGAGED: relay = "ENGAGED"; break;
		case types::RelayState::EMERGENCY_CUT: relay = "EMERGENCY_CUT"; break;
	}
	const int written = std::snprintf(
		output, outputSize,
		"{\"event\":\"command_execution\",\"id\":\"%s\",\"deviceId\":\"%s\",\"timestamp\":%s,\"command\":\"%s\",\"success\":%s,\"error\":%s,\"relay\":\"%s\",\"firmware\":\"%s\"}",
		escapedId, escaped.deviceId, timestamp,
		escapedCommand, success ? "true" : "false", errorJson, relay,
		escaped.firmware);
	return written >= 0 && static_cast<std::size_t>(written) < outputSize;
}

}  // namespace services
}  // namespace fortico
