#include "stm32f407/fill_sensor.hpp"

#include <cstdlib>

extern "C" {
#include "task.h"
}

#include "stm32f4xx_hal.h"

namespace {

constexpr configSTACK_DEPTH_TYPE fill_sensor_stack_depth = 384U;
constexpr UBaseType_t fill_sensor_task_priority = tskIDLE_PRIORITY + 1U;
constexpr UBaseType_t event_queue_length = 8U;
constexpr std::uint8_t fill_step_percent = 10U;

// Onboard STM32F407-DISC1 red LED LD5 mirrors the full-bin alert.
constexpr std::uint16_t onboard_red_led_pin = GPIO_PIN_14; // PD14

// Green Starter Kit PCA9685PW PWM driver on I2C1 (PB6 SCL, PB9 SDA, PB7 OE#).
constexpr std::uint16_t pca9685_address = 0x40U << 1U;
constexpr std::uint16_t pca9685_oe_pin = GPIO_PIN_7; // PB7 (active-low)
constexpr std::uint32_t i2c_timeout_ms = 50U;

constexpr std::uint8_t pca9685_reg_mode1 = 0x00U;
constexpr std::uint8_t pca9685_reg_mode2 = 0x01U;
constexpr std::uint8_t pca9685_reg_led0_on_l = 0x06U;
constexpr std::uint8_t pca9685_reg_prescale = 0xFEU;

// 25 MHz / (4096 * 50 Hz) - 1 = 121 -> 50 Hz (20 ms servo frame).
constexpr std::uint8_t pca9685_prescale_50hz = 121U;

// PCA9685 header channels on P2/P3/P4 (1-based silkscreen pins 1, 2, 3).
constexpr std::uint8_t pwm_channel_green_led = 0U;
constexpr std::uint8_t pwm_channel_red_led = 1U;
constexpr std::uint8_t pwm_channel_lid_servo = 2U;

// SG90 pulse widths at 50 Hz (4096 ticks = 20 ms -> ~205 ticks/ms).
constexpr std::uint16_t servo_open_ticks = 205U;   // ~1.0 ms (0 deg, lid open)
constexpr std::uint16_t servo_closed_ticks = 310U; // ~1.5 ms (90 deg, lid locked)

I2C_HandleTypeDef i2c1_handle{};

} // namespace

namespace stm32f407 {

FillSensor::FillSensor(std::uint8_t full_threshold_percent)
    : full_threshold_percent_(full_threshold_percent)
{
}

bool FillSensor::add_fill_level_listener(IFillLevelListener& listener, std::uint8_t threshold)
{
    configASSERT(!started_);
    configASSERT(threshold >= 1U);

    if (subscription_count_ == subscriptions_.size()) {
        return false;
    }

    subscriptions_[subscription_count_] = Subscription{&listener, threshold, std::nullopt};
    ++subscription_count_;
    return true;
}

bool FillSensor::start()
{
    configASSERT(!started_);

    commands_ = xQueueCreate(event_queue_length, sizeof(Command));
    if (commands_ == nullptr) {
        return false;
    }

    if (xTaskCreate(task_entry,
                    "fill_sensor",
                    fill_sensor_stack_depth,
                    this,
                    fill_sensor_task_priority,
                    nullptr) != pdPASS) {
        return false;
    }

    started_ = true;
    return true;
}

void FillSensor::on_button_event(const ButtonEvent& event)
{
    if (event.type != ButtonEventType::PRESSED) {
        return;
    }
    if (event.button == Button::SW5) {
        const Command command = Command::INCREASE;
        (void)xQueueSend(commands_, &command, 0U);
    } else if (event.button == Button::SW4) {
        const Command command = Command::DECREASE;
        (void)xQueueSend(commands_, &command, 0U);
    }
}

void FillSensor::empty()
{
    if (!started_ || commands_ == nullptr) {
        return;
    }
    const Command command = Command::EMPTY;
    (void)xQueueSend(commands_, &command, 0U);
}

void FillSensor::task_entry(void* context)
{
    static_cast<FillSensor*>(context)->run();
}

void FillSensor::configure_hardware()
{
    // PD14: onboard Discovery red LED LD5.
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef onboard_led{};
    onboard_led.Pin = onboard_red_led_pin;
    onboard_led.Mode = GPIO_MODE_OUTPUT_PP;
    onboard_led.Pull = GPIO_NOPULL;
    onboard_led.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOD, &onboard_led);
    HAL_GPIO_WritePin(GPIOD, onboard_red_led_pin, GPIO_PIN_RESET);

