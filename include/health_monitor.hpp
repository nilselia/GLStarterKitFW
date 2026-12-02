#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

#include "stm32f407/analog_temp.hpp"
#include "stm32f407/dht11.hpp"
#include "stm32f407/fill_sensor.hpp"
#include "stm32f407/hardware_safety.hpp"

namespace smartbin {

class MotionMonitor;

// Bitmask of detected/healthy onboard hardware peripherals.
enum HwBit : std::uint8_t {
    HW_I2C1 = 1U << 0U,
    HW_PCA9685 = 1U << 1U,
    HW_LSM9DS1_AG = 1U << 2U,
    HW_LSM9DS1_MAG = 1U << 3U,
    HW_SPI_FLASH = 1U << 4U,
    HW_EEPROM = 1U << 5U,
    HW_ANALOG_TEMP = 1U << 6U,
    HW_IWDG = 1U << 7U,
};

enum class SupervisedTask : std::uint8_t {
    MOTION = 0U,
    TELEMETRY = 1U,
};

struct HealthSnapshot {
    std::uint32_t uptime_s = 0U;
    std::uint32_t heap_free_bytes = 0U;
    std::uint32_t heap_min_bytes = 0U;
    std::uint32_t min_stack_words = 0U;
    std::uint8_t hw_mask = 0U;
    stm32f407::ResetCause reset_cause = stm32f407::ResetCause::UNKNOWN;
    bool iwdg_active = false;
    std::optional<std::int16_t> analog_temp_tenths_c;
    bool fire_alarm = false;
};

class IHealthListener {
public:
    virtual void on_health_updated(const HealthSnapshot& snapshot) = 0;

protected:
    ~IHealthListener() = default;
};

// Supervises critical FreeRTOS tasks via an EventGroup check-in mask, services
// STM32 IWDG hardware watchdog, samples LM335Z redundant analog temperature for
// fire/overheat interlock, polls Discovery Blue Button (PA0), and tracks heap/stack.
class HealthMonitor final : public stm32f407::ITemperatureListener {
public:
    HealthMonitor(stm32f407::AnalogTempSensor& analog_temp,
                  stm32f407::FillSensor& fill_sensor,
                  stm32f407::ResetCause reset_cause);

    HealthMonitor(const HealthMonitor&) = delete;
    HealthMonitor& operator=(const HealthMonitor&) = delete;

    void set_motion_monitor(MotionMonitor* motion) noexcept { motion_ = motion; }
    void set_listener(IHealthListener* listener) noexcept { listener_ = listener; }
    void set_hw_mask_bit(std::uint8_t bit, bool present) noexcept;
    void register_stack_task(TaskHandle_t handle);

    bool start();
    void check_in(SupervisedTask task);
    void on_temperature_changed(std::int16_t temperature) override;
    void clear_fire_alarm() noexcept { fire_clear_req_.store(true); }

    HealthSnapshot snapshot() const;

private:
    static constexpr std::size_t max_stack_tasks = 8U;

    static void task_entry(void* context);
    void run();
    void poll_user_button();
    void evaluate_fire_safety();

    stm32f407::AnalogTempSensor& analog_temp_;
    stm32f407::FillSensor& fill_sensor_;
    MotionMonitor* motion_ = nullptr;
    IHealthListener* listener_ = nullptr;

    TaskHandle_t task_handle_ = nullptr;
    std::array<TaskHandle_t, max_stack_tasks> stack_tasks_{};
    std::size_t stack_task_count_ = 0U;
    std::atomic<TickType_t> last_motion_checkin_{0U};
    std::atomic<TickType_t> last_telemetry_checkin_{0U};

    HealthSnapshot snapshot_{};
    std::atomic<std::uint8_t> hw_mask_{0U};
    std::atomic<bool> dht_valid_{false};
    std::atomic<std::int16_t> dht_temp_tenths_{0};
    std::atomic<bool> fire_clear_req_{false};

    bool prev_user_btn_ = false;
    TickType_t btn_press_tick_ = 0U;
    bool btn_long_fired_ = false;
    bool started_ = false;
};

} // namespace smartbin
