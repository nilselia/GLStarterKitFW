#pragma once

#include <cstdint>
#include <optional>

#include "stm32f4xx_hal.h"

namespace stm32f407 {

// Reads the GlobalLogic Starter Kit onboard LM335Z + LM431 (2.495 V ref) +
// AD8605 inverting stage wired to PB1 (ADC1_IN9).
// Schematic table (gl board Schematic_1.1.pdf p. 5):
//   -24 C -> 2.50 V,  0 C -> 2.02 V,  50 C -> 1.02 V,  100 C -> 0.02 V
//   T_C(Vout) = 101.0 - 50.0 * Vout
// Uses STM32F407 factory-calibrated VREFINT (ADC1_IN17) to compute true VDDA.
class AnalogTempSensor {
public:
    AnalogTempSensor() = default;

    AnalogTempSensor(const AnalogTempSensor&) = delete;
    AnalogTempSensor& operator=(const AnalogTempSensor&) = delete;

    bool init();
    bool is_ready() const noexcept { return ready_; }

    // Returns temperature in tenths of a degree Celsius (e.g. 235 = 23.5 C),
    // or std::nullopt if out of valid sensor range (-25.0..105.0 C).
    std::optional<std::int16_t> read_tenths_c();

    // Pure conversion helper exposed for unit testing.
    static std::optional<std::int16_t> voltage_to_tenths_c(float vout_volts) noexcept;

private:
    bool sample_channel(std::uint32_t channel, std::uint32_t& out_avg);

    ADC_HandleTypeDef hadc1_{};
    bool ready_ = false;
};

} // namespace stm32f407
