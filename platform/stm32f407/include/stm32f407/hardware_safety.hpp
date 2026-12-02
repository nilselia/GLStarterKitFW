#pragma once

#include <cstddef>
#include <cstdint>

namespace stm32f407 {

enum class ResetCause : std::uint8_t {
    UNKNOWN,
    POWER_ON,
    PIN_RESET,
    SOFTWARE,
    INDEPENDENT_WATCHDOG,
    WINDOW_WATCHDOG,
    LOW_POWER,
    BROWN_OUT,
};

// Captures RCC->CSR reset flags once at boot and clears them so the next reset
// cause is unambiguous.
ResetCause capture_reset_cause();
const char* reset_cause_name(ResetCause cause) noexcept;

// Computes STM32 hardware CRC-32 (MPEG-2 poly 0x04C11DB7, init 0xFFFFFFFF).
// Processes full 32-bit little-endian words; pads any trailing 1..3 bytes with 0.
std::uint32_t hardware_crc32(const void* data, std::size_t len_bytes);

// Starts STM32 Independent Watchdog (IWDG) with ~10.0 s nominal (~6.8 s worst-case)
// timeout (LSI ~32 kHz / 128, reload 2500).
bool start_watchdog();
void kick_watchdog();
bool is_watchdog_active() noexcept;

} // namespace stm32f407
