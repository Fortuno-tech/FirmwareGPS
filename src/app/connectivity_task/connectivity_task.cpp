#include "app/connectivity_task/connectivity_task.hpp"

#include <cstring>
#include <memory>

#include "config/hardware_config.h"
#include "config/network_config.h"
#include "config/task_config.h"
#include "app/connectivity_task/apn_resolver.hpp"
#include "app/connectivity_task/network_wait_policy.hpp"
#include "app/connectivity_task/radio_fallback_policy.hpp"
#include "services/mqtt/mqtt_publish_task.h"
#include "services/security/provisioning_service.h"
#include "core/diagnostics/task_runtime_diagnostics.h"
#include "core/watchdog/watchdog_diagnostics.h"
#include "utils/timer_utils.h"

namespace fortico {
namespace app {

ConnectivityTask::ConnectivityTask(
	drivers::Sim7600PowerDriver& sim7600PowerDriver,
	drivers::Sim7600Driver& sim7600Driver,
	services::Sim7600Service& sim7600Service,
	services::GpsService& gpsService,
	services::SecurityService& securityService,
	drivers::RtcDriver& rtcDriver,
	middleware::CellularMqttClient& mqttClient,
	services::ProvisioningService& provisioningService,
	core::Logger& logger)
	: _sim7600Service(sim7600Service),
	  _sim7600PowerDriver(sim7600PowerDriver),
	  _sim7600Driver(sim7600Driver), _gpsService(gpsService),
	  _securityService(securityService),
	  _provisioningService(provisioningService), _rtcDriver(rtcDriver),
	  _mqttClient(mqttClient),
	  _logger(logger),
	  _statusEvents(xEventGroupCreate()),
	  _stoppedSemaphore(xSemaphoreCreateBinary()),
	  _taskStartGate(xSemaphoreCreateBinary()), _taskHandle(nullptr),
	  _watchdog(nullptr), _mqttPublishWorker(nullptr), _gpsStarted(false),
	  _apnAttemptIndex(0U),
	  _stopRequested(false), _networkEnabled(false), _requests(),
	  _provisioningQueue(xQueueCreate(1U, sizeof(ProvisioningRequest))),
	  _provisioningMutex(xSemaphoreCreateMutex()),
	  _provisioningComplete(xSemaphoreCreateBinary()),
	  _nextProvisioningId(0U), _provisioningCompletedId(0U),
	  _provisioningResult(false)
{
}

bool ConnectivityTask::start(bool enableNetwork)
{
	if (_taskHandle != nullptr) {
		if (enableNetwork) {
			_networkEnabled.store(true, std::memory_order_release);
			(void)xTaskNotify(_taskHandle, kWorkerWakeNotification, eSetBits);
		}
		return true;
	}
	if (_statusEvents == nullptr || _stoppedSemaphore == nullptr ||
		_taskStartGate == nullptr ||
		_provisioningQueue == nullptr || _provisioningMutex == nullptr ||
		_provisioningComplete == nullptr) return false;
	_stopRequested.store(false, std::memory_order_release);
	_networkEnabled.store(enableNetwork, std::memory_order_release);
	(void)xSemaphoreTake(_taskStartGate, 0U);
	(void)xSemaphoreTake(_stoppedSemaphore, 0U);
	if (xTaskCreatePinnedToCore(
			&ConnectivityTask::taskEntry, "ConnectivityTask",
			tasks::NETWORK_SERVICE_TASK_STACK_WORDS, this,
			tasks::NETWORK_SERVICE_TASK_PRIORITY, &_taskHandle,
			tasks::CORE_NETWORK) != pdTRUE) {
		_taskHandle = nullptr;
		return false;
	}
	core::reportTaskRuntimeConfiguration("ConnectivityTask", tasks::CORE_NETWORK,
										tasks::NETWORK_SERVICE_TASK_PRIORITY,
										_taskHandle);
	if (_watchdog != nullptr &&
		!_watchdog->registerTask(_taskHandle, "ConnectivityTask")) {
		vTaskDelete(_taskHandle);
		_taskHandle = nullptr;
		return false;
	}
	(void)xSemaphoreGive(_taskStartGate);
	return true;
}

void ConnectivityTask::stop()
{
	if (_taskHandle == nullptr) return;
	_stopRequested.store(true, std::memory_order_release);
	(void)xTaskNotify(_taskHandle, kWorkerWakeNotification, eSetBits);
	if (xSemaphoreTake(_stoppedSemaphore,
			pdMS_TO_TICKS(network_wait::kWorkerStopTimeoutMs)) == pdTRUE) {
		_taskHandle = nullptr;
	}
}

void ConnectivityTask::setWatchdog(core::Watchdog* watchdog)
{
	_watchdog = watchdog;
	_sim7600Driver.setWatchdog(watchdog);
}

void ConnectivityTask::setMqttPublishWorker(services::MqttPublishTask* worker)
{
	_mqttPublishWorker = worker;
}

void ConnectivityTask::pollGpsCallback(void* context)
{
	ConnectivityTask* self = static_cast<ConnectivityTask*>(context);
	if (self != nullptr && self->_gpsStarted) {
		self->feedWatchdog();
		forticoConnectivityBreadcrumb =
			core::watchdog_diagnostics::CONNECTIVITY_GNSS;
		self->_gpsService.update();
	}
}

void ConnectivityTask::requestReconnect()
{
	_requests.requestReconnect();
	if (_statusEvents != nullptr) {
		(void)xEventGroupClearBits(_statusEvents,
								   kNetworkConnected | kMqttConnected);
	}
	if (_taskHandle != nullptr) {
		(void)xTaskNotify(_taskHandle, kWorkerWakeNotification, eSetBits);
	}
}

bool ConnectivityTask::networkConnected() const
{
	return _statusEvents != nullptr &&
		   (xEventGroupGetBits(_statusEvents) & kNetworkConnected) != 0U;
}

bool ConnectivityTask::mqttConnected() const
{
	return _statusEvents != nullptr &&
		   (xEventGroupGetBits(_statusEvents) & kMqttConnected) != 0U;
}

bool ConnectivityTask::hasModemCertificate(const char* certificateName)
{
	if (certificateName == nullptr ||
		std::strlen(certificateName) >= kCertificateNameSize) return false;
	ProvisioningRequest request{};
	request.operation = ProvisioningOperation::CheckCertificate;
	std::strncpy(request.certificateName, certificateName,
				 sizeof(request.certificateName) - 1U);
	return submitProvisioningRequest(request);
}

bool ConnectivityTask::installModemCertificate(
	const char* certificateName, std::size_t expectedSize,
	const char* base64Data)
{
	if (certificateName == nullptr || base64Data == nullptr ||
		std::strlen(certificateName) >= kCertificateNameSize) return false;
	const std::size_t encodedLength = std::strlen(base64Data);
	if (encodedLength == 0U || encodedLength > kCertificateBase64Size) {
		return false;
	}
	ProvisioningRequest request{};
	request.operation = ProvisioningOperation::InstallCertificate;
	request.expectedSize = expectedSize;
	std::strncpy(request.certificateName, certificateName,
				 sizeof(request.certificateName) - 1U);
	request.base64Data = base64Data;
	return submitProvisioningRequest(request);
}

bool ConnectivityTask::submitProvisioningRequest(
	const ProvisioningRequest& request)
{
	if (_taskHandle == nullptr || _provisioningQueue == nullptr ||
		_provisioningMutex == nullptr || _provisioningComplete == nullptr ||
		xSemaphoreTake(_provisioningMutex,
			pdMS_TO_TICKS(network_wait::kProvisioningLockTimeoutMs)) != pdTRUE) {
		return false;
	}
	ProvisioningRequest queuedRequest = request;
	queuedRequest.requestId = _nextProvisioningId.fetch_add(
		1U, std::memory_order_relaxed) + 1U;
	if (queuedRequest.requestId == 0U) {
		queuedRequest.requestId = _nextProvisioningId.fetch_add(
			1U, std::memory_order_relaxed) + 1U;
	}
	(void)xSemaphoreTake(_provisioningComplete, 0U);
	if (xQueueSend(_provisioningQueue, &queuedRequest, 0U) != pdTRUE) {
		(void)xSemaphoreGive(_provisioningMutex);
		return false;
	}
	(void)xTaskNotify(_taskHandle, kWorkerWakeNotification, eSetBits);
	const uint32_t startedAtMs = utils::Timer::millis();
	bool completed = false;
	while (!network_wait::expired(
		startedAtMs, utils::Timer::millis(),
		network_wait::kProvisioningCompletionTimeoutMs)) {
		const uint32_t remainingMs = network_wait::remainingMs(
			startedAtMs, utils::Timer::millis(),
			network_wait::kProvisioningCompletionTimeoutMs);
		if (xSemaphoreTake(_provisioningComplete,
				pdMS_TO_TICKS(remainingMs)) != pdTRUE) {
			break;
		}
		if (_provisioningCompletedId.load(std::memory_order_acquire) ==
			queuedRequest.requestId) {
			completed = true;
			break;
		}
	}
	const bool result = completed &&
		_provisioningResult.load(std::memory_order_acquire);
	(void)xSemaphoreGive(_provisioningMutex);
	return result;
}

void ConnectivityTask::taskEntry(void* context)
{
	static_cast<ConnectivityTask*>(context)->run();
}

void ConnectivityTask::run()
{
	if (_taskStartGate == nullptr ||
		xSemaphoreTake(_taskStartGate,
			pdMS_TO_TICKS(network_wait::kWorkerStartupTimeoutMs)) != pdTRUE) {
		if (_watchdog != nullptr) {
			(void)_watchdog->unregisterTask(xTaskGetCurrentTaskHandle());
		}
		_taskHandle = nullptr;
		(void)xSemaphoreGive(_stoppedSemaphore);
		vTaskDelete(nullptr);
		return;
	}

	feedWatchdog();
	if (_sim7600PowerDriver.init() == constants::ErrorCode::OK &&
		_sim7600PowerDriver.start()) {
		feedWatchdog();
	}

	const uint32_t retryIntervalMs = hardware::OFFLINE_RETRY_INTERVAL_MS;
	const uint32_t networkRetryIntervalMs =
		network_wait::kNetworkRegistrationRetryMs;
	uint32_t lastModemAttemptMs = 0U;
	uint32_t lastNetworkAttemptMs = 0U;
	uint32_t lastNetworkCheckMs = 0U;
	uint32_t lastMqttAttemptMs = 0U;
	uint32_t lastTimeSyncMs = 0U;
	bool modemAttempted = false;
	bool diagnosticsAttempted = false;
	bool networkAttempted = false;
	bool networkCheckAttempted = false;
	bool mqttAttempted = false;
	radio_fallback::RadioFallbackState radioFallback{};
	bool timeSyncAttempted = false;
	bool timeSyncSucceeded = false;
	bool gpsAttempted = false;
	_gpsStarted = false;
	bool pendingCertificateAttempted = false;
	uint32_t lastGpsAttemptMs = 0U;

	while (!_stopRequested.load(std::memory_order_acquire)) {
		if (!_sim7600Service.isRunning()) {
			pendingCertificateAttempted = false;
		}
		const bool reconnectRequested = _requests.takeReconnectRequest();
		const uint32_t nowMs = static_cast<uint32_t>(utils::Timer::millis());
		if (reconnectRequested) {
			networkAttempted = false;
			mqttAttempted = false;
		}

		if (!_sim7600Service.isRunning() &&
			(!modemAttempted ||
			 nowMs - lastModemAttemptMs >= retryIntervalMs)) {
			if (_gpsStarted) {
				_gpsService.stop();
				_gpsStarted = false;
			}
			gpsAttempted = false;
			modemAttempted = true;
			lastModemAttemptMs = nowMs;
			forticoConnectivityBreadcrumb =
				core::watchdog_diagnostics::CONNECTIVITY_MODEM_START;
			bool modemStarted = _sim7600Service.start();
			if (!modemStarted &&
				_sim7600PowerDriver.isHealthy() &&
				!_sim7600PowerDriver.isPowerOnIssued() &&
				_sim7600PowerDriver.powerOn()) {
				modemStarted = _sim7600Service.start();
			}
			if (!modemStarted) {
				_logger.warn(logging::TAG_SIM7600,
							 "initialisation modem echouee; nouvelle tentative en arriere-plan");
			} else if (!pendingCertificateAttempted) {
				pendingCertificateAttempted = true;
				if (_provisioningService.hasPendingModemCertificate()) {
					std::unique_ptr<char[]> certificateBase64(new char[3073]{});
					const bool loaded =
						_provisioningService.loadPendingModemCertificate(
							certificateBase64.get(), 3073U);
					const bool certificateReady = loaded &&
						(_provisioningService.hasModemCertificate() ||
						 _provisioningService.installModemCertificate(
							 services::ProvisioningService::HiveMqCertFileName,
							 services::ProvisioningService::ExpectedHiveMqCertSize,
							 certificateBase64.get()));
					std::memset(certificateBase64.get(), 0, 3073U);
					if (certificateReady &&
						_provisioningService.clearPendingModemCertificate()) {
						_logger.info(logging::TAG_SIM7600,
									 "certificat CA de provisioning present sur le modem");
					} else {
						_logger.warn(logging::TAG_SIM7600,
									 "certificat CA de provisioning non installe; nouvelle tentative au prochain demarrage du modem");
					}
				}
			}
			if (modemStarted &&
				_networkEnabled.load(std::memory_order_acquire)) {
				services::Sim7600Diagnostics diagnostics{};
				forticoConnectivityBreadcrumb =
					core::watchdog_diagnostics::CONNECTIVITY_DIAGNOSTICS;
				const bool complete = _sim7600Service.runDiagnostics(diagnostics);
				diagnosticsAttempted = true;
				_logger.info(logging::TAG_SIM7600,
							 "diagnostic modem=%s SIM=%s signal=%s reseau=%s operateur=%s radio=%s attache=%s data=%s",
							 diagnostics.modemIdentified ? "ok" : "ko",
							 diagnostics.simReady ? "ok" : "ko",
							 diagnostics.signalAvailable ? "ok" : "ko",
							 diagnostics.networkRegistered ? "ok" : "ko",
							 diagnostics.operatorAvailable ? "ok" : "ko",
							 diagnostics.radioServiceAvailable ? "ok" : "ko",
							 diagnostics.packetAttached ? "ok" : "ko",
							 diagnostics.dataConnected ? "ok" : "ko");
				if (!complete) {
					_logger.warn(logging::TAG_SIM7600,
								 "diagnostic modem partiel");
				}
			}
		}

		if (_sim7600Service.isRunning()) {
			(void)processProvisioningRequest();
			if (!_networkEnabled.load(std::memory_order_acquire)) {
				publishStatus(false, false);
				feedWatchdog();
				uint32_t notification = 0U;
				(void)xTaskNotifyWait(0U, kWorkerWakeNotification,
									  &notification,
									  pdMS_TO_TICKS(
										  network_wait::kWorkerPollIntervalMs));
				continue;
			}
			if (!diagnosticsAttempted) {
				services::Sim7600Diagnostics diagnostics{};
				forticoConnectivityBreadcrumb =
					core::watchdog_diagnostics::CONNECTIVITY_DIAGNOSTICS;
				const bool complete = _sim7600Service.runDiagnostics(diagnostics);
				diagnosticsAttempted = true;
				_logger.info(logging::TAG_SIM7600,
							 "diagnostic modem=%s SIM=%s signal=%s reseau=%s operateur=%s radio=%s attache=%s data=%s",
							 diagnostics.modemIdentified ? "ok" : "ko",
							 diagnostics.simReady ? "ok" : "ko",
							 diagnostics.signalAvailable ? "ok" : "ko",
							 diagnostics.networkRegistered ? "ok" : "ko",
							 diagnostics.operatorAvailable ? "ok" : "ko",
							 diagnostics.radioServiceAvailable ? "ok" : "ko",
							 diagnostics.packetAttached ? "ok" : "ko",
							 diagnostics.dataConnected ? "ok" : "ko");
				if (!complete) {
					_logger.warn(logging::TAG_SIM7600,
								 "diagnostic modem partiel");
				}
			}
			if (!_gpsStarted && network_wait::retryDue(
					gpsAttempted, lastGpsAttemptMs, nowMs,
					hardware::GNSS_POLL_INTERVAL_MS)) {
				gpsAttempted = true;
				lastGpsAttemptMs = nowMs;
				forticoConnectivityBreadcrumb =
					core::watchdog_diagnostics::CONNECTIVITY_GNSS;
				_gpsStarted = _gpsService.start();
				if (!_gpsStarted) {
					_logger.warn(logging::TAG_GPS,
								 "demarrage GNSS echoue; nouvelle tentative en arriere-plan");
				}
			}

			bool dataConnected = _sim7600Service.isDataConnected();
			if (reconnectRequested) {
				_mqttClient.disconnect();
				dataConnected = false;
			}
			if (dataConnected && !reconnectRequested &&
				!_mqttClient.connected() &&
				(!networkCheckAttempted ||
				 nowMs - lastNetworkCheckMs >= retryIntervalMs)) {
				networkCheckAttempted = true;
				lastNetworkCheckMs = nowMs;
				if (!_sim7600Service.waitForNetwork(1000U)) {
					dataConnected = false;
					networkAttempted = false;
				}
			}
			if (!dataConnected &&
				(!networkAttempted ||
				 nowMs - lastNetworkAttemptMs >= networkRetryIntervalMs)) {
				networkAttempted = true;
				lastNetworkAttemptMs = nowMs;
				forticoConnectivityBreadcrumb =
					core::watchdog_diagnostics::CONNECTIVITY_NETWORK;
				dataConnected = attemptNetworkConnection();
			}

			if (dataConnected) {
				publishStatus(true, mqttConnected());
				if (!_mqttClient.connected() &&
					(!mqttAttempted ||
					 nowMs - lastMqttAttemptMs >= retryIntervalMs)) {
					mqttAttempted = true;
					forticoConnectivityBreadcrumb =
						core::watchdog_diagnostics::CONNECTIVITY_MQTT;
					const bool connected = attemptMqttConnection();
					lastMqttAttemptMs = utils::Timer::millis();
					if (connected) {
						radioFallback.recordSuccess();
					} else {
						char cpsi[160]{};
						const bool hasCpsi =
							_sim7600Service.getRadioStatus(cpsi, sizeof(cpsi));
						const bool weakLte = hasCpsi &&
							radio_fallback::isWeakLteSignal(cpsi);
						radio_fallback::RadioMode nextMode =
							radioFallback.currentMode;
						if (radioFallback.recordFailure(weakLte, nextMode)) {
							++_apnAttemptIndex;
							_logger.warn(
								logging::TAG_SYSTEM_CONTROLLER,
								"fallback radio -> %s (AT+CNMP=%u)",
								radio_fallback::radioModeLabel(nextMode),
								static_cast<unsigned int>(nextMode));
							_mqttClient.disconnect();
							if (_sim7600Service.setPreferredNetworkMode(
									static_cast<uint8_t>(nextMode))) {
								dataConnected = false;
								// Non-blocking settle delay via millis() before re-attaching data.
								networkAttempted = true;
								lastNetworkAttemptMs = utils::Timer::millis();
								mqttAttempted = false;
							}
						}
					}
					publishStatus(true, connected);
				} else if (_mqttClient.connected()) {
					publishStatus(true, true);
				} else {
					publishStatus(true, false);
				}

				const uint32_t timeSyncIntervalMs = timeSyncSucceeded
					? hardware::NETWORK_TIME_SYNC_INTERVAL_MS
					: hardware::NETWORK_TIME_SYNC_RETRY_INTERVAL_MS;
				if (!timeSyncAttempted ||
					nowMs - lastTimeSyncMs >= timeSyncIntervalMs) {
					timeSyncAttempted = true;
					lastTimeSyncMs = nowMs;
					forticoConnectivityBreadcrumb =
						core::watchdog_diagnostics::CONNECTIVITY_RTC_SYNC;
					timeSyncSucceeded = synchronizeRtc();
				}
			} else {
				timeSyncAttempted = false;
				timeSyncSucceeded = false;
				publishStatus(false, false);
			}
			if (_gpsStarted) {
				forticoConnectivityBreadcrumb =
					core::watchdog_diagnostics::CONNECTIVITY_GNSS;
				_gpsService.update();
			}
		} else {
			publishStatus(false, false);
		}

		bool mqttBusy = false;
		if (_mqttPublishWorker != nullptr) {
			mqttBusy = _mqttPublishWorker->stepOnce(
				&ConnectivityTask::pollGpsCallback, this);
		}

		feedWatchdog();
		const uint32_t pollDelayMs =
			(_mqttClient.connected() || mqttBusy)
				? 10U
				: network_wait::kWorkerPollIntervalMs;
		uint32_t notification = 0U;
		(void)xTaskNotifyWait(0U, kWorkerWakeNotification, &notification,
							  pdMS_TO_TICKS(pollDelayMs));
	}

	_mqttClient.disconnect();
	if (_gpsStarted) _gpsService.stop();
	_sim7600Service.stop();
	_sim7600PowerDriver.stop();
	publishStatus(false, false);
	if (_watchdog != nullptr) {
		(void)_watchdog->unregisterTask(xTaskGetCurrentTaskHandle());
	}
	_taskHandle = nullptr;
	(void)xSemaphoreGive(_stoppedSemaphore);
	vTaskDelete(nullptr);
}

void ConnectivityTask::feedWatchdog()
{
	if (_watchdog != nullptr) {
		_watchdog->feed(xTaskGetCurrentTaskHandle());
	}
}

bool ConnectivityTask::processProvisioningRequest()
{
	if (_provisioningQueue == nullptr) return false;
	ProvisioningRequest request{};
	if (xQueueReceive(_provisioningQueue, &request, 0U) != pdTRUE) {
		return false;
	}

	bool result = false;
	if (request.operation == ProvisioningOperation::CheckCertificate) {
		result = _sim7600Driver.hasCertificate(request.certificateName);
	} else if (request.operation == ProvisioningOperation::InstallCertificate &&
			   request.expectedSize ==
				   services::ProvisioningService::ExpectedHiveMqCertSize) {
		uint8_t certificate[2048]{};
		std::size_t certificateLength = sizeof(certificate);
		if (request.base64Data != nullptr) {
			const std::size_t encodedLength = std::strlen(request.base64Data);
			if (services::ProvisioningService::base64Decode(
					request.base64Data, encodedLength, certificate,
					certificateLength) &&
				certificateLength == request.expectedSize) {
				(void)_sim7600Driver.deleteCertificate(request.certificateName);
				result = _sim7600Driver.downloadCertificate(
					request.certificateName, certificate, certificateLength);
			}
		}
	}
	_provisioningResult.store(result, std::memory_order_release);
	_provisioningCompletedId.store(request.requestId,
								   std::memory_order_release);
	if (_provisioningComplete != nullptr) {
		(void)xSemaphoreGive(_provisioningComplete);
	}
	return true;
}

bool ConnectivityTask::attemptNetworkConnection()
{
	_logger.info(logging::TAG_SYSTEM_CONTROLLER,
				 "tentative de connexion reseau en arriere-plan");
	if (!_sim7600Service.waitForNetwork(
			network_wait::kNetworkRegistrationPollSliceMs)) {
		_logger.warn(logging::TAG_SYSTEM_CONTROLLER,
					 "enregistrement reseau indisponible; controle relais non bloque");
		return false;
	}

	char plmn[16]{};
	char imsi[64]{};
	bool hasPlmn = _sim7600Service.getImsi(imsi, sizeof(imsi)) &&
		apn_resolver::parsePlmnFromImsi(imsi, plmn, sizeof(plmn));
	if (!hasPlmn) {
		char cpsi[160]{};
		hasPlmn = _sim7600Service.getRadioStatus(cpsi, sizeof(cpsi)) &&
			apn_resolver::parsePlmnFromCpsi(cpsi, plmn, sizeof(plmn));
	}

	const apn_resolver::OperatorApnProfile profile =
		apn_resolver::resolveOperatorProfile(plmn, network::APN_DEFAULT);
	const char* primaryCandidate =
		apn_resolver::selectApn(profile, _apnAttemptIndex);
	_logger.info(logging::TAG_SYSTEM_CONTROLLER,
				 "operateur detecte: %s (%s) -> APN=%s",
				 profile.operatorName, profile.plmn, primaryCandidate);

	if (_sim7600Service.connectInternet(
			primaryCandidate, network::MODEM_PDP_CONTEXT_TIMEOUT_MS)) {
		_logger.info(logging::TAG_SYSTEM_CONTROLLER,
					 "connexion reseau cellulaire etablie en arriere-plan");
		return true;
	}

	const char* alternateCandidate =
		apn_resolver::selectApn(profile, static_cast<uint8_t>(_apnAttemptIndex + 1U));
	if (alternateCandidate != nullptr &&
		std::strcmp(alternateCandidate, primaryCandidate) != 0) {
		_logger.warn(logging::TAG_SYSTEM_CONTROLLER,
					 "activation PDP echouee sur APN=%s; essai fallback APN=%s",
					 primaryCandidate, alternateCandidate);
		if (_sim7600Service.connectInternet(
				alternateCandidate, network::MODEM_PDP_CONTEXT_TIMEOUT_MS)) {
			++_apnAttemptIndex;
			_logger.info(logging::TAG_SYSTEM_CONTROLLER,
						 "connexion reseau cellulaire etablie en arriere-plan");
			return true;
		}
	}

	_logger.warn(logging::TAG_SYSTEM_CONTROLLER,
				 "activation PDP echouee; nouvelle tentative en arriere-plan");
	return false;
}

bool ConnectivityTask::attemptMqttConnection()
{
	types::MqttCredentials credentials{};
	if (!_securityService.loadMqttCredentials(credentials) ||
		!_mqttClient.setCredentials(credentials)) {
		_logger.warn(logging::TAG_MQTT,
					 "identifiants MQTT indisponibles; nouvelle tentative en arriere-plan");
		return false;
	}

	if (!_mqttClient.connect(network::MQTT_BROKER_HOST,
							 network::MQTT_BROKER_PORT)) {
		_logger.warn(logging::TAG_MQTT,
					 "connexion MQTT/TLS echouee; nouvelle tentative en arriere-plan");
		return false;
	}

	_logger.info(logging::TAG_MQTT,
				 "connexion MQTT/TLS etablie en arriere-plan");
	return true;
}

bool ConnectivityTask::synchronizeRtc()
{
	if (!_sim7600Service.isDataConnected()) return false;
	drivers::RtcDateTime networkTime{};
	if (!_sim7600Service.getNetworkDateTime(networkTime)) {
		_logger.warn(logging::TAG_SYSTEM_CONTROLLER,
					 "heure SIM7600 AT+CCLK indisponible ou invalide; nouvel essai dans 30 s");
		return false;
	}
	if (_rtcDriver.setDateTime(networkTime)) {
		_logger.info(logging::TAG_SYSTEM_CONTROLLER,
					 "RTC synchronisee depuis l'heure SIM7600");
		return true;
	} else {
		_logger.warn(logging::TAG_SYSTEM_CONTROLLER,
					 "ecriture RTC impossible: %s; nouvel essai dans 30 s",
					 drivers::RtcDriver::readStatusName(
						 _rtcDriver.lastReadStatus()));
	}
	return false;
}

void ConnectivityTask::publishStatus(bool networkIsConnected,
									bool mqttIsConnected)
{
	if (_statusEvents == nullptr) return;
	EventBits_t bitsToSet = 0U;
	if (networkIsConnected) bitsToSet |= kNetworkConnected;
	if (mqttIsConnected) bitsToSet |= kMqttConnected;
	(void)xEventGroupClearBits(_statusEvents,
							   kNetworkConnected | kMqttConnected);
	if (bitsToSet != 0U) (void)xEventGroupSetBits(_statusEvents, bitsToSet);
}

}  // namespace app
}  // namespace fortico
