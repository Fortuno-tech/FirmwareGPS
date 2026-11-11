#pragma once

#include <cstdint>

#include "config/hardware_config.h"

namespace fortico {
namespace drivers {

class Sim7600IdleCallback {
public:
	using Callback = void (*)(void*);

	void set(Callback callback, void* context)
	{
		_callback = callback;
		_context = context;
	}

	void serviceIfDue(uint32_t nowMs, uint32_t& lastCallbackMs) const
	{
		if (_callback != nullptr &&
			nowMs - lastCallbackMs >= hardware::SIM7600_IDLE_CALLBACK_INTERVAL_MS) {
			_callback(_context);
			lastCallbackMs = nowMs;
		}
	}

private:
	Callback _callback = nullptr;
	void* _context = nullptr;
};

}  // namespace drivers
}  // namespace fortico
