#include "stm32f407/hardware_safety.hpp"

#include <cstring>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

#include "stm32f4xx_hal.h"

namespace stm32f407 {

namespace {

IWDG_HandleTypeDef iwdg_handle{};
bool watchdog_started = false;

} // namespace

ResetCause capture_reset_cause()
{
    const std::uint32_t csr = RCC->CSR;
    ResetCause cause = ResetCause::UNKNOWN;

    if ((csr & RCC_CSR_IWDGRSTF) != 0U) {
        cause = ResetCause::INDEPENDENT_WATCHDOG;
    } else if ((csr & RCC_CSR_WWDGRSTF) != 0U) {
        cause = ResetCause::WINDOW_WATCHDOG;
    } else if ((csr & RCC_CSR_SFTRSTF) != 0U) {
        cause = ResetCause::SOFTWARE;
    } else if ((csr & RCC_CSR_PORRSTF) != 0U) {
        cause = ResetCause::POWER_ON;
    } else if ((csr & RCC_CSR_BORRSTF) != 0U) {
        cause = ResetCause::BROWN_OUT;
    } else if ((csr & RCC_CSR_PINRSTF) != 0U) {
        cause = ResetCause::PIN_RESET;
    } else if ((csr & RCC_CSR_LPWRRSTF) != 0U) {
        cause = ResetCause::LOW_POWER;
    }

    // Clear reset flags so subsequent reboots report their own cause cleanly.
    __HAL_RCC_CLEAR_RESET_FLAGS();
    return cause;
}

const char* reset_cause_name(ResetCause cause) noexcept
{
    switch (cause) {
    case ResetCause::POWER_ON:
        return "POR";
    case ResetCause::PIN_RESET:
        return "PIN";
    case ResetCause::SOFTWARE:
        return "SW";
    case ResetCause::INDEPENDENT_WATCHDOG:
        return "IWDG";
    case ResetCause::WINDOW_WATCHDOG:
        return "WWDG";
    case ResetCause::LOW_POWER:
        return "LPWR";
    case ResetCause::BROWN_OUT:
        return "BOR";
    case ResetCause::UNKNOWN:
    default:
        return "UNKNOWN";
    }
}

std::uint32_t hardware_crc32(const void* data, std::size_t len_bytes)
{
    const bool rtos_running = xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
    if (rtos_running) {
        taskENTER_CRITICAL();
    }

    __HAL_RCC_CRC_CLK_ENABLE();
    CRC->CR = CRC_CR_RESET;

    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::size_t offset = 0U;
    while (offset + 4U <= len_bytes) {
        std::uint32_t word = 0U;
        std::memcpy(&word, bytes + offset, sizeof(word));
        CRC->DR = word;
        offset += 4U;
    }

    if (offset < len_bytes) {
        std::uint32_t tail = 0U;
        std::memcpy(&tail, bytes + offset, len_bytes - offset);
        CRC->DR = tail;
    }

    const std::uint32_t result = CRC->DR;

    if (rtos_running) {
        taskEXIT_CRITICAL();
    }
    return result;
}

bool start_watchdog()
{
    // LSI ~32 kHz (47 kHz worst-case) / 128 = 250 Hz nominal -> reload 2500 = ~10.0 s
    // nominal (~6.8 s worst-case) so transient TCP send timeouts never cause false resets.
    // Freeze IWDG during SWD debug halt so stepping in GDB/OpenOCD does not reset MCU.
    __HAL_DBGMCU_FREEZE_IWDG();

    iwdg_handle.Instance = IWDG;
    iwdg_handle.Init.Prescaler = IWDG_PRESCALER_128;
    iwdg_handle.Init.Reload = 2500U;
    if (HAL_IWDG_Init(&iwdg_handle) != HAL_OK) {
        return false;
    }
    watchdog_started = true;
    return true;
}

void kick_watchdog()
{
    if (watchdog_started) {
        (void)HAL_IWDG_Refresh(&iwdg_handle);
    }
}

bool is_watchdog_active() noexcept
{
    return watchdog_started;
}

} // namespace stm32f407
