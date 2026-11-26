#pragma once

#include <cstddef>
#include <cstdint>

#include "drivers/rtc/rtc_driver.h"
#include "drivers/sim7600/sim7600_idle_callback.h"
#include "constants/errors.h"
#include "hal/delay/delay_hal.h"
#include "hal/uart/uart_hal.h"
#include "interfaces/idriver.h"

#ifdef ESP32_TARGET
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

namespace fortico {
namespace core {
class Watchdog;
}
namespace drivers {

struct MqttIncomingMessage {
	uint8_t clientIndex;
	char topic[96];
	char payload[1024];
	std::size_t topicLength;
	std::size_t payloadLength;
	uint32_t receivedAtMonotonicMs;
};

class Sim7600Driver : public interfaces::IDriver {
public:
	enum class CommandFailure : uint8_t {
		NONE,
		INVALID,
		MUTEX_TIMEOUT,
		UART_WRITE,
		ERROR_RESPONSE,
		TIMEOUT,
	};

	Sim7600Driver(hal::UartHal& uartHal, hal::DelayHal& delayHal);

	constants::ErrorCode init() override;
	constants::ErrorCode poll() override;
	bool start() override;
	bool stop() override;
	bool isHealthy() const override;
	bool isInitialized() const override;
	void reset() override;

	bool sendCommand(const char* command, char* response,
					 std::size_t responseSize, uint32_t timeoutMs);
	bool sendCommand(const char* command, char* response,
					 std::size_t responseSize, uint32_t timeoutMs,
					 uint32_t mutexTimeoutMs);
	/// Attend l'URC final MQTT attendu ; un simple "OK" intermÃ©diaire ne suffit pas.
	bool sendMqttCommand(const char* command, const char* successfulUrc,
						 char* response, std::size_t responseSize,
						 uint32_t timeoutMs);
	/// Envoie une commande CMQTTxxx qui attend ensuite un topic/payload brut.
	bool beginMqttInput(const char* command, char* response,
					std::size_t responseSize, uint32_t timeoutMs);
	bool writeRaw(const uint8_t* data, std::size_t length,
				  char* response, std::size_t responseSize,
				  uint32_t timeoutMs);
	bool pollMqttIncoming(MqttIncomingMessage& message);
	bool takeMqttConnectionLost();
	bool testAt(uint32_t timeoutMs = 1000U);
	bool getModemInformation(char* information, std::size_t informationSize);
	bool isSimReady();
	bool hasSignal();
	bool isNetworkRegistered();
	bool hasOperator();
	bool hasRadioService();
	bool getRadioStatus(char* response, std::size_t responseSize);
	bool getImsi(char* response, std::size_t responseSize);
	bool setPreferredNetworkMode(uint8_t cnmpMode);
	bool isPacketAttached();
	bool waitForNetwork(uint32_t timeoutMs);
	bool configurePdp(const char* apn);
	bool activatePdp(uint32_t timeoutMs);
	bool getIpAddress(char* ipAddress, std::size_t ipAddressSize);
	bool isDataConnected() const;
	bool getNetworkDateTime(RtcDateTime& dateTime);
	bool hasCertificate(const char* certificateFile);
	bool deleteCertificate(const char* certificateFile);
	bool downloadCertificate(const char* certificateFile, const uint8_t* certData,
							 std::size_t certLen);
	bool lockTransaction(uint32_t timeoutMs);
	void unlockTransaction();
	void setWatchdog(core::Watchdog* watchdog);
	void setIdleCallback(Sim7600IdleCallback::Callback callback, void* context);
	CommandFailure lastCommandFailure() const;

private:
	bool sendCommandUntil(const char* command, const char* completionToken,
						  char* response, std::size_t responseSize,
						  uint32_t timeoutMs, uint32_t mutexTimeoutMs);
	bool sendDiagnosticCommand(const char* command, char* response,
						   std::size_t responseSize, uint32_t timeoutMs);
	static void feedCurrentTaskWatchdog(void* context);
	void serviceIdleCallbackIfDue(uint32_t& lastCallbackMs);
	void drainInput();
	void consumeIncomingByte(uint8_t byte);
	void resetIncomingParser();
	bool takeIncomingMessage(MqttIncomingMessage& message);

	hal::UartHal& _uartHal;
	hal::DelayHal& _delayHal;
	bool _initialized;
	bool _healthy;
	bool _active;
	bool _dataConnected;
	CommandFailure _lastCommandFailure;
	MqttIncomingMessage _incomingMessage;
	uint8_t _incomingParserState;
	std::size_t _incomingExpected;
	std::size_t _incomingPosition;
	std::size_t _incomingTopicTotal;
	std::size_t _incomingPayloadTotal;
	uint32_t _incomingLastByteMs;
	char _incomingLine[96];
	std::size_t _incomingLineLength;
	bool _incomingMessageReady;
	bool _incomingConnectionLost;
	char _incomingConnectionLostLine[96]{};
	Sim7600IdleCallback _idleCallback;
#ifdef ESP32_TARGET
	SemaphoreHandle_t _transactionMutex;
#endif
};

}  // namespace drivers
}  // namespace fortico
