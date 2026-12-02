#pragma once

#include <array>
#include <atomic>
#include <cstdint>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

#include "health_monitor.hpp"
#include "motion_monitor.hpp"
#include "mqtt_client.hpp"
#include "stm32f407/device_id.hpp"
#include "stm32f407/eeprom_eui48.hpp"
#include "stm32f407/fill_sensor.hpp"
#include "stm32f407/spi_flash.hpp"

namespace smartbin {

// Consolidated MQTT JSON telemetry publisher & Sector-0 persistent state writer:
// - SBC/<DeviceID>/motion       (IMU accel/gyro/mag/tilt/heading/g-force)
// - SBC/<DeviceID>/status       (fill, threshold, lid lock, alerts, fire, CRC)
// - SBC/<DeviceID>/diagnostics  (RTOS heap, min stack, uptime, reset cause, HW mask, EUI-48)
// - SBC/<DeviceID>/incident     (SPI Flash black-box record + 75-pt waveform + CRC-32)
class SmartBinTelemetry final : public stm32f407::IBinStateListener {
public:
    SmartBinTelemetry(network::MqttClient& mqtt,
                      const stm32f407::DeviceId& device_id,
                      stm32f407::FillSensor& fill_sensor,
                      MotionMonitor& motion,
                      HealthMonitor& health,
                      stm32f407::SpiFlash& flash,
                      const stm32f407::EepromEui48& eeprom);

    SmartBinTelemetry(const SmartBinTelemetry&) = delete;
    SmartBinTelemetry& operator=(const SmartBinTelemetry&) = delete;

    // Restores persistent bin config from SPI Flash Sector 0 before tasks start.
    bool restore_from_flash(float& out_pitch_zero, float& out_roll_zero, bool& out_calibrated);

    bool start();
    TaskHandle_t task_handle() const noexcept { return task_handle_; }

    void on_bin_state_changed(const stm32f407::BinActuatorState& state) override;
    void request_incident_upload() noexcept { incident_upload_req_.store(true); }

private:
    static void task_entry(void* context);

    void run();
    bool publish_motion(const MotionSnapshot& m);
    bool publish_status(const stm32f407::BinActuatorState& b,
                        const MotionSnapshot& m,
                        const HealthSnapshot& h);
    bool publish_diagnostics(const HealthSnapshot& h);
    bool publish_latest_incident();
    void save_state_to_flash(const stm32f407::BinActuatorState& b,
                             const MotionSnapshot& m,
                             float pitch_zero,
                             float roll_zero,
                             bool calibrated);

    network::MqttClient& mqtt_;
    stm32f407::FillSensor& fill_sensor_;
    MotionMonitor& motion_;
    HealthMonitor& health_;
    stm32f407::SpiFlash& flash_;
    const stm32f407::EepromEui48& eeprom_;

    TaskHandle_t task_handle_ = nullptr;
    std::array<char, 64> topic_motion_{};
    std::array<char, 64> topic_status_{};
    std::array<char, 64> topic_diagnostics_{};
    std::array<char, 64> topic_incident_{};
    std::array<char, 768> payload_buf_{};

    std::atomic<bool> status_dirty_{true};
    std::atomic<bool> flash_state_dirty_{false};
    std::atomic<bool> incident_upload_req_{false};
    float saved_pitch_zero_ = 0.0F;
    float saved_roll_zero_ = 0.0F;
    bool saved_calibrated_ = false;
    bool started_ = false;
};

} // namespace smartbin
