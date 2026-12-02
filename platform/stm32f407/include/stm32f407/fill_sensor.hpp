#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "stm32f407/i2c1_bus.hpp"
#include "stm32f407/keyboard.hpp"

extern "C" {
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
}

namespace stm32f407 {

enum class LidLockMode : std::uint8_t {
    AUTO = 0U,
    FORCE_LOCK = 1U,
    FORCE_UNLOCK = 2U,
};

struct BinActuatorState {
    std::uint8_t fill_percent = 20U;
    std::uint8_t full_threshold_percent = 80U;
    std::uint32_t collection_count = 0U;
    LidLockMode lock_mode = LidLockMode::AUTO;
    bool lid_locked = false;
    bool fire_locked = false;
    bool pca9685_ready = false;
};

class IFillLevelListener {
public:
    // Bin fill level in whole percent (0..100).
    virtual void on_fill_level_changed(std::uint8_t fill_percent) = 0;

protected:
    ~IFillLevelListener() = default;
};

class IBinStateListener {
public:
    virtual void on_bin_state_changed(const BinActuatorState& state) = 0;

protected:
    ~IBinStateListener() = default;
};

// Smart Waste Bin fill & lid-lock actuator controller:
// - SW4 (-10 %) / SW5 (+10 %) local fill simulation
// - Drives green board PCA9685PW PWM header over shared I2C1 (0x40, PB7 OE#):
//     * PWM ch 0: External Green LED (ON when lid open & OK)
//     * PWM ch 1: External Red LED   (ON when FULL, FIRE, or FORCE_LOCK)
//     * PWM ch 2: SG90 Micro Servo   (0 deg open, 90 deg locked)
// - Mirrors FULL/FIRE state on Discovery Red LED LD5 (PD14)
// - Thread-safe remote commands: empty(), set_lock_mode(), set_full_threshold(), set_fire_lock()
class FillSensor final : public IButtonListener {
public:
    explicit FillSensor(I2c1Bus& i2c_bus, std::uint8_t full_threshold_percent = 80U);

    FillSensor(const FillSensor&) = delete;
    FillSensor& operator=(const FillSensor&) = delete;
    FillSensor(FillSensor&&) = delete;
    FillSensor& operator=(FillSensor&&) = delete;

    // Must be called before start() when restoring state from SPI NOR Flash.
    void restore_state(std::uint8_t fill_percent,
                       std::uint8_t full_threshold_percent,
                       std::uint32_t collection_count);

    bool add_fill_level_listener(IFillLevelListener& listener, std::uint8_t threshold);
    bool add_state_listener(IBinStateListener& listener);
    bool start();

    TaskHandle_t task_handle() const noexcept { return task_handle_; }
    BinActuatorState snapshot() const;

    void on_button_event(const ButtonEvent& event) override;
    // Thread-safe commands (safe from any task).
    void empty();
    void set_lock_mode(LidLockMode mode);
    void set_full_threshold(std::uint8_t threshold_percent);
    void set_fire_lock(bool active);

private:
    static constexpr std::size_t max_listeners = 3U;
    static constexpr std::size_t max_state_listeners = 3U;

    enum class CommandType : std::uint8_t {
        INCREASE,
        DECREASE,
        EMPTY,
        SET_LOCK_MODE,
        SET_THRESHOLD,
        SET_FIRE_LOCK,
    };

    struct Command {
        CommandType type;
        std::uint8_t param;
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
    void update_outputs();
    void report();
    void run();

    I2c1Bus& i2c_bus_;
    BinActuatorState state_{};
    std::array<Subscription, max_listeners> subscriptions_{};
    std::size_t subscription_count_ = 0U;
    std::array<IBinStateListener*, max_state_listeners> state_listeners_{};
    std::size_t state_listener_count_ = 0U;
    QueueHandle_t commands_ = nullptr;
    TaskHandle_t task_handle_ = nullptr;
    bool started_ = false;
};

} // namespace stm32f407
