#include "health_monitor.hpp"

#include <algorithm>
#include <limits>

#include <printf/printf.h>

#include "motion_monitor.hpp"
#include "settings.hpp"
#include "stm32f407/board.hpp"

namespace smartbin {

namespace {

constexpr configSTACK_DEPTH_TYPE health_stack_depth = 512U;
constexpr UBaseType_t health_task_priority = tskIDLE_PRIORITY + 1U;
constexpr TickType_t poll_period_ticks = pdMS_TO_TICKS(50U);
constexpr TickType_t long_press_ticks = pdMS_TO_TICKS(1500U);
constexpr TickType_t short_press_min_ticks = pdMS_TO_TICKS(50U);
constexpr unsigned watchdog_eval_divider = 10U; // 500 ms
constexpr unsigned analog_temp_divider = 40U;   // 2000 ms
constexpr unsigned grace_eval_cycles = 6U;      // 3.0 s boot grace before strict check-in
constexpr TickType_t motion_max_silence_ticks = pdMS_TO_TICKS(1500U);
constexpr TickType_t telemetry_max_silence_ticks = pdMS_TO_TICKS(8000U);

} // namespace

HealthMonitor::HealthMonitor(stm32f407::AnalogTempSensor& analog_temp,
                             stm32f407::FillSensor& fill_sensor,
                             stm32f407::ResetCause reset_cause)
    : analog_temp_(analog_temp)
    , fill_sensor_(fill_sensor)
{
    snapshot_.reset_cause = reset_cause;
}

void HealthMonitor::set_hw_mask_bit(std::uint8_t bit, bool present) noexcept
{
    if (present) {
        (void)hw_mask_.fetch_or(bit);
    } else {
        (void)hw_mask_.fetch_and(static_cast<std::uint8_t>(~bit));
    }
}

void HealthMonitor::register_stack_task(TaskHandle_t handle)
{
    if (handle != nullptr && stack_task_count_ < max_stack_tasks) {
        stack_tasks_[stack_task_count_++] = handle;
    }
}

bool HealthMonitor::start()
{
    configASSERT(!started_);

    if (xTaskCreate(task_entry,
                    "health",
                    health_stack_depth,
                    this,
                    health_task_priority,
                    &task_handle_) != pdPASS) {
        return false;
    }

    register_stack_task(task_handle_);
    started_ = true;
    return true;
}

void HealthMonitor::check_in(SupervisedTask task)
{
    const TickType_t now = xTaskGetTickCount();
    if (task == SupervisedTask::MOTION) {
        last_motion_checkin_.store(now);
    } else if (task == SupervisedTask::TELEMETRY) {
        last_telemetry_checkin_.store(now);
    }
}

void HealthMonitor::on_temperature_changed(std::int16_t temperature)
{
    dht_temp_tenths_.store(temperature);
    dht_valid_.store(true);
}

HealthSnapshot HealthMonitor::snapshot() const
{
    taskENTER_CRITICAL();
    const HealthSnapshot copy = snapshot_;
    taskEXIT_CRITICAL();
    return copy;
}

void HealthMonitor::task_entry(void* context)
{
    static_cast<HealthMonitor*>(context)->run();
}

void HealthMonitor::poll_user_button()
{
    const bool pressed = stm32f407::read_user_button();
    const TickType_t now = xTaskGetTickCount();

    if (pressed && !prev_user_btn_) {
        btn_press_tick_ = now;
        btn_long_fired_ = false;
    } else if (pressed && !btn_long_fired_ && (now - btn_press_tick_) >= long_press_ticks) {
        btn_long_fired_ = true;
        if (motion_ != nullptr) {
            printf("User button long press: triggering SPI Flash CRC-32 tamper test\n");
            motion_->request_tamper_test();
        }
    } else if (!pressed && prev_user_btn_ && !btn_long_fired_) {
        if ((now - btn_press_tick_) >= short_press_min_ticks && motion_ != nullptr) {
            printf("User button short press: calibrating IMU level baseline\n");
            motion_->request_calibrate();
        }
    }

    prev_user_btn_ = pressed;
}

void HealthMonitor::evaluate_fire_safety()
{
    const std::optional<std::int16_t> analog_temp = analog_temp_.read_tenths_c();
    const bool has_dht = dht_valid_.load();
    const std::int16_t dht_temp = dht_temp_tenths_.load();

    std::int16_t hottest = -1000;
    bool have_any = false;
    if (has_dht) {
        hottest = std::max(hottest, dht_temp);
        have_any = true;
    }
    if (analog_temp.has_value()) {
        hottest = std::max(hottest, *analog_temp);
        have_any = true;
    }

    bool fire_alarm = snapshot_.fire_alarm;
    if (fire_clear_req_.exchange(false)) {
        fire_alarm = false;
    }

    if (have_any) {
        if (!fire_alarm && hottest >= Settings::fire_alarm_tenths_c) {
            fire_alarm = true;
            if (motion_ != nullptr) {
                motion_->trigger_fire_incident();
            }
            printf("FIRE ALARM: temperature %.1f C >= %.1f C -> locking lid!\n",
                   static_cast<double>(hottest) / 10.0,
                   static_cast<double>(Settings::fire_alarm_tenths_c) / 10.0);
        } else if (fire_alarm && hottest < Settings::fire_clear_tenths_c) {
            fire_alarm = false;
        }
    }

    fill_sensor_.set_fire_lock(fire_alarm);

    if (motion_ != nullptr) {
        const auto bin = fill_sensor_.snapshot();
        motion_->update_context(bin.fill_percent, have_any ? hottest : 220);
    }

    taskENTER_CRITICAL();
    snapshot_.analog_temp_tenths_c = analog_temp;
    snapshot_.fire_alarm = fire_alarm;
    taskEXIT_CRITICAL();
}

void HealthMonitor::run()
{
    const bool iwdg_ok = stm32f407::start_watchdog();
    set_hw_mask_bit(HW_IWDG, iwdg_ok);

    TickType_t last_wake = xTaskGetTickCount();
    unsigned tick_count = 0U;
    unsigned eval_cycles = 0U;
    bool blue_led_state = false;

    for (;;) {
        poll_user_button();

        if ((tick_count % analog_temp_divider) == 0U) {
            evaluate_fire_safety();
        }

        if ((tick_count % watchdog_eval_divider) == 0U) {
            ++eval_cycles;
            const TickType_t now = xTaskGetTickCount();
            const bool motion_fresh =
                (now - last_motion_checkin_.load()) <= motion_max_silence_ticks;
            const bool telemetry_fresh =
                (now - last_telemetry_checkin_.load()) <= telemetry_max_silence_ticks;

            if (eval_cycles <= grace_eval_cycles || (motion_fresh && telemetry_fresh)) {
                stm32f407::kick_watchdog();
            } else {
                printf("IWDG warning: stale task(s) motion=%d telemetry=%d (not kicking)\n",
                       motion_fresh ? 1 : 0,
                       telemetry_fresh ? 1 : 0);
            }

            // Blue LED (LD6) 1 Hz heartbeat when healthy.
            if ((eval_cycles % 2U) == 0U) {
                blue_led_state = !blue_led_state;
                stm32f407::set_blue_led(blue_led_state);
            }

            // Orange LED (LD3) signals active motion/tip/shock/tamper/fire alerts.
            bool alert_active = snapshot_.fire_alarm;
            if (motion_ != nullptr) {
                const auto m = motion_->snapshot();
                alert_active = alert_active || m.tipped || m.shock_latched ||
                               m.tamper_detected || m.capturing_post;
            }
            stm32f407::set_orange_led(alert_active && ((eval_cycles % 2U) == 0U));

            std::uint32_t min_stack = std::numeric_limits<std::uint32_t>::max();
            for (std::size_t i = 0U; i < stack_task_count_; ++i) {
                if (stack_tasks_[i] != nullptr) {
                    const auto watermark =
                        static_cast<std::uint32_t>(uxTaskGetStackHighWaterMark(stack_tasks_[i]));
                    min_stack = std::min(min_stack, watermark);
                }
            }
            if (min_stack == std::numeric_limits<std::uint32_t>::max()) {
                min_stack = 0U;
            }

            const auto bin = fill_sensor_.snapshot();
            set_hw_mask_bit(HW_PCA9685, bin.pca9685_ready);

            taskENTER_CRITICAL();
            snapshot_.uptime_s = (xTaskGetTickCount() * portTICK_PERIOD_MS) / 1000U;
            snapshot_.heap_free_bytes = static_cast<std::uint32_t>(xPortGetFreeHeapSize());
            snapshot_.heap_min_bytes =
                static_cast<std::uint32_t>(xPortGetMinimumEverFreeHeapSize());
            snapshot_.min_stack_words = min_stack;
            snapshot_.hw_mask = hw_mask_.load();
            snapshot_.iwdg_active = stm32f407::is_watchdog_active();
            taskEXIT_CRITICAL();

            if (listener_ != nullptr && (eval_cycles % 2U) == 0U) {
                listener_->on_health_updated(snapshot());
            }
        }

        ++tick_count;
        vTaskDelayUntil(&last_wake, poll_period_ticks);
    }
}

} // namespace smartbin
