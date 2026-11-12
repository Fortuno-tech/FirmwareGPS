#pragma once

#include <cstdint>

namespace fortico {
namespace core {

class CriticalSleep {
public:
	static bool armHourlyWake();
	static void enterDeepSleep();
	static bool isHourlyWake();
	static void clearHourlyWake();
};

}  // namespace core
}  // namespace fortico
