#pragma once

#include <array>
#include <cstdint>

#include "stm32f407/i2c1_bus.hpp"

namespace stm32f407 {

// Reads the factory-programmed 48-bit EUI-48 identifier from the Starter Kit's
// onboard Microchip 24AA02E48T-I/OT I2C EEPROM (7-bit address 0x50, regs 0xFA..0xFF).
class EepromEui48 {
public:
    static constexpr std::uint8_t i2c_addr_7bit = 0x50U;
    static constexpr std::uint8_t eui48_reg_addr = 0xFAU;

    explicit EepromEui48(I2c1Bus& bus) noexcept : bus_(bus) {}

    bool read();
    bool is_valid() const noexcept { return valid_; }
    const std::array<std::uint8_t, 6>& bytes() const noexcept { return eui48_; }
    // Null-terminated "XX:XX:XX:XX:XX:XX" or "N/A".
    const char* formatted() const noexcept { return formatted_.data(); }

private:
    I2c1Bus& bus_;
    std::array<std::uint8_t, 6> eui48_{};
    std::array<char, 18> formatted_{'N', '/', 'A', '\0'};
    bool valid_ = false;
};

} // namespace stm32f407
