#pragma once

#ifdef ESP32_TARGET
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace fortico {
namespace core {

inline void reportTaskRuntimeConfiguration(const char* name,
										   BaseType_t declaredCore,
										   UBaseType_t declaredPriority,
										   TaskHandle_t task)
{
	Serial.printf("[TASK][RUNTIME] %s core_declared=%ld core_actual=%ld "
				  "priority_declared=%u priority_actual=%u\n",
				  name, static_cast<long>(declaredCore),
				  static_cast<long>(xTaskGetAffinity(task)),
				  static_cast<unsigned int>(declaredPriority),
				  static_cast<unsigned int>(uxTaskPriorityGet(task)));
}

}  // namespace core
}  // namespace fortico
#endif
