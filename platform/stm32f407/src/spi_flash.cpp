#include "stm32f407/spi_flash.hpp"

extern "C" {
#include "task.h"
}

namespace stm32f407 {

namespace {

constexpr std::uint32_t spi_timeout_ms = 100U;
constexpr std::uint32_t erase_timeout_ms = 120U;
constexpr std::uint32_t byte_prog_timeout_ms = 10U;
constexpr std::uint32_t mutex_timeout_ms = 500U;

// SST25VF016B SPI opcodes.
constexpr std::uint8_t cmd_wrsr = 0x01U;
constexpr std::uint8_t cmd_byte_program = 0x02U;
constexpr std::uint8_t cmd_read = 0x03U;
constexpr std::uint8_t cmd_rdsr = 0x05U;
constexpr std::uint8_t cmd_wren = 0x06U;
constexpr std::uint8_t cmd_sector_erase = 0x20U;
constexpr std::uint8_t cmd_ewsr = 0x50U;
constexpr std::uint8_t cmd_jedec_id = 0x9FU;

constexpr std::uint8_t status_busy_mask = 0x01U;

struct CsGuard {
    CsGuard() { HAL_GPIO_WritePin(GPIOD, GPIO_PIN_7, GPIO_PIN_RESET); }
    ~CsGuard() { HAL_GPIO_WritePin(GPIOD, GPIO_PIN_7, GPIO_PIN_SET); }
};

} // namespace

bool SpiFlash::init()
{
    ready_ = false;
    jedec_id_.fill(0U);

    if (mutex_ == nullptr) {
        mutex_ = xSemaphoreCreateMutex();
        if (mutex_ == nullptr) {
            return false;
        }
    }

    if (!init_spi1()) {
        return false;
    }

    if (!read_jedec_id(jedec_id_)) {
        return false;
    }

    // SST25VF016B JEDEC ID: 0xBF (Microchip/SST), 0x25 (SST25VF), 0x41 (16 Mbit).
    if (jedec_id_[0] != 0xBFU || jedec_id_[1] != 0x25U || jedec_id_[2] != 0x41U) {
        return false;
    }

    if (!unlock_write_protection()) {
        return false;
    }

    ready_ = true;
    return true;
}

bool SpiFlash::lock()
{
    if (!ready_) {
        return false;
    }
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
        return true;
    }
    return xSemaphoreTake(mutex_, pdMS_TO_TICKS(mutex_timeout_ms)) == pdTRUE;
}

void SpiFlash::unlock()
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && mutex_ != nullptr) {
        (void)xSemaphoreGive(mutex_);
    }
}

