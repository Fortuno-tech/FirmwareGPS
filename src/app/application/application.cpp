#include "app/application/application.h"

#include <Arduino.h>

#include "core/power/critical_sleep.h"
#include "utils/timer_utils.h"

namespace fortico {
namespace app {
namespace {

constexpr uint32_t kCriticalAwakeWindowMs = 120000U;
constexpr uint32_t kBatterySnapshotRetryMs = 5000U;

}  // namespace

Application::Application(core::EventBus& eventBus, core::Logger& logger,
                         managers::AlertManager& alertManager,
                         services::AuthenticationService& authenticationService,
                         services::RfidService& rfidService,
                         drivers::Sim7600PowerDriver& sim7600PowerDriver,
                         services::Sim7600Service& sim7600Service,
                         services::GpsService& gpsService,
                         services::DiagnosticsService& diagnosticsService,
                         core::PowerMonitor& powerMonitor,
                         core::ErrorHandler& errorHandler,
                         services::SecurityService& securityService,
                         services::StorageService& storageService,
                         services::TelemetryService& telemetryService,
                         managers::PowerManager& powerManager,
                         managers::OtaManager& otaManager,
                         drivers::RelayDriver& relayDriver,
                         managers::RelayManager& relayManager,
                         drivers::FuelDriver& fuelDriver,
                         managers::FuelManager& fuelManager,
                         drivers::RtcDriver& rtcDriver,
                         drivers::SdDriver& sdDriver,
                         middleware::CellularMqttClient& mqttClient,
                         ConnectivityTask& connectivityTask,
                         services::MqttPublishTask& mqttPublishTask)
    : _systemController(eventBus, alertManager, authenticationService,
                        rfidService, sim7600PowerDriver, sim7600Service,
                        gpsService, diagnosticsService,
                        powerMonitor,
                        errorHandler, logger, securityService, storageService,
                        telemetryService, powerManager, otaManager,
                        relayDriver, relayManager, fuelDriver, fuelManager,
                        rtcDriver, sdDriver, mqttClient, connectivityTask,
                        mqttPublishTask),
      _taskManager(), _stateMachine(), _initialized(false), _running(false),
      _criticalModeStartedMs(0U), _lastBatterySnapshotAttemptMs(0U),
      _batterySnapshotQueued(false), _criticalSleepDeferredForRelay(false)
{
}

bool Application::init()
{
    if (_initialized) return true;
    if (core::CriticalSleep::isHourlyWake()) {
        Serial.println("[POWER] reveil horaire apres sommeil critique");
    }
    if (!_stateMachine.start() || !_stateMachine.enterInitialization()) return false;
    if (!_systemController.init()) {
        _stateMachine.enterError();
        return false;
    }
    _initialized = true;
    return true;
}

bool Application::start()
{
    if (!_initialized || _running) return _running;
    _stateMachine.enterNetwork();
    if (!_systemController.start()) {
        _stateMachine.enterError();
        return false;
    }
    if (!_taskManager.addPeriodic(100U, &Application::updateTask, this) ||
        !_taskManager.start()) {
        _systemController.stop();
        _stateMachine.enterError();
        return false;
    }
    _stateMachine.enterOperational();
    _running = true;
    return true;
}

void Application::update()
{
    if (_running) {
        _stateMachine.update(_systemController.powerState(),
                             _systemController.hasFault());
    }
}

void Application::stop()
{
    _taskManager.stop();
    _systemController.stop();
    _running = false;
}

void Application::setWatchdog(core::Watchdog* watchdog)
{
    _taskManager.setWatchdog(watchdog);
}

void Application::updateTask(void* context)
{
    static_cast<Application*>(context)->scheduledUpdate();
}

void Application::scheduledUpdate()
{
#if defined(FORTICO_ENABLE_CONTROL_TIMING) && FORTICO_ENABLE_CONTROL_TIMING
    const uint32_t controlCycleStartMs = utils::Timer::millis();
#endif
    _systemController.update();

    _stateMachine.update(_systemController.powerState(),
                         _systemController.hasFault());
    if (!_systemController.criticalSleepRequested()) {
        _criticalModeStartedMs = 0U;
        _lastBatterySnapshotAttemptMs = 0U;
        _batterySnapshotQueued = false;
        _criticalSleepDeferredForRelay = false;
    } else {
        const uint32_t nowMs = static_cast<uint32_t>(utils::Timer::millis());
        if (_criticalModeStartedMs == 0U) {
            _criticalModeStartedMs = nowMs;
            Serial.println("[POWER] batterie critique; tentative de publication avant veille");
        }
        if (!_batterySnapshotQueued && _systemController.mqttConnected() &&
            nowMs - _lastBatterySnapshotAttemptMs >=
                kBatterySnapshotRetryMs) {
            _lastBatterySnapshotAttemptMs = nowMs;
            _batterySnapshotQueued = _systemController.publishBatterySnapshot();
        }

        const bool publishComplete = _batterySnapshotQueued &&
            !_systemController.batterySnapshotPending();
        const bool awakeWindowExpired =
            nowMs - _criticalModeStartedMs >= kCriticalAwakeWindowMs;
        if (publishComplete || awakeWindowExpired) {
            if (!_systemController.canEnterCriticalSleep()) {
                if (!_criticalSleepDeferredForRelay) {
                    Serial.println("[POWER][WARN] relais moteur engage; DeepSleep differe pour ne pas couper le moteur");
                    _criticalSleepDeferredForRelay = true;
                }
            } else if (!core::CriticalSleep::armHourlyWake()) {
                Serial.println("[POWER][ERROR] impossible de configurer le reveil horaire; maintien en fonctionnement");
            } else {
                if (!publishComplete) {
                    Serial.println("[POWER][WARN] publication batterie non confirmee avant le delai; sommeil jusqu'au prochain reveil horaire");
                }
                Serial.println("[POWER] arret ordonne puis DeepSleep pour une heure");
                _systemController.stop();
                core::CriticalSleep::enterDeepSleep();
            }
        }
    }
#if defined(FORTICO_ENABLE_CONTROL_TIMING) && FORTICO_ENABLE_CONTROL_TIMING
    _systemController.recordControlCycle(
        controlCycleStartMs, utils::Timer::millis());
#endif
}

types::SystemState Application::state() const { return _stateMachine.state(); }

}  // namespace app
}  // namespace fortico
