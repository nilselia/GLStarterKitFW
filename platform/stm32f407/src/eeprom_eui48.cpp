#include "stm32f407/eeprom_eui48.hpp"

#include <printf/printf.h>

namespace stm32f407 {

bool EepromEui48::read()
{
    valid_ = false;
    std::array<std::uint8_t, 6> raw{};
    if (!bus_.read_reg(i2c_addr_7bit, eui48_reg_addr, raw.data(), static_cast<std::uint16_t>(raw.size()))) {
        snprintf(formatted_.data(), formatted_.size(), "N/A");
        return false;
    }

    bool all_zero = true;
    bool all_ff = true;
    for (std::uint8_t b : raw) {
        if (b != 0x00U) {
            all_zero = false;
        }
        if (b != 0xFFU) {
            all_ff = false;
        }
    }
    if (all_zero || all_ff) {
        snprintf(formatted_.data(), formatted_.size(), "N/A");
        return false;
    }

    eui48_ = raw;
    snprintf(formatted_.data(),
             formatted_.size(),
             "%02X:%02X:%02X:%02X:%02X:%02X",
             raw[0],
             raw[1],
             raw[2],
             raw[3],
             raw[4],
             raw[5]);
    valid_ = true;
    return true;
}

} // namespace stm32f407
