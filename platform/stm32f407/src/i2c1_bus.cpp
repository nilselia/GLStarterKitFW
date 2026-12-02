#include "stm32f407/i2c1_bus.hpp"

extern "C" {
#include "task.h"
}

namespace stm32f407 {

namespace {

constexpr std::uint16_t scl_pin = GPIO_PIN_6;
constexpr std::uint16_t sda_pin = GPIO_PIN_9;

} // namespace

void I2c1Bus::clear_if_stuck()
{
    __HAL_RCC_GPIOB_CLK_ENABLE();

    const std::uint16_t bus_pins = scl_pin | sda_pin;
    // If SDA is already high, the bus is not stuck.
    if ((GPIOB->IDR & sda_pin) != 0U) {
        return;
    }

    HAL_GPIO_WritePin(GPIOB, bus_pins, GPIO_PIN_SET);

    GPIO_InitTypeDef gpio{};
    gpio.Pin = bus_pins;
    gpio.Mode = GPIO_MODE_OUTPUT_OD;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &gpio);

    for (unsigned pulse = 0U; pulse < 9U && (GPIOB->IDR & sda_pin) == 0U; ++pulse) {
        HAL_GPIO_WritePin(GPIOB, scl_pin, GPIO_PIN_RESET);
        HAL_Delay(1U);
        HAL_GPIO_WritePin(GPIOB, scl_pin, GPIO_PIN_SET);
        HAL_Delay(1U);
        if ((GPIOB->IDR & scl_pin) == 0U) {
            return;
        }
    }

    if ((GPIOB->IDR & sda_pin) != 0U) {
        // Issue a clean STOP condition: SDA low -> SCL high -> SDA high.
        HAL_GPIO_WritePin(GPIOB, scl_pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOB, sda_pin, GPIO_PIN_RESET);
        HAL_Delay(1U);
        HAL_GPIO_WritePin(GPIOB, scl_pin, GPIO_PIN_SET);
        HAL_Delay(1U);
        HAL_GPIO_WritePin(GPIOB, sda_pin, GPIO_PIN_SET);
        HAL_Delay(1U);
    }
}

bool I2c1Bus::init()
{
    if (initialized_) {
        return true;
    }

    if (mutex_ == nullptr) {
        mutex_ = xSemaphoreCreateMutex();
        if (mutex_ == nullptr) {
            return false;
        }
    }

    clear_if_stuck();

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C1_CLK_ENABLE();

    GPIO_InitTypeDef i2c_pins{};
    i2c_pins.Pin = scl_pin | sda_pin;
    i2c_pins.Mode = GPIO_MODE_AF_OD;
    i2c_pins.Pull = GPIO_NOPULL;
    i2c_pins.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    i2c_pins.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOB, &i2c_pins);

    // Reset I2C1 peripheral silicon to clear any stale BUSY flag after debug reset.
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();

    handle_.Instance = I2C1;
    handle_.Init.ClockSpeed = clock_hz;
    handle_.Init.DutyCycle = I2C_DUTYCYCLE_2;
    handle_.Init.OwnAddress1 = 0U;
    handle_.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    handle_.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    handle_.Init.OwnAddress2 = 0U;
    handle_.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    handle_.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;

    if (HAL_I2C_Init(&handle_) != HAL_OK) {
        return false;
    }

    initialized_ = true;
    return true;
}

bool I2c1Bus::lock()
{
    if (!initialized_) {
        return false;
    }
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
        return true;
    }
    return xSemaphoreTake(mutex_, pdMS_TO_TICKS(mutex_timeout_ms)) == pdTRUE;
}

void I2c1Bus::unlock()
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && mutex_ != nullptr) {
        (void)xSemaphoreGive(mutex_);
    }
}

bool I2c1Bus::probe(std::uint8_t addr_7bit)
{
    if (!lock()) {
        return false;
    }
    const std::uint16_t addr_8bit = static_cast<std::uint16_t>(addr_7bit << 1U);
    const HAL_StatusTypeDef status = HAL_I2C_IsDeviceReady(&handle_, addr_8bit, 2U, hal_timeout_ms);
    unlock();
    return status == HAL_OK;
}

bool I2c1Bus::write_reg(std::uint8_t addr_7bit,
                        std::uint8_t reg,
                        const std::uint8_t* data,
                        std::uint16_t len)
{
    if (data == nullptr || len == 0U || !lock()) {
        return false;
    }
    const std::uint16_t addr_8bit = static_cast<std::uint16_t>(addr_7bit << 1U);
    const HAL_StatusTypeDef status = HAL_I2C_Mem_Write(&handle_,
                                                       addr_8bit,
                                                       reg,
                                                       I2C_MEMADD_SIZE_8BIT,
                                                       const_cast<std::uint8_t*>(data),
                                                       len,
                                                       hal_timeout_ms);
    unlock();
    return status == HAL_OK;
}

bool I2c1Bus::read_reg(std::uint8_t addr_7bit,
                       std::uint8_t reg,
                       std::uint8_t* data,
                       std::uint16_t len)
{
    if (data == nullptr || len == 0U || !lock()) {
        return false;
    }
    const std::uint16_t addr_8bit = static_cast<std::uint16_t>(addr_7bit << 1U);
    const HAL_StatusTypeDef status = HAL_I2C_Mem_Read(&handle_,
                                                      addr_8bit,
                                                      reg,
                                                      I2C_MEMADD_SIZE_8BIT,
                                                      data,
                                                      len,
                                                      hal_timeout_ms);
    unlock();
    return status == HAL_OK;
}

} // namespace stm32f407
