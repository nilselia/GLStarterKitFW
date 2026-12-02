#include "stm32f407/fill_sensor.hpp"

#include <algorithm>
#include <cstdlib>

#include "stm32f407/board.hpp"
#include "stm32f4xx_hal.h"

namespace {

constexpr configSTACK_DEPTH_TYPE fill_sensor_stack_depth = 384U;
constexpr UBaseType_t fill_sensor_task_priority = tskIDLE_PRIORITY + 2U;
constexpr UBaseType_t event_queue_length = 12U;
constexpr std::uint8_t fill_step_percent = 10U;
constexpr std::uint8_t min_threshold_percent = 50U;
constexpr std::uint8_t max_threshold_percent = 95U;

// Green Starter Kit PCA9685PW PWM driver on shared I2C1 (7-bit 0x40, PB7 OE#).
constexpr std::uint8_t pca9685_addr_7bit = 0x40U;
constexpr std::uint16_t pca9685_oe_pin = GPIO_PIN_7; // PB7 (active-low)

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

} // namespace

namespace stm32f407 {

FillSensor::FillSensor(I2c1Bus& i2c_bus, std::uint8_t full_threshold_percent)
    : i2c_bus_(i2c_bus)
{
    state_.full_threshold_percent =
        std::clamp(full_threshold_percent, min_threshold_percent, max_threshold_percent);
}

void FillSensor::restore_state(std::uint8_t fill_percent,
                               std::uint8_t full_threshold_percent,
                               std::uint32_t collection_count)
{
    configASSERT(!started_);
    state_.fill_percent = std::min<std::uint8_t>(fill_percent, 100U);
    state_.full_threshold_percent =
        std::clamp(full_threshold_percent, min_threshold_percent, max_threshold_percent);
    state_.collection_count = collection_count;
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

bool FillSensor::add_state_listener(IBinStateListener& listener)
{
    configASSERT(!started_);
    if (state_listener_count_ == state_listeners_.size()) {
        return false;
    }
    state_listeners_[state_listener_count_++] = &listener;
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
                    &task_handle_) != pdPASS) {
        return false;
    }

    started_ = true;
    return true;
}

BinActuatorState FillSensor::snapshot() const
{
    taskENTER_CRITICAL();
    const BinActuatorState copy = state_;
    taskEXIT_CRITICAL();
    return copy;
}

void FillSensor::on_button_event(const ButtonEvent& event)
{
    if (!started_ || commands_ == nullptr || event.type != ButtonEventType::PRESSED) {
        return;
    }
    if (event.button == Button::SW5) {
        const Command cmd{CommandType::INCREASE, 0U};
        (void)xQueueSend(commands_, &cmd, 0U);
    } else if (event.button == Button::SW4) {
        const Command cmd{CommandType::DECREASE, 0U};
        (void)xQueueSend(commands_, &cmd, 0U);
    }
}

void FillSensor::empty()
{
    if (!started_ || commands_ == nullptr) {
        return;
    }
    const Command cmd{CommandType::EMPTY, 0U};
    (void)xQueueSend(commands_, &cmd, 0U);
}

void FillSensor::set_lock_mode(LidLockMode mode)
{
    if (!started_ || commands_ == nullptr) {
        return;
    }
    const Command cmd{CommandType::SET_LOCK_MODE, static_cast<std::uint8_t>(mode)};
    (void)xQueueSend(commands_, &cmd, 0U);
}

void FillSensor::set_full_threshold(std::uint8_t threshold_percent)
{
    if (!started_ || commands_ == nullptr) {
        return;
    }
    const std::uint8_t clamped =
        std::clamp(threshold_percent, min_threshold_percent, max_threshold_percent);
    const Command cmd{CommandType::SET_THRESHOLD, clamped};
    (void)xQueueSend(commands_, &cmd, 0U);
}

void FillSensor::set_fire_lock(bool active)
{
    if (!started_ || commands_ == nullptr) {
        return;
    }
    const Command cmd{CommandType::SET_FIRE_LOCK, static_cast<std::uint8_t>(active ? 1U : 0U)};
    (void)xQueueSend(commands_, &cmd, 0U);
}

void FillSensor::task_entry(void* context)
{
    static_cast<FillSensor*>(context)->run();
}

void FillSensor::configure_hardware()
{
    // PB7: PCA9685 OE# (active-low -> drive LOW to enable PWM outputs).
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef oe_gpio{};
    oe_gpio.Pin = pca9685_oe_pin;
    oe_gpio.Mode = GPIO_MODE_OUTPUT_PP;
    oe_gpio.Pull = GPIO_NOPULL;
    oe_gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &oe_gpio);
    HAL_GPIO_WritePin(GPIOB, pca9685_oe_pin, GPIO_PIN_RESET);

    const bool ready = i2c_bus_.is_initialized() && initialize_pca9685();
    taskENTER_CRITICAL();
    state_.pca9685_ready = ready;
    taskEXIT_CRITICAL();
}

