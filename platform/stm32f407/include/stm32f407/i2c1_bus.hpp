#pragma once

#include <cstdint>

extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
}

#include "stm32f4xx_hal.h"

namespace stm32f407 {

// Thread-safe shared I2C1 bus driver (PB6 SCL, PB9 SDA, AF4, 100 kHz).
// Shared by PCA9685PW (0x40), LSM9DS1 (0x6B / 0x1E), and 24AA02E48T (0x50).
class I2c1Bus {
public:
    static constexpr std::uint32_t clock_hz = 100000U;
    static constexpr std::uint32_t hal_timeout_ms = 50U;
    static constexpr std::uint32_t mutex_timeout_ms = 100U;

    I2c1Bus() = default;

    I2c1Bus(const I2c1Bus&) = delete;
    I2c1Bus& operator=(const I2c1Bus&) = delete;
    I2c1Bus(I2c1Bus&&) = delete;
    I2c1Bus& operator=(I2c1Bus&&) = delete;

    // Performs 9-clock SDA stuck-bus recovery, resets I2C1 silicon, initializes
    // HAL I2C1, and creates the bus mutex. Safe to call more than once.
    bool init();
    bool is_initialized() const noexcept { return initialized_; }

    bool probe(std::uint8_t addr_7bit);
    bool write_reg(std::uint8_t addr_7bit,
                   std::uint8_t reg,
                   const std::uint8_t* data,
                   std::uint16_t len);
    bool read_reg(std::uint8_t addr_7bit,
                  std::uint8_t reg,
                  std::uint8_t* data,
                  std::uint16_t len);

private:
    bool lock();
    void unlock();
    static void clear_if_stuck();

    I2C_HandleTypeDef handle_{};
    SemaphoreHandle_t mutex_ = nullptr;
    bool initialized_ = false;
};

} // namespace stm32f407
