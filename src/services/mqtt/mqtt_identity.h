#pragma once

#include <cstddef>
#include <cstring>

#include "config/mqtt_identity.h"

namespace fortico {
namespace services {

class MqttIdentity final {
public:
    static constexpr std::size_t VehicleIdCapacity =
        mqtt_identity::VEHICLE_ID_MAX_LENGTH + 1U;
    static constexpr std::size_t DeviceIdCapacity = 64U;

    static const char* deviceId() { return deviceIdStorage().value; }
    static bool deviceId(char* output, std::size_t outputSize);
    static bool setDeviceId(const char* deviceId)
    {
        if (!isValidDeviceId(deviceId)) return false;
        std::strncpy(deviceIdStorage().value, deviceId,
                     DeviceIdCapacity - 1U);
        deviceIdStorage().configured = true;
        return true;
    }
    static bool isValidDeviceId(const char* deviceId)
    {
        if (deviceId == nullptr || deviceId[0] == '\0') return false;
        for (std::size_t index = 0U; index < DeviceIdCapacity; ++index) {
            const char value = deviceId[index];
            if (value == '\0') return index > 0U;
            const bool validCharacter =
                (value >= 'A' && value <= 'Z') ||
                (value >= 'a' && value <= 'z') ||
                (value >= '0' && value <= '9') ||
                value == '_' || value == '-';
            if (!validCharacter || index == DeviceIdCapacity - 1U) {
                return false;
            }
        }
        return false;
    }
    static bool factoryDeviceId(char* output, std::size_t outputSize);
    static const char* vehicleId() { return vehicleIdStorage(); }
    static bool setVehicleId(const char* vehicleId)
    {
        if (!isValidVehicleId(vehicleId)) return false;
        std::strncpy(vehicleIdStorage(), vehicleId, VehicleIdCapacity - 1U);
        return true;
    }
    static bool isValidVehicleId(const char* vehicleId)
    {
        if (vehicleId == nullptr || vehicleId[0] == '\0') return false;
        for (std::size_t index = 0U; index < VehicleIdCapacity; ++index) {
            const char value = vehicleId[index];
            if (value == '\0') return index > 0U;
            const bool validCharacter =
                (value >= 'A' && value <= 'Z') ||
                (value >= 'a' && value <= 'z') ||
                (value >= '0' && value <= '9') ||
                value == '_' || value == '-';
            if (!validCharacter || index == VehicleIdCapacity - 1U) {
                return false;
            }
        }
        return false;
    }
    static const char* firmwareVersion();

private:
    struct DeviceIdStorage {
        char value[DeviceIdCapacity]{};
        bool configured = false;
    };

    struct VehicleIdStorage {
        char value[VehicleIdCapacity]{};

        VehicleIdStorage()
        {
            std::strncpy(value, mqtt_identity::VEHICLE_ID,
                         VehicleIdCapacity - 1U);
        }
    };

    static char* vehicleIdStorage()
    {
        static VehicleIdStorage storage;
        return storage.value;
    }

    static DeviceIdStorage& deviceIdStorage()
    {
        static DeviceIdStorage storage;
        return storage;
    }
};

}  // namespace services
}  // namespace fortico
