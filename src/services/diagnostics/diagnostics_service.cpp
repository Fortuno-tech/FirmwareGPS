#include "services/diagnostics/diagnostics_service.h"

#include "utils/timer_utils.h"

namespace fortico {
namespace services {

DiagnosticsService::DiagnosticsService(managers::DiagnosticsManager& manager,
									   core::Diagnostics& diagnostics,
									   interfaces::IPublisher* publisher)
	: _manager(manager), _diagnostics(diagnostics), _publisher(publisher),
	  _running(false), _lastHealthyState(true), _lastWarningPublishedMs(0U) {}

bool DiagnosticsService::start()
{
	_diagnostics.init();
	_manager.init();
	_running = true;
	_lastHealthyState = true;
	_lastWarningPublishedMs = 0U;
	return true;
}

void DiagnosticsService::stop() { _running = false; }
bool DiagnosticsService::isRunning() const { return _running; }

void DiagnosticsService::update()
{
	if (!_running) return;
	_diagnostics.sample();
	const types::SystemHealth health = _diagnostics.health();
	_manager.setRuntimeMetrics(health.freeHeapBytes,
							   health.minFreeHeapBytes,
							   health.minStackWordsRelayTask,
							   health.i2cConsecutiveFailures,
							   health.sim7600ConsecutiveFailures);
	_manager.update();

	const bool isHealthy = _manager.allHealthy();
	const uint64_t nowMs = utils::Timer::millis();
	constexpr uint64_t kWarningIntervalMs = 30000U;

	if (_publisher != nullptr && !isHealthy) {
		const bool stateTransition = _lastHealthyState;
		const bool intervalElapsed = (nowMs - _lastWarningPublishedMs >= kWarningIntervalMs);
		if (stateTransition || intervalElapsed) {
			_lastWarningPublishedMs = nowMs;
			_publisher->publish({constants::EventID::DIAGNOSTIC_WARNING,
								 nowMs, 0U});
		}
	}
	_lastHealthyState = isHealthy;
}

types::DiagnosticReport DiagnosticsService::report() const
{
	return _manager.getReport();
}

}  // namespace services
}  // namespace fortico
