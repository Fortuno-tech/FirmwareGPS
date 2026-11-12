/**
 * @file    battery_types.h
 * @brief   État de la batterie véhicule — Fortico.
 */
#pragma once

namespace fortico {
namespace types {

struct BatteryState {
    float voltage;       ///< tension batterie mesurée par INA219 (V)
    float currentAmps;   ///< courant signé dans le sens VIN+ vers VIN- (A)
    float percentage;    ///< estimation tensionnelle grossière, pas un SOC précis
    bool isCritical;      ///< vrai si voltage < hw::BATTERY_CRITICAL_VOLTAGE (hardware_config.h)
};

}  // namespace types
}  // namespace fortico
