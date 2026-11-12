/**
 * @file    battery_types.h
 * @brief   État de la batterie véhicule — Fortico.
 */
#pragma once

namespace fortico {
namespace types {

struct BatteryState {
    float voltage;       ///< tension batterie mesurée par INA219 (V)
    float percentage;    ///< estimation tensionnelle grossière, pas un SOC précis
    bool isCritical;     ///< vrai si la tension mesurée est sous le seuil critique
    bool available;      ///< vrai uniquement si la dernière mesure INA219 est valide
};

}  // namespace types
}  // namespace fortico