bool SpiFlash::read_sector(std::uint32_t sector, std::uint8_t* dst, std::size_t len)
{
    if (sector >= num_sectors || dst == nullptr || len == 0U || len > sector_size || !lock()) {
        return false;
    }

    const std::uint32_t addr = sector * static_cast<std::uint32_t>(sector_size);
    std::uint8_t cmd[4] = {
        cmd_read,
        static_cast<std::uint8_t>((addr >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((addr >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(addr & 0xFFU),
    };

    bool ok = false;
    {
        CsGuard cs;
        if (HAL_SPI_Transmit(&hspi1_, cmd, sizeof(cmd), spi_timeout_ms) == HAL_OK) {
            ok = HAL_SPI_Receive(&hspi1_, dst, static_cast<std::uint16_t>(len), spi_timeout_ms) == HAL_OK;
        }
    }
    unlock();
    return ok;
}

bool SpiFlash::write_sector(std::uint32_t sector, const std::uint8_t* src, std::size_t len)
{
    if (sector >= num_sectors || src == nullptr || len == 0U || len > sector_size || !lock()) {
        return false;
    }

    const std::uint32_t base_addr = sector * static_cast<std::uint32_t>(sector_size);
    bool ok = erase_sector(base_addr);
    for (std::size_t i = 0U; ok && i < len; ++i) {
        if (src[i] == 0xFFU) {
            continue;
        }
        ok = program_byte(base_addr + static_cast<std::uint32_t>(i), src[i]);
    }

    unlock();
    return ok;
}

bool SpiFlash::init_spi1()
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_SPI1_CLK_ENABLE();

    // Hold Discovery onboard LIS3DSH CS (PE3) HIGH so it stays deselected on PA5.
    HAL_GPIO_WritePin(GPIOE, GPIO_PIN_3, GPIO_PIN_SET);
    GPIO_InitTypeDef gpio{};
    gpio.Pin = GPIO_PIN_3;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOE, &gpio);

    // PD7: SPI1_CS0# (idle HIGH).
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_7, GPIO_PIN_SET);
    gpio.Pin = GPIO_PIN_7;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(GPIOD, &gpio);

    // PA5: SPI1_SCK (AF5).
    gpio.Pin = GPIO_PIN_5;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF5_SPI1;
    HAL_GPIO_Init(GPIOA, &gpio);

    // PB4: SPI1_MISO, PB5: SPI1_MOSI (AF5). Note PA7 stays dedicated to RMII_CRS_DV.
    gpio.Pin = GPIO_PIN_4 | GPIO_PIN_5;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF5_SPI1;
    HAL_GPIO_Init(GPIOB, &gpio);

    // APB2 = 84 MHz -> prescaler 16 gives 5.25 MHz SCK (well within 25 MHz read limit).
    hspi1_.Instance = SPI1;
    hspi1_.Init.Mode = SPI_MODE_MASTER;
    hspi1_.Init.Direction = SPI_DIRECTION_2LINES;
    hspi1_.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi1_.Init.CLKPolarity = SPI_POLARITY_LOW;
    hspi1_.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi1_.Init.NSS = SPI_NSS_SOFT;
    hspi1_.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;
    hspi1_.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi1_.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi1_.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    hspi1_.Init.CRCPolynomial = 7U;

    return HAL_SPI_Init(&hspi1_) == HAL_OK;
}

bool SpiFlash::read_jedec_id(std::array<std::uint8_t, 3>& out)
{
    std::uint8_t cmd = cmd_jedec_id;
    CsGuard cs;
    if (HAL_SPI_Transmit(&hspi1_, &cmd, 1U, spi_timeout_ms) != HAL_OK) {
        return false;
    }
    return HAL_SPI_Receive(&hspi1_, out.data(), static_cast<std::uint16_t>(out.size()), spi_timeout_ms) == HAL_OK;
}

bool SpiFlash::unlock_write_protection()
{
    {
        std::uint8_t ewsr = cmd_ewsr;
        CsGuard cs;
        if (HAL_SPI_Transmit(&hspi1_, &ewsr, 1U, spi_timeout_ms) != HAL_OK) {
            return false;
        }
    }
    {
        std::uint8_t wrsr[2] = {cmd_wrsr, 0x00U};
        CsGuard cs;
        if (HAL_SPI_Transmit(&hspi1_, wrsr, sizeof(wrsr), spi_timeout_ms) != HAL_OK) {
            return false;
        }
    }
    return wait_busy(byte_prog_timeout_ms);
}

bool SpiFlash::write_enable()
{
    std::uint8_t cmd = cmd_wren;
    CsGuard cs;
    return HAL_SPI_Transmit(&hspi1_, &cmd, 1U, spi_timeout_ms) == HAL_OK;
}

bool SpiFlash::wait_busy(std::uint32_t timeout_ms)
{
    const std::uint32_t start = HAL_GetTick();
    std::uint8_t cmd = cmd_rdsr;
    std::uint8_t status = 0U;

    for (;;) {
        {
            CsGuard cs;
            if (HAL_SPI_Transmit(&hspi1_, &cmd, 1U, spi_timeout_ms) != HAL_OK) {
                return false;
            }
            if (HAL_SPI_Receive(&hspi1_, &status, 1U, spi_timeout_ms) != HAL_OK) {
                return false;
            }
        }

        if ((status & status_busy_mask) == 0U) {
            return true;
        }
        if ((HAL_GetTick() - start) >= timeout_ms) {
            return false;
        }
        // Yield during multi-millisecond erases when RTOS is active.
        if (timeout_ms >= 20U && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
            vTaskDelay(1U);
        }
    }
}

bool SpiFlash::erase_sector(std::uint32_t addr)
{
    if (!write_enable()) {
        return false;
    }

    std::uint8_t cmd[4] = {
        cmd_sector_erase,
        static_cast<std::uint8_t>((addr >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((addr >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(addr & 0xFFU),
    };
    {
        CsGuard cs;
        if (HAL_SPI_Transmit(&hspi1_, cmd, sizeof(cmd), spi_timeout_ms) != HAL_OK) {
            return false;
        }
    }
    return wait_busy(erase_timeout_ms);
}

bool SpiFlash::program_byte(std::uint32_t addr, std::uint8_t byte)
{
    if (!write_enable()) {
        return false;
    }

    std::uint8_t cmd[5] = {
        cmd_byte_program,
        static_cast<std::uint8_t>((addr >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((addr >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(addr & 0xFFU),
        byte,
    };
    {
        CsGuard cs;
        if (HAL_SPI_Transmit(&hspi1_, cmd, sizeof(cmd), spi_timeout_ms) != HAL_OK) {
            return false;
        }
    }
    return wait_busy(byte_prog_timeout_ms);
}

} // namespace stm32f407