    // PB7: PCA9685 OE# (active-low -> drive LOW to enable PWM outputs).
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef oe_gpio{};
    oe_gpio.Pin = pca9685_oe_pin;
    oe_gpio.Mode = GPIO_MODE_OUTPUT_PP;
    oe_gpio.Pull = GPIO_NOPULL;
    oe_gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &oe_gpio);
    HAL_GPIO_WritePin(GPIOB, pca9685_oe_pin, GPIO_PIN_RESET);

    // PB6 (I2C1_SCL) and PB9 (I2C1_SDA) for PCA9685PW.
    GPIO_InitTypeDef i2c_gpio{};
    i2c_gpio.Pin = GPIO_PIN_6 | GPIO_PIN_9;
    i2c_gpio.Mode = GPIO_MODE_AF_OD;
    i2c_gpio.Pull = GPIO_PULLUP;
    i2c_gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    i2c_gpio.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOB, &i2c_gpio);

    __HAL_RCC_I2C1_CLK_ENABLE();
    i2c1_handle.Instance = I2C1;
    i2c1_handle.Init.ClockSpeed = 100000U;
    i2c1_handle.Init.DutyCycle = I2C_DUTYCYCLE_2;
    i2c1_handle.Init.OwnAddress1 = 0U;
    i2c1_handle.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    i2c1_handle.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    i2c1_handle.Init.OwnAddress2 = 0U;
    i2c1_handle.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    i2c1_handle.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
    pca9685_ready_ = (HAL_I2C_Init(&i2c1_handle) == HAL_OK) && initialize_pca9685();
}

bool FillSensor::initialize_pca9685()
{
    auto write_reg = [](std::uint8_t reg, std::uint8_t value) -> bool {
        return HAL_I2C_Mem_Write(&i2c1_handle,
                                 pca9685_address,
                                 reg,
                                 I2C_MEMADD_SIZE_8BIT,
                                 &value,
                                 1U,
                                 i2c_timeout_ms) == HAL_OK;
    };

    // Enter sleep to program the 50 Hz prescaler, then wake with auto-increment enabled.
    if (!write_reg(pca9685_reg_mode1, 0x10U) ||
        !write_reg(pca9685_reg_prescale, pca9685_prescale_50hz) ||
        !write_reg(pca9685_reg_mode1, 0x20U)) {
        return false;
    }

    vTaskDelay(pdMS_TO_TICKS(2U));

    return write_reg(pca9685_reg_mode1, 0xA0U) && write_reg(pca9685_reg_mode2, 0x04U);
}

void FillSensor::set_pwm_channel(std::uint8_t channel,
                                 std::uint16_t on_tick,
                                 std::uint16_t off_tick)
{
    if (!pca9685_ready_) {
        return;
    }

    std::uint8_t data[4]{
        static_cast<std::uint8_t>(on_tick & 0xFFU),
        static_cast<std::uint8_t>((on_tick >> 8U) & 0x1FU),
        static_cast<std::uint8_t>(off_tick & 0xFFU),
        static_cast<std::uint8_t>((off_tick >> 8U) & 0x1FU),
    };
    const auto reg = static_cast<std::uint8_t>(pca9685_reg_led0_on_l + (4U * channel));
    (void)HAL_I2C_Mem_Write(&i2c1_handle,
                            pca9685_address,
                            reg,
                            I2C_MEMADD_SIZE_8BIT,
                            data,
                            sizeof(data),
                            i2c_timeout_ms);
}

void FillSensor::set_pwm_led(std::uint8_t channel, bool on)
{
    if (on) {
        set_pwm_channel(channel, 0x1000U, 0U); // Full ON
    } else {
        set_pwm_channel(channel, 0U, 0x1000U); // Full OFF
    }
}

void FillSensor::update_outputs(std::uint8_t fill_percent)
{
    const bool full = fill_percent >= full_threshold_percent_;
    HAL_GPIO_WritePin(GPIOD, onboard_red_led_pin, full ? GPIO_PIN_SET : GPIO_PIN_RESET);
    set_pwm_led(pwm_channel_green_led, !full);
    set_pwm_led(pwm_channel_red_led, full);
    set_pwm_channel(pwm_channel_lid_servo, 0U, full ? servo_closed_ticks : servo_open_ticks);
}

void FillSensor::report(std::uint8_t fill_percent)
{
    for (std::size_t index = 0U; index < subscription_count_; ++index) {
        Subscription& sub = subscriptions_[index];
        if (!sub.reported.has_value() ||
            std::abs(static_cast<int>(fill_percent) - static_cast<int>(*sub.reported)) >=
                static_cast<int>(sub.threshold)) {
            sub.reported = fill_percent;
            sub.listener->on_fill_level_changed(fill_percent);
        }
    }
}

void FillSensor::run()
{
    configure_hardware();
    update_outputs(fill_percent_);
    report(fill_percent_);

    Command command{};
    for (;;) {
        if (xQueueReceive(commands_, &command, portMAX_DELAY) == pdPASS) {
            if (command == Command::INCREASE) {
                fill_percent_ = (fill_percent_ + fill_step_percent <= 100U)
                                    ? static_cast<std::uint8_t>(fill_percent_ + fill_step_percent)
                                    : 100U;
            } else if (command == Command::DECREASE) {
                fill_percent_ = (fill_percent_ >= fill_step_percent)
                                    ? static_cast<std::uint8_t>(fill_percent_ - fill_step_percent)
                                    : 0U;
            } else if (command == Command::EMPTY) {
                fill_percent_ = 0U;
            }
            update_outputs(fill_percent_);
            report(fill_percent_);
        }
    }
}

} // namespace stm32f407
