#pragma once

#include "constants/errors.h"
#include "hal/i2c/i2c_hal.h"
#include "interfaces/idriver.h"

namespace fortico {
namespace drivers {

class BatteryDriver : public interfaces::IDriver {
public:
	explicit BatteryDriver(hal::I2cHal& i2cHal);
	constants::ErrorCode init() override;
	constants::ErrorCode poll() override;
	bool start() override;
	bool stop() override;
	bool isHealthy() const override;
	bool isInitialized() const override;
	void reset() override;
	bool readVoltage(float& voltage) const;
	float readPercentage() const;
	bool isCritical() const;

private:
	bool readRegister(uint8_t reg, uint16_t& value);
	bool writeRegister(uint8_t reg, uint16_t value);

	hal::I2cHal& _i2cHal;
	bool _initialized;
	bool _healthy;
	bool _active;
	float _voltage;
	float _percentage;
};

}  // namespace drivers
}  // namespace fortico