bool FillSensor::initialize_pca9685()
{
    auto write_reg = [this](std::uint8_t reg, std::uint8_t value) -> bool {
        return i2c_bus_.write_reg(pca9685_addr_7bit, reg, &value, 1U);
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
    if (!state_.pca9685_ready) {
        return;
    }

    const std::uint8_t data[4]{
        static_cast<std::uint8_t>(on_tick & 0xFFU),
        static_cast<std::uint8_t>((on_tick >> 8U) & 0x1FU),
        static_cast<std::uint8_t>(off_tick & 0xFFU),
        static_cast<std::uint8_t>((off_tick >> 8U) & 0x1FU),
    };
    const auto reg = static_cast<std::uint8_t>(pca9685_reg_led0_on_l + (4U * channel));
    (void)i2c_bus_.write_reg(pca9685_addr_7bit, reg, data, sizeof(data));
}

void FillSensor::set_pwm_led(std::uint8_t channel, bool on)
{
    if (on) {
        set_pwm_channel(channel, 0x1000U, 0U);
    } else {
        set_pwm_channel(channel, 0U, 0x1000U);
    }
}

void FillSensor::update_outputs()
{
    const bool full = state_.fill_percent >= state_.full_threshold_percent;
    bool locked = full;

    // Fire interlock overrides manual unlock so oxygen is starved on thermal hazard.
    if (state_.fire_locked) {
        locked = true;
    } else if (state_.lock_mode == LidLockMode::FORCE_LOCK) {
        locked = true;
    } else if (state_.lock_mode == LidLockMode::FORCE_UNLOCK) {
        locked = false;
    }

    taskENTER_CRITICAL();
    state_.lid_locked = locked;
    taskEXIT_CRITICAL();

    set_red_led(locked || full);
    set_pwm_led(pwm_channel_green_led, !locked);
    set_pwm_led(pwm_channel_red_led, locked);
    set_pwm_channel(pwm_channel_lid_servo, 0U, locked ? servo_closed_ticks : servo_open_ticks);
}

void FillSensor::report()
{
    const BinActuatorState copy = snapshot();

    for (std::size_t index = 0U; index < subscription_count_; ++index) {
        Subscription& sub = subscriptions_[index];
        if (!sub.reported.has_value() ||
            std::abs(static_cast<int>(copy.fill_percent) - static_cast<int>(*sub.reported)) >=
                static_cast<int>(sub.threshold)) {
            sub.reported = copy.fill_percent;
            sub.listener->on_fill_level_changed(copy.fill_percent);
        }
    }

    for (std::size_t index = 0U; index < state_listener_count_; ++index) {
        state_listeners_[index]->on_bin_state_changed(copy);
    }
}

void FillSensor::run()
{
    configure_hardware();
    update_outputs();
    report();

    Command command{};
    for (;;) {
        if (xQueueReceive(commands_, &command, portMAX_DELAY) == pdPASS) {
            bool changed = true;
            switch (command.type) {
            case CommandType::INCREASE: {
                const unsigned next = static_cast<unsigned>(state_.fill_percent) +
                                      static_cast<unsigned>(fill_step_percent);
                state_.fill_percent = static_cast<std::uint8_t>(std::min<unsigned>(next, 100U));
                break;
            }
            case CommandType::DECREASE:
                state_.fill_percent = (state_.fill_percent >= fill_step_percent)
                                          ? static_cast<std::uint8_t>(state_.fill_percent - fill_step_percent)
                                          : 0U;
                break;
            case CommandType::EMPTY:
                state_.fill_percent = 0U;
                state_.lock_mode = LidLockMode::AUTO;
                ++state_.collection_count;
                break;
            case CommandType::SET_LOCK_MODE:
                if (command.param <= static_cast<std::uint8_t>(LidLockMode::FORCE_UNLOCK)) {
                    state_.lock_mode = static_cast<LidLockMode>(command.param);
                } else {
                    changed = false;
                }
                break;
            case CommandType::SET_THRESHOLD:
                state_.full_threshold_percent =
                    std::clamp(command.param, min_threshold_percent, max_threshold_percent);
                break;
            case CommandType::SET_FIRE_LOCK:
                changed = (state_.fire_locked != (command.param != 0U));
                state_.fire_locked = (command.param != 0U);
                break;
            }

            if (changed) {
                update_outputs();
                report();
            }
        }
    }
}

} // namespace stm32f407
