#pragma once

#include <atomic>
#include <cstdint>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

#include "incident_record.hpp"
#include "ring_buffer.hpp"
#include "stm32f407/lsm9ds1.hpp"
#include "stm32f407/spi_flash.hpp"

namespace smartbin {

class HealthMonitor;

struct MotionSnapshot {
    float ax_g = 0.0F;
    float ay_g = 0.0F;
    float az_g = 1.0F;
    float g_force = 1.0F;
    float roll_deg = 0.0F;
    float pitch_deg = 0.0F;
    float heading_deg = 0.0F;
    float peak_g = 1.0F;
    float max_tilt_deg = 0.0F;
    std::uint32_t incident_count = 0U;
    bool imu_ready = false;
    bool mag_ready = false;
    bool calibrated = false;
    bool tipped = false;
    bool shock_latched = false;
    bool capturing_post = false;
    bool has_incident = false;
    bool flash_crc_ok = true;
    bool tamper_detected = false;
};

class IMotionListener {
public:
    virtual void on_motion_updated(const MotionSnapshot& snapshot) = 0;

protected:
    ~IMotionListener() = default;
};

// 50 Hz FreeRTOS IMU & Black-Box Forensics task:
// - Samples LSM9DS1 (Accel + Gyro @ 50 Hz, Mag @ 10 Hz) over shared I2C1
// - Computes complementary-filtered roll/pitch and tilt-compensated compass heading
// - Detects tip-over (>= 35 deg) and vandalism/shock (>= 2.2 g)
// - Captures 3.0 s (2 s pre + 1 s post) accelerometer waveforms to SST25VF016B
//   SPI NOR Flash with STM32 Hardware CRC-32 tamper verification
class MotionMonitor {
public:
    MotionMonitor(stm32f407::Lsm9ds1& imu,
                  stm32f407::SpiFlash& flash,
                  HealthMonitor& health);

    MotionMonitor(const MotionMonitor&) = delete;
    MotionMonitor& operator=(const MotionMonitor&) = delete;

    // Restores calibration baseline from Sector 0 and scans Sectors 1..8 for
    // the latest black-box record (verifying Hardware CRC-32). Call before start().
    void load_from_flash(float pitch_zero_deg, float roll_zero_deg, bool calibrated);
    void set_listener(IMotionListener* listener) noexcept { listener_ = listener; }
    bool start();

    TaskHandle_t task_handle() const noexcept { return task_handle_; }
    MotionSnapshot snapshot() const;

    // Copies the latest black-box IncidentRecord safely into dst. Returns false if none.
    bool copy_latest_incident(IncidentRecord& dst, bool& crc_ok) const;
    bool take_incident_ready();
    bool take_calibration_saved(float& pitch_zero, float& roll_zero);

    // Thread-safe context updates and commands.
    void update_context(std::uint8_t fill_percent, std::int16_t temp_tenths_c) noexcept;
    void request_calibrate() noexcept;
    void request_tamper_test() noexcept;
    void request_clear_alerts() noexcept;
    void trigger_fire_incident() noexcept;

private:
    enum class CaptureState : std::uint8_t {
        MONITORING,
        POST_CAPTURE,
        COOLDOWN,
    };

    static void task_entry(void* context);

    void run();
    void save_incident(IncidentType type);
    void run_tamper_test();
    std::uint32_t sector_for_event(std::uint32_t event_id) const noexcept;

    stm32f407::Lsm9ds1& imu_;
    stm32f407::SpiFlash& flash_;
    HealthMonitor& health_;
    IMotionListener* listener_ = nullptr;
    TaskHandle_t task_handle_ = nullptr;

    RingBuffer<stm32f407::ImuAccelRaw, incident_sample_count> ring_{};
    IncidentRecord latest_record_{};
    MotionSnapshot snapshot_{};

    float pitch_zero_deg_ = 0.0F;
    float roll_zero_deg_ = 0.0F;
    float filter_pitch_deg_ = 0.0F;
    float filter_roll_deg_ = 0.0F;
    bool filter_initialized_ = false;

    CaptureState capture_state_ = CaptureState::MONITORING;
    IncidentType pending_type_ = IncidentType::NONE;
    int post_ticks_ = 0;
    int cooldown_ticks_ = 0;
    float capture_peak_g_ = 0.0F;
    float capture_max_tilt_ = 0.0F;

    std::atomic<std::uint8_t> ctx_fill_{20U};
    std::atomic<std::int16_t> ctx_temp_tenths_{220};
    std::atomic<bool> calibrate_req_{false};
    std::atomic<bool> tamper_req_{false};
    std::atomic<bool> clear_req_{false};
    std::atomic<bool> fire_req_{false};
    std::atomic<bool> incident_ready_{false};
    std::atomic<bool> calib_saved_{false};
    bool started_ = false;
};

} // namespace smartbin
