#include "smart_bin_telemetry.hpp"

#include <cmath>
#include <cstring>

#include <printf/printf.h>

#include "stm32f407/hardware_safety.hpp"

namespace smartbin {

namespace {

constexpr configSTACK_DEPTH_TYPE telemetry_stack_depth = 768U;
constexpr UBaseType_t telemetry_task_priority = tskIDLE_PRIORITY + 1U;
constexpr TickType_t loop_period_ticks = pdMS_TO_TICKS(200U);
constexpr TickType_t motion_period_ticks = pdMS_TO_TICKS(2000U);
constexpr TickType_t status_period_ticks = pdMS_TO_TICKS(5000U);
constexpr TickType_t diagnostics_period_ticks = pdMS_TO_TICKS(10000U);
constexpr TickType_t flash_save_debounce_ticks = pdMS_TO_TICKS(1500U);

// Static buffer so IncidentRecord (~940 B) never lives on the telemetry task stack.
IncidentRecord upload_record{};

const char* lock_mode_name(stm32f407::LidLockMode mode) noexcept
{
    switch (mode) {
    case stm32f407::LidLockMode::FORCE_LOCK:
        return "lock";
    case stm32f407::LidLockMode::FORCE_UNLOCK:
        return "unlock";
    case stm32f407::LidLockMode::AUTO:
    default:
        return "auto";
    }
}

} // namespace

SmartBinTelemetry::SmartBinTelemetry(network::MqttClient& mqtt,
                                     const stm32f407::DeviceId& device_id,
                                     stm32f407::FillSensor& fill_sensor,
                                     MotionMonitor& motion,
                                     HealthMonitor& health,
                                     stm32f407::SpiFlash& flash,
                                     const stm32f407::EepromEui48& eeprom)
    : mqtt_(mqtt)
    , fill_sensor_(fill_sensor)
    , motion_(motion)
    , health_(health)
    , flash_(flash)
    , eeprom_(eeprom)
{
    snprintf(topic_motion_.data(), topic_motion_.size(), "SBC/%s/motion", device_id.data());
    snprintf(topic_status_.data(), topic_status_.size(), "SBC/%s/status", device_id.data());
    snprintf(topic_diagnostics_.data(),
             topic_diagnostics_.size(),
             "SBC/%s/diagnostics",
             device_id.data());
    snprintf(topic_incident_.data(), topic_incident_.size(), "SBC/%s/incident", device_id.data());
}

bool SmartBinTelemetry::restore_from_flash(float& out_pitch_zero,
                                           float& out_roll_zero,
                                           bool& out_calibrated)
{
    out_pitch_zero = 0.0F;
    out_roll_zero = 0.0F;
    out_calibrated = false;

    if (!flash_.is_ready()) {
        return false;
    }

    PersistentBinState state{};
    if (!flash_.read_sector(state_flash_sector,
                            reinterpret_cast<std::uint8_t*>(&state),
                            sizeof(state))) {
        return false;
    }

    if (state.magic != bin_state_magic || state.version != 1U) {
        return false;
    }

    const std::uint32_t calc =
        stm32f407::hardware_crc32(&state, offsetof(PersistentBinState, crc32));
    if (calc != state.crc32) {
        printf("Sector 0 persistent state CRC mismatch; using defaults\n");
        return false;
    }

    fill_sensor_.restore_state(state.fill_percent,
                               state.full_threshold_percent,
                               state.collection_count);
    out_pitch_zero = state.pitch_zero_deg;
    out_roll_zero = state.roll_zero_deg;
    out_calibrated = (state.imu_calibrated != 0U);
    saved_pitch_zero_ = out_pitch_zero;
    saved_roll_zero_ = out_roll_zero;
    saved_calibrated_ = out_calibrated;

    printf("Restored bin state from Flash: fill=%u%% thresh=%u%% collections=%lu\n",
           static_cast<unsigned>(state.fill_percent),
           static_cast<unsigned>(state.full_threshold_percent),
           static_cast<unsigned long>(state.collection_count));
    return true;
}

bool SmartBinTelemetry::start()
{
    configASSERT(!started_);
    if (xTaskCreate(task_entry,
                    "telemetry",
                    telemetry_stack_depth,
                    this,
                    telemetry_task_priority,
                    &task_handle_) != pdPASS) {
        return false;
    }
    started_ = true;
    return true;
}

void SmartBinTelemetry::on_bin_state_changed(const stm32f407::BinActuatorState&)
{
    status_dirty_.store(true);
    flash_state_dirty_.store(true);
}

void SmartBinTelemetry::task_entry(void* context)
{
    static_cast<SmartBinTelemetry*>(context)->run();
}

bool SmartBinTelemetry::publish_motion(const MotionSnapshot& m)
{
    const int written = snprintf(
        payload_buf_.data(),
        payload_buf_.size(),
        R"({"ready":%u,"mag":%u,"cal":%u,"ax":%.2f,"ay":%.2f,"az":%.2f,"g":%.2f,"roll":%.1f,"pitch":%.1f,"heading":%.1f,"tipped":%u,"shock":%u})",
        m.imu_ready ? 1U : 0U,
        m.mag_ready ? 1U : 0U,
        m.calibrated ? 1U : 0U,
        static_cast<double>(m.ax_g),
        static_cast<double>(m.ay_g),
        static_cast<double>(m.az_g),
        static_cast<double>(m.g_force),
        static_cast<double>(m.roll_deg),
        static_cast<double>(m.pitch_deg),
        static_cast<double>(m.heading_deg),
        m.tipped ? 1U : 0U,
        m.shock_latched ? 1U : 0U);
    if (written <= 0 || static_cast<std::size_t>(written) >= payload_buf_.size()) {
        return false;
    }
    return mqtt_.publish(topic_motion_.data(), payload_buf_.data());
}

bool SmartBinTelemetry::publish_status(const stm32f407::BinActuatorState& b,
                                       const MotionSnapshot& m,
                                       const HealthSnapshot& h)
{
    std::array<char, 16> analog_str{};
    if (h.analog_temp_tenths_c.has_value()) {
        snprintf(analog_str.data(),
                 analog_str.size(),
                 "%.1f",
                 static_cast<double>(*h.analog_temp_tenths_c) / 10.0);
    } else {
        snprintf(analog_str.data(), analog_str.size(), "null");
    }

    const int written = snprintf(
        payload_buf_.data(),
        payload_buf_.size(),
        R"({"fill":%u,"threshold":%u,"lid_locked":%u,"lock_mode":"%s","collections":%lu,"fire":%u,"tipped":%u,"shock":%u,"tamper":%u,"flash_crc_ok":%u,"incidents":%lu,"analog_temp":%s})",
        static_cast<unsigned>(b.fill_percent),
        static_cast<unsigned>(b.full_threshold_percent),
        b.lid_locked ? 1U : 0U,
        lock_mode_name(b.lock_mode),
        static_cast<unsigned long>(b.collection_count),
        h.fire_alarm ? 1U : 0U,
        m.tipped ? 1U : 0U,
        m.shock_latched ? 1U : 0U,
        m.tamper_detected ? 1U : 0U,
        m.flash_crc_ok ? 1U : 0U,
        static_cast<unsigned long>(m.incident_count),
        analog_str.data());
    if (written <= 0 || static_cast<std::size_t>(written) >= payload_buf_.size()) {
        return false;
    }
    return mqtt_.publish(topic_status_.data(), payload_buf_.data());
}

bool SmartBinTelemetry::publish_diagnostics(const HealthSnapshot& h)
{
    const int written = snprintf(
        payload_buf_.data(),
        payload_buf_.size(),
        R"({"uptime_s":%lu,"heap_free":%lu,"heap_min":%lu,"min_stack":%lu,"reset":"%s","iwdg":%u,"hw_mask":%u,"eui48":"%s"})",
        static_cast<unsigned long>(h.uptime_s),
        static_cast<unsigned long>(h.heap_free_bytes),
        static_cast<unsigned long>(h.heap_min_bytes),
        static_cast<unsigned long>(h.min_stack_words),
        stm32f407::reset_cause_name(h.reset_cause),
        h.iwdg_active ? 1U : 0U,
        static_cast<unsigned>(h.hw_mask),
        eeprom_.formatted());
    if (written <= 0 || static_cast<std::size_t>(written) >= payload_buf_.size()) {
        return false;
    }
    return mqtt_.publish(topic_diagnostics_.data(), payload_buf_.data());
}

bool SmartBinTelemetry::publish_latest_incident()
{
    bool crc_ok = true;
    if (!motion_.copy_latest_incident(upload_record, crc_ok)) {
        return mqtt_.publish(topic_incident_.data(), R"({"empty":true})");
    }

    int pos = snprintf(
        payload_buf_.data(),
        payload_buf_.size(),
        R"({"empty":false,"id":%lu,"type":"%s","peak_g":%.2f,"tilt":%.1f,"temp":%.1f,"fill":%u,"crc_ok":%u,"g":[)",
        static_cast<unsigned long>(upload_record.event_id),
        incident_type_name(static_cast<IncidentType>(upload_record.incident_type)),
        static_cast<double>(upload_record.peak_g),
        static_cast<double>(upload_record.max_tilt_deg),
        static_cast<double>(upload_record.temp_tenths_c) / 10.0,
        static_cast<unsigned>(upload_record.fill_percent),
        crc_ok ? 1U : 0U);
    if (pos <= 0 || static_cast<std::size_t>(pos) >= payload_buf_.size()) {
        return false;
    }

    // Downsample 150 samples (50 Hz) -> 75 points (25 Hz): 50 pre-trigger + 25 post-trigger.
    for (std::size_t i = 0U; i < incident_sample_count; i += 2U) {
        const auto& s = upload_record.samples[i];
        const float ax = stm32f407::Lsm9ds1::raw_accel_to_g(s.ax);
        const float ay = stm32f407::Lsm9ds1::raw_accel_to_g(s.ay);
        const float az = stm32f407::Lsm9ds1::raw_accel_to_g(s.az);
        const float g = std::sqrt((ax * ax) + (ay * ay) + (az * az));

        const int written = snprintf(payload_buf_.data() + pos,
                                     payload_buf_.size() - static_cast<std::size_t>(pos),
                                     (i == 0U) ? "%.2f" : ",%.2f",
                                     static_cast<double>(g));
        if (written <= 0 || static_cast<std::size_t>(pos + written + 3) >= payload_buf_.size()) {
            break;
        }
        pos += written;
    }

    payload_buf_[static_cast<std::size_t>(pos++)] = ']';
    payload_buf_[static_cast<std::size_t>(pos++)] = '}';
    payload_buf_[static_cast<std::size_t>(pos)] = '\0';

    return mqtt_.publish(topic_incident_.data(), payload_buf_.data());
}

void SmartBinTelemetry::save_state_to_flash(const stm32f407::BinActuatorState& b,
                                            const MotionSnapshot& m,
                                            float pitch_zero,
                                            float roll_zero,
                                            bool calibrated)
{
    if (!flash_.is_ready()) {
        return;
    }

    PersistentBinState rec{};
    rec.magic = bin_state_magic;
    rec.version = 1U;
    rec.fill_percent = b.fill_percent;
    rec.full_threshold_percent = b.full_threshold_percent;
    rec.collection_count = b.collection_count;
    rec.incident_count = m.incident_count;
    rec.pitch_zero_deg = pitch_zero;
    rec.roll_zero_deg = roll_zero;
    rec.imu_calibrated = calibrated ? 1U : 0U;
    rec.crc32 = stm32f407::hardware_crc32(&rec, offsetof(PersistentBinState, crc32));

    (void)flash_.write_sector(state_flash_sector,
                              reinterpret_cast<const std::uint8_t*>(&rec),
                              sizeof(rec));
}

void SmartBinTelemetry::run()
{
    TickType_t last_motion_pub = 0U;
    TickType_t last_status_pub = 0U;
    TickType_t last_diag_pub = 0U;
    TickType_t flash_dirty_since = 0U;
    bool flash_pending = false;
    bool prev_alert_bits = false;

    for (;;) {
        health_.check_in(SupervisedTask::TELEMETRY);
        const TickType_t now = xTaskGetTickCount();

        if (motion_.take_calibration_saved(saved_pitch_zero_, saved_roll_zero_)) {
            saved_calibrated_ = true;
            flash_state_dirty_.store(true);
        }

        if (flash_state_dirty_.exchange(false)) {
            flash_pending = true;
            flash_dirty_since = now;
        }
        if (flash_pending && (now - flash_dirty_since) >= flash_save_debounce_ticks) {
            flash_pending = false;
            save_state_to_flash(fill_sensor_.snapshot(),
                                motion_.snapshot(),
                                saved_pitch_zero_,
                                saved_roll_zero_,
                                saved_calibrated_);
        }

        if (motion_.take_incident_ready()) {
            incident_upload_req_.store(true);
            status_dirty_.store(true);
        }

        const auto bin = fill_sensor_.snapshot();
        const auto mot = motion_.snapshot();
        const auto hlt = health_.snapshot();

        const bool alert_bits = hlt.fire_alarm || mot.tipped || mot.shock_latched || mot.tamper_detected;
        if (alert_bits != prev_alert_bits) {
            prev_alert_bits = alert_bits;
            status_dirty_.store(true);
        }

        if (mqtt_.is_connected()) {
            if (incident_upload_req_.load()) {
                if (publish_latest_incident()) {
                    incident_upload_req_.store(false);
                }
            }

            if (status_dirty_.load() || (now - last_status_pub) >= status_period_ticks) {
                if (publish_status(bin, mot, hlt)) {
                    status_dirty_.store(false);
                    last_status_pub = now;
                }
            }

            if ((now - last_motion_pub) >= motion_period_ticks) {
                if (publish_motion(mot)) {
                    last_motion_pub = now;
                }
            }

            if ((now - last_diag_pub) >= diagnostics_period_ticks) {
                if (publish_diagnostics(hlt)) {
                    last_diag_pub = now;
                }
            }
        }

        vTaskDelay(loop_period_ticks);
    }
}

} // namespace smartbin
