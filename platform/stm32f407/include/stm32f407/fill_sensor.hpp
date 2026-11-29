#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "stm32f407/keyboard.hpp"

extern "C" {
#include "FreeRTOS.h"
#include "queue.h"
}

namespace stm32f407 {

class IFillLevelListener {
public:
    // Bin fill level in whole percent (0..100).
    virtual void on_fill_level_changed(std::uint8_t fill_percent) = 0;

protected:
    ~IFillLevelListener() = default;
};

// Simulates Smart Waste Bin fill level (0..100 %) using Starter Kit buttons
// SW4 (-10 %) and SW5 (+10 %), and drives external outputs on the green board's
// PCA9685 PWM header (I2C1 0x40, PB7 OE#):
// - PWM ch 0: External Green LED (ON when fill < full_threshold_percent)
// - PWM ch 1: External Red LED   (ON when fill >= full_threshold_percent)
// - PWM ch 2: SG90 Micro Servo   (0 deg open when OK, 90 deg locked when FULL)
// - PD14:     Onboard Discovery Red LED LD5 (mirrors FULL state)
class FillSensor final : public IButtonListener {
public:
    explicit FillSensor(std::uint8_t full_threshold_percent = 80U);

    FillSensor(const FillSensor&) = delete;
    FillSensor& operator=(const FillSensor&) = delete;
    FillSensor(FillSensor&&) = delete;
    FillSensor& operator=(FillSensor&&) = delete;

    // Listeners must be added before start(); accepts up to two.
    // Threshold is at least 1, in whole percent.
    bool add_fill_level_listener(IFillLevelListener& listener, std::uint8_t threshold);
    bool start();

    void on_button_event(const ButtonEvent& event) override;
    // Resets fill level to 0 % and unlocks the lid (safe to call from any task).
    void empty();

private:
    static constexpr std::size_t max_listeners = 2U;

    enum class Command : std::uint8_t {
        INCREASE,
        DECREASE,
        EMPTY,
    };

    struct Subscription {
        IFillLevelListener* listener;
        std::uint8_t threshold;
        std::optional<std::uint8_t> reported;
    };

    static void task_entry(void* context);

    void configure_hardware();
    bool initialize_pca9685();
    void set_pwm_channel(std::uint8_t channel, std::uint16_t on_tick, std::uint16_t off_tick);
    void set_pwm_led(std::uint8_t channel, bool on);
    void update_outputs(std::uint8_t fill_percent);
    void report(std::uint8_t fill_percent);
    void run();

    std::uint8_t full_threshold_percent_;
    std::uint8_t fill_percent_ = 20U;
    std::array<Subscription, max_listeners> subscriptions_{};
    std::size_t subscription_count_ = 0U;
    QueueHandle_t commands_ = nullptr;
    bool pca9685_ready_ = false;
    bool started_ = false;
};

} // namespace stm32f407
