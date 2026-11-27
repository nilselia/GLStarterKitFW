#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace stm32f407 {

class IFillLevelListener {
public:
    // Bin fill level in whole percent (0..100).
    virtual void on_fill_level_changed(std::uint8_t fill_percent) = 0;

protected:
    ~IFillLevelListener() = default;
};

// Reads a 10 kOhm potentiometer on PA3 (ADC1_IN3) every 250 ms to simulate
// Smart Waste Bin fill level (0..100 %). Drives status LEDs immediately:
// - Green LED (PB14): ON when fill < full_threshold_percent
// - Red LED   (PB15) and onboard red LD5 (PD14): ON when fill >= full_threshold_percent
class FillSensor {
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

private:
    static constexpr std::size_t max_listeners = 2U;

    struct Subscription {
        IFillLevelListener* listener;
        std::uint8_t threshold;
        std::optional<std::uint8_t> reported;
    };

    static void task_entry(void* context);

    void configure_hardware();
    std::uint16_t read_adc_raw();
    std::uint8_t read_fill_percent();
    void update_status_leds(std::uint8_t fill_percent);
    void report(std::uint8_t fill_percent);
    void run();

    std::uint8_t full_threshold_percent_;
    std::array<Subscription, max_listeners> subscriptions_{};
    std::size_t subscription_count_ = 0U;
    bool started_ = false;
};

} // namespace stm32f407
