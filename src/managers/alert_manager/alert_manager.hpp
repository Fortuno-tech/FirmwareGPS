#pragma once

#include <cstdint>

#include "interfaces/imanager.h"
#include "interfaces/ievent_listener.h"
#include "interfaces/isubscriber.h"
#include "core/logger/logger.h"
#include "types/alert_types.h"
#include "drivers/button/button_driver.h"
#include "drivers/buzzer/buzzer_driver.h"
#include "drivers/led/led_driver.h"

namespace fortico {
namespace managers {

enum class AlertPattern : uint8_t {
	OFF,
	HALT,
	ERROR,
	WAIT_BADGE,
	ALARM_FAST,
	SOS,
	TRACKING_OK,
};

class AlertManager : public interfaces::IManager,
					  public interfaces::IEventListener {
public:
	AlertManager(drivers::ButtonDriver& button, drivers::BuzzerDriver& buzzer,
				 drivers::LedDriver& led, core::Logger* logger = nullptr);

	void init() override;
	void update() override;
	void process() override;
	void reset() override;
	void onEvent(const types::Event& event) override;
	void subscribeTo(interfaces::ISubscriber& eventBus);

	bool isInitialized() const;
	bool raise(types::AlertCode code, types::AlertSeverity severity,
			   uint64_t timestamp = 0U);
	bool consumeSosButtonPress(uint64_t& timestamp);
	bool hasPendingAlert() const;
	types::AlertEvent pendingAlert() const;
	void clear();

	void setPattern(AlertPattern pattern);
	AlertPattern pattern() const;
	bool isAlarmTimedOut() const;
	void stopAlarm();

private:
	drivers::ButtonDriver& _button;
	drivers::BuzzerDriver& _buzzer;
	drivers::LedDriver& _led;
	core::Logger* _logger;
	bool _initialized;
	bool _alertActive;
	bool _eventPending;
	bool _sosButtonPressPending;
	uint64_t _sosButtonPressTimestamp;
	types::Event _pendingEvent;
	types::AlertEvent _pending;
	AlertPattern _pattern;
	uint64_t _patternTimerMs;
	uint64_t _alarmStartTimeMs;
	bool _ledState;
};

}  // namespace managers
}  // namespace fortico
