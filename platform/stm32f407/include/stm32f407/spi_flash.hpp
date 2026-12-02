#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
}

#include "stm32f4xx_hal.h"

namespace stm32f407 {

// Thread-safe driver for the Starter Kit's onboard SST25VF016B 16-Mbit (2 MB)
// SPI NOR Flash on SPI1 (PA5 SCK, PB4 MISO, PB5 MOSI, PD7 CS0#).
// Holds Discovery's LIS3DSH CS (PE3) HIGH so it stays tri-stated on PA5.
class SpiFlash {
public:
    static constexpr std::size_t sector_size = 4096U;
    static constexpr std::uint32_t num_sectors = 512U;

    SpiFlash() = default;

    SpiFlash(const SpiFlash&) = delete;
    SpiFlash& operator=(const SpiFlash&) = delete;

    bool init();
    bool is_ready() const noexcept { return ready_; }
    const std::array<std::uint8_t, 3>& jedec_id() const noexcept { return jedec_id_; }

    bool read_sector(std::uint32_t sector, std::uint8_t* dst, std::size_t len);
    bool write_sector(std::uint32_t sector, const std::uint8_t* src, std::size_t len);

private:
    bool init_spi1();
    bool lock();
    void unlock();
    bool read_jedec_id(std::array<std::uint8_t, 3>& out);
    bool unlock_write_protection();
    bool write_enable();
    bool wait_busy(std::uint32_t timeout_ms);
    bool erase_sector(std::uint32_t addr);
    bool program_byte(std::uint32_t addr, std::uint8_t byte);

    SPI_HandleTypeDef hspi1_{};
    SemaphoreHandle_t mutex_ = nullptr;
    std::array<std::uint8_t, 3> jedec_id_{};
    bool ready_ = false;
};

} // namespace stm32f407
