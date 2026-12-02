#include "motion_monitor.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <printf/printf.h>

#include "health_monitor.hpp"
#include "settings.hpp"
#include "stm32f407/hardware_safety.hpp"

namespace smartbin {

namespace {

constexpr configSTACK_DEPTH_TYPE motion_stack_depth = 640U;
constexpr UBaseType_t motion_task_priority = tskIDLE_PRIORITY + 3U;
constexpr TickType_t sample_period_ticks = pdMS_TO_TICKS(20U); // 50 Hz
constexpr float dt_sec = 0.02F;
constexpr float rad_to_deg = 57.2957795F;
constexpr float deg_to_rad = 0.0174532925F;
constexpr float comp_alpha = 0.96F;
constexpr int calib_sample_target = 25;   // 0.5 s @ 50 Hz
constexpr int post_capture_ticks = 50;    // 1.0 s post-trigger @ 50 Hz
constexpr int cooldown_duration_ticks = 100; // 2.0 s cooldown
constexpr unsigned mag_divider = 5U;      // 10 Hz magnetometer reads
constexpr unsigned ui_notify_divider = 10U; // 5 Hz listener updates

// Static scratch records so ~940 B IncidentRecord buffers never sit on the task stack.
IncidentRecord scan_record{};
IncidentRecord scratch_record{};

} // namespace

MotionMonitor::MotionMonitor(stm32f407::Lsm9ds1& imu,
                             stm32f407::SpiFlash& flash,
                             HealthMonitor& health)
    : imu_(imu)
    , flash_(flash)
    , health_(health)
{
}

std::uint32_t MotionMonitor::sector_for_event(std::uint32_t event_id) const noexcept
{
    if (event_id == 0U) {
        return incident_first_sector;
    }
    return incident_first_sector + ((event_id - 1U) % incident_sector_slots);
}

void MotionMonitor::load_from_flash(float pitch_zero_deg, float roll_zero_deg, bool calibrated)
{
    pitch_zero_deg_ = pitch_zero_deg;
    roll_zero_deg_ = roll_zero_deg;
    snapshot_.calibrated = calibrated;
    snapshot_.imu_ready = imu_.is_ready();
    snapshot_.mag_ready = imu_.is_mag_ready();
    snapshot_.has_incident = false;
    snapshot_.flash_crc_ok = true;
    snapshot_.tamper_detected = false;
    snapshot_.incident_count = 0U;

    std::memset(&latest_record_, 0, sizeof(latest_record_));
    if (!flash_.is_ready()) {
        return;
    }

    // Scan all 8 rotating incident sectors to find the highest event_id.
    bool found = false;
    std::uint32_t best_id = 0U;
    bool best_crc_ok = true;

    for (std::uint32_t slot = 0U; slot < incident_sector_slots; ++slot) {
        std::memset(&scan_record, 0, sizeof(scan_record));
        if (!flash_.read_sector(incident_first_sector + slot,
                                reinterpret_cast<std::uint8_t*>(&scan_record),
                                sizeof(scan_record))) {
            continue;
        }
        if (scan_record.magic != incident_magic || scan_record.event_id == 0U) {
            continue;
        }
        const std::uint32_t calc =
            stm32f407::hardware_crc32(&scan_record, offsetof(IncidentRecord, crc32));
        const bool ok = (calc == scan_record.crc32);
        if (!found || scan_record.event_id > best_id) {
            found = true;
            best_id = scan_record.event_id;
            best_crc_ok = ok;
            latest_record_ = scan_record;
        }
    }

    if (found) {
        snapshot_.has_incident = true;
        snapshot_.incident_count = best_id;
        snapshot_.peak_g = latest_record_.peak_g;
        snapshot_.max_tilt_deg = latest_record_.max_tilt_deg;
        snapshot_.flash_crc_ok = best_crc_ok;
        snapshot_.tamper_detected = !best_crc_ok;
        printf("BlackBox restored: event #%lu peak=%.2fg CRC=%s\n",
               static_cast<unsigned long>(best_id),
               static_cast<double>(latest_record_.peak_g),
               best_crc_ok ? "OK" : "TAMPER_FAIL");
    }
}

bool MotionMonitor::start()
{
    configASSERT(!started_);
    if (xTaskCreate(task_entry,
                    "motion",
                    motion_stack_depth,
                    this,
                    motion_task_priority,
                    &task_handle_) != pdPASS) {
        return false;
    }
    started_ = true;
    return true;
}

MotionSnapshot MotionMonitor::snapshot() const
{
    taskENTER_CRITICAL();
    const MotionSnapshot copy = snapshot_;
    taskEXIT_CRITICAL();
    return copy;
}

bool MotionMonitor::copy_latest_incident(IncidentRecord& dst, bool& crc_ok) const
{
    taskENTER_CRITICAL();
    const bool has = snapshot_.has_incident;
    crc_ok = snapshot_.flash_crc_ok;
    if (has) {
        dst = latest_record_;
    }
    taskEXIT_CRITICAL();
    return has;
}

bool MotionMonitor::take_incident_ready()
{
    return incident_ready_.exchange(false);
}

bool MotionMonitor::take_calibration_saved(float& pitch_zero, float& roll_zero)
{
    if (!calib_saved_.exchange(false)) {
        return false;
    }
    taskENTER_CRITICAL();
    pitch_zero = pitch_zero_deg_;
    roll_zero = roll_zero_deg_;
    taskEXIT_CRITICAL();
    return true;
}

void MotionMonitor::update_context(std::uint8_t fill_percent, std::int16_t temp_tenths_c) noexcept
{
    ctx_fill_.store(fill_percent);
    ctx_temp_tenths_.store(temp_tenths_c);
}

void MotionMonitor::request_calibrate() noexcept
{
    calibrate_req_.store(true);
}

void MotionMonitor::request_tamper_test() noexcept
{
    tamper_req_.store(true);
}

void MotionMonitor::request_clear_alerts() noexcept
{
    clear_req_.store(true);
}

void MotionMonitor::trigger_fire_incident() noexcept
{
    fire_req_.store(true);
}

void MotionMonitor::task_entry(void* context)
{
    static_cast<MotionMonitor*>(context)->run();
}

void MotionMonitor::save_incident(IncidentType type)
{
    const std::uint32_t next_id = snapshot_.incident_count + 1U;

    std::memset(&scratch_record, 0, sizeof(scratch_record));
    scratch_record.magic = incident_magic;
    scratch_record.event_id = next_id;
    scratch_record.uptime_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
    scratch_record.peak_g = capture_peak_g_;
    scratch_record.max_tilt_deg = capture_max_tilt_;
    scratch_record.temp_tenths_c = ctx_temp_tenths_.load();
    scratch_record.fill_percent = ctx_fill_.load();
    scratch_record.incident_type = static_cast<std::uint8_t>(type);
    ring_.copy_chronological(scratch_record.samples);
    scratch_record.crc32 =
        stm32f407::hardware_crc32(&scratch_record, offsetof(IncidentRecord, crc32));

    bool crc_ok = true;
    if (flash_.is_ready()) {
        const std::uint32_t sector = sector_for_event(next_id);
        if (flash_.write_sector(sector,
                                reinterpret_cast<const std::uint8_t*>(&scratch_record),
                                sizeof(scratch_record))) {
            std::memset(&scan_record, 0, sizeof(scan_record));
            if (flash_.read_sector(sector,
                                   reinterpret_cast<std::uint8_t*>(&scan_record),
                                   sizeof(scan_record))) {
                const std::uint32_t verify =
                    stm32f407::hardware_crc32(&scan_record, offsetof(IncidentRecord, crc32));
                crc_ok = (verify == scan_record.crc32 &&
                          scan_record.crc32 == scratch_record.crc32);
            }
        }
    }

    taskENTER_CRITICAL();
    latest_record_ = scratch_record;
    snapshot_.incident_count = next_id;
    snapshot_.has_incident = true;
    snapshot_.peak_g = scratch_record.peak_g;
    snapshot_.max_tilt_deg = scratch_record.max_tilt_deg;
    snapshot_.flash_crc_ok = crc_ok;
    snapshot_.tamper_detected = !crc_ok;
    if (type == IncidentType::SHOCK_VANDALISM) {
        snapshot_.shock_latched = true;
    }
    taskEXIT_CRITICAL();

    incident_ready_.store(true);
    printf("BlackBox saved #%lu (%s) peak=%.2fg tilt=%.1fdeg CRC=%s\n",
           static_cast<unsigned long>(next_id),
           incident_type_name(type),
           static_cast<double>(scratch_record.peak_g),
           static_cast<double>(scratch_record.max_tilt_deg),
           crc_ok ? "OK" : "FAIL");
}

void MotionMonitor::run_tamper_test()
{
    if (!snapshot_.has_incident) {
        capture_peak_g_ = snapshot_.g_force;
        capture_max_tilt_ = std::max(std::fabs(snapshot_.roll_deg), std::fabs(snapshot_.pitch_deg));
        save_incident(IncidentType::TAMPER_TEST);
    }

    // Flip 1 LSB at sample 100 (t = 0 impact boundary) WITHOUT recomputing CRC-32.
    std::memset(&scratch_record, 0, sizeof(scratch_record));
    bool read_ok = false;
    const std::uint32_t sector = sector_for_event(latest_record_.event_id);

    if (flash_.is_ready()) {
        read_ok = flash_.read_sector(sector,
                                     reinterpret_cast<std::uint8_t*>(&scratch_record),
                                     sizeof(scratch_record));
    }
    if (!read_ok) {
        scratch_record = latest_record_;
    }

    // Perturb sample 100 (t = 0 impact boundary) WITHOUT recomputing CRC-32;
    // incrementing rather than XOR avoids toggling back to a valid CRC on repeated clicks.
    scratch_record.samples[100].az = static_cast<std::int16_t>(scratch_record.samples[100].az + 1);

    if (flash_.is_ready()) {
        (void)flash_.write_sector(sector,
                                  reinterpret_cast<const std::uint8_t*>(&scratch_record),
                                  sizeof(scratch_record));
        (void)flash_.read_sector(sector,
                                 reinterpret_cast<std::uint8_t*>(&scratch_record),
                                 sizeof(scratch_record));
    }

    const std::uint32_t calc =
        stm32f407::hardware_crc32(&scratch_record, offsetof(IncidentRecord, crc32));
    const bool crc_matches = (calc == scratch_record.crc32);

    taskENTER_CRITICAL();
    latest_record_ = scratch_record;
    snapshot_.flash_crc_ok = crc_matches;
    snapshot_.tamper_detected = !crc_matches;
    taskEXIT_CRITICAL();

    incident_ready_.store(true);
    printf("Tamper test on sector %lu: Hardware CRC-32 %s\n",
           static_cast<unsigned long>(sector),
           crc_matches ? "MATCH" : "MISMATCH (TAMPER DETECTED)");
}

void MotionMonitor::run()
{
    TickType_t last_wake = xTaskGetTickCount();
    unsigned tick_counter = 0U;
    int calib_samples = snapshot_.calibrated ? calib_sample_target : 0;
    float calib_pitch_sum = 0.0F;
    float calib_roll_sum = 0.0F;
    bool prev_tipped = false;

    for (;;) {
        health_.check_in(SupervisedTask::MOTION);

        if (clear_req_.exchange(false)) {
            taskENTER_CRITICAL();
            snapshot_.shock_latched = false;
            snapshot_.tamper_detected = false;
            snapshot_.flash_crc_ok = true;
            taskEXIT_CRITICAL();
        }

        if (calibrate_req_.exchange(false)) {
            calib_samples = 0;
            calib_pitch_sum = 0.0F;
            calib_roll_sum = 0.0F;
            filter_initialized_ = false;
            taskENTER_CRITICAL();
            snapshot_.calibrated = false;
            taskEXIT_CRITICAL();
            printf("IMU level calibration started...\n");
        }

        if (tamper_req_.exchange(false) && capture_state_ != CaptureState::POST_CAPTURE) {
            run_tamper_test();
            last_wake = xTaskGetTickCount();
        }

        if (capture_state_ == CaptureState::MONITORING && fire_req_.exchange(false)) {
            capture_peak_g_ = snapshot_.g_force;
            capture_max_tilt_ =
                std::max(std::fabs(snapshot_.roll_deg), std::fabs(snapshot_.pitch_deg));
            save_incident(IncidentType::FIRE_OVERHEAT);
            last_wake = xTaskGetTickCount();
        }

        stm32f407::ImuSample sample{};
        const bool read_mag = (tick_counter % mag_divider) == 0U;
        if (imu_.is_ready() && imu_.read_sample(sample, read_mag)) {
            ring_.push(sample.accel_raw);

            const float g_sq = (sample.ax_g * sample.ax_g) + (sample.ay_g * sample.ay_g) +
                               (sample.az_g * sample.az_g);
            const float g_now = std::sqrt(g_sq);

            const float accel_roll = std::atan2(sample.ay_g, sample.az_g) * rad_to_deg;
            const float accel_pitch =
                std::atan2(-sample.ax_g,
                           std::sqrt((sample.ay_g * sample.ay_g) + (sample.az_g * sample.az_g))) *
                rad_to_deg;

            if (!filter_initialized_) {
                filter_roll_deg_ = accel_roll;
                filter_pitch_deg_ = accel_pitch;
                filter_initialized_ = true;
            } else {
                filter_roll_deg_ =
                    comp_alpha * (filter_roll_deg_ + (sample.gx_dps * dt_sec)) +
                    ((1.0F - comp_alpha) * accel_roll);
                filter_pitch_deg_ =
                    comp_alpha * (filter_pitch_deg_ + (sample.gy_dps * dt_sec)) +
                    ((1.0F - comp_alpha) * accel_pitch);
            }

            if (calib_samples < calib_sample_target) {
                // Only accumulate stationary samples near 1 g.
                if (g_now > 0.75F && g_now < 1.25F) {
                    calib_pitch_sum += accel_pitch;
                    calib_roll_sum += accel_roll;
                    ++calib_samples;
                    if (calib_samples == calib_sample_target) {
                        pitch_zero_deg_ = calib_pitch_sum / static_cast<float>(calib_sample_target);
                        roll_zero_deg_ = calib_roll_sum / static_cast<float>(calib_sample_target);
                        taskENTER_CRITICAL();
                        snapshot_.calibrated = true;
                        taskEXIT_CRITICAL();
                        calib_saved_.store(true);
                        printf("IMU calibrated: pitch0=%.1f roll0=%.1f\n",
                               static_cast<double>(pitch_zero_deg_),
                               static_cast<double>(roll_zero_deg_));
                    }
                }
            }

            const float rel_roll = filter_roll_deg_ - roll_zero_deg_;
            const float rel_pitch = filter_pitch_deg_ - pitch_zero_deg_;
            const float max_tilt = std::max(std::fabs(rel_roll), std::fabs(rel_pitch));

            float heading = snapshot_.heading_deg;
            if (sample.mag_valid) {
                const float r_rad = rel_roll * deg_to_rad;
                const float p_rad = rel_pitch * deg_to_rad;
                const float xh = (sample.mx_gauss * std::cos(p_rad)) +
                                 (sample.mz_gauss * std::sin(p_rad));
                const float yh = (sample.mx_gauss * std::sin(r_rad) * std::sin(p_rad)) +
                                 (sample.my_gauss * std::cos(r_rad)) -
                                 (sample.mz_gauss * std::sin(r_rad) * std::cos(p_rad));
                heading = std::atan2(-yh, xh) * rad_to_deg;
                if (heading < 0.0F) {
                    heading += 360.0F;
                }
            }

            // Tip-over hysteresis (>= 35 deg latches, < 20 deg clears).
            bool tipped = prev_tipped;
            if (!tipped && snapshot_.calibrated && max_tilt >= Settings::tip_trigger_deg) {
                tipped = true;
            } else if (tipped && max_tilt < Settings::tip_clear_deg) {
                tipped = false;
            }
            const bool tip_rising_edge = tipped && !prev_tipped;
            prev_tipped = tipped;

            // Vandalism/shock + tip-over capture FSM.
            if (capture_state_ == CaptureState::MONITORING) {
                if (g_now >= Settings::shock_threshold_g) {
                    capture_peak_g_ = g_now;
                    capture_max_tilt_ = max_tilt;
                    pending_type_ = IncidentType::SHOCK_VANDALISM;
                    post_ticks_ = post_capture_ticks;
                    capture_state_ = CaptureState::POST_CAPTURE;
                } else if (tip_rising_edge) {
                    capture_peak_g_ = g_now;
                    capture_max_tilt_ = max_tilt;
                    pending_type_ = IncidentType::TIP_OVER;
                    post_ticks_ = post_capture_ticks;
                    capture_state_ = CaptureState::POST_CAPTURE;
                }
            } else if (capture_state_ == CaptureState::POST_CAPTURE) {
                capture_peak_g_ = std::max(capture_peak_g_, g_now);
                capture_max_tilt_ = std::max(capture_max_tilt_, max_tilt);
                if (--post_ticks_ <= 0) {
                    save_incident(pending_type_);
                    cooldown_ticks_ = cooldown_duration_ticks;
                    capture_state_ = CaptureState::COOLDOWN;
                    last_wake = xTaskGetTickCount();
                }
            } else if (capture_state_ == CaptureState::COOLDOWN) {
                if (--cooldown_ticks_ <= 0) {
                    capture_state_ = CaptureState::MONITORING;
                }
            }

            taskENTER_CRITICAL();
            snapshot_.imu_ready = true;
            snapshot_.mag_ready = imu_.is_mag_ready();
            snapshot_.ax_g = sample.ax_g;
            snapshot_.ay_g = sample.ay_g;
            snapshot_.az_g = sample.az_g;
            snapshot_.g_force = g_now;
            snapshot_.roll_deg = rel_roll;
            snapshot_.pitch_deg = rel_pitch;
            snapshot_.heading_deg = heading;
            snapshot_.tipped = tipped;
            snapshot_.capturing_post = (capture_state_ == CaptureState::POST_CAPTURE);
            taskEXIT_CRITICAL();
        }

        if (listener_ != nullptr && (tick_counter % ui_notify_divider) == 0U) {
            listener_->on_motion_updated(snapshot());
        }

        ++tick_counter;
        vTaskDelayUntil(&last_wake, sample_period_ticks);
    }
}

} // namespace smartbin
