#include "ui.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include <printf/printf.h>

#include "settings.hpp"
#include "stm32f407/hardware_safety.hpp"

namespace {

constexpr configSTACK_DEPTH_TYPE ui_stack_depth = 512U;
constexpr UBaseType_t ui_task_priority = tskIDLE_PRIORITY + 1U;

using Line = std::array<char, stm32f407::Wh1602::columns>;

Line blank_line()
{
    Line line;
    line.fill(' ');
    return line;
}

Line text_line(std::string_view text)
{
    Line line = blank_line();
    std::copy_n(text.begin(), std::min(text.size(), line.size()), line.begin());
    return line;
}

Line formatted_line(const char* text)
{
    return text_line(std::string_view(text, std::strlen(text)));
}

Line whole_line(std::uint8_t value)
{
    Line line = blank_line();
    std::to_chars(line.data(), line.end(), value);
    return line;
}

template <typename Value, typename Format>
Line value_line(const std::optional<Value>& value, Format format)
{
    return value ? format(*value) : text_line("--");
}

} // namespace

namespace ui {

Ui::Ui(stm32f407::Wh1602& display, const std::array<std::uint8_t, 4>& ip)
    : display_(display)
    , ip_line_(blank_line())
{
    char* position = ip_line_.data();
    for (std::size_t index = 0U; index < ip.size(); ++index) {
        if (index != 0U) {
            *position++ = '.';
        }
        position = std::to_chars(position, ip_line_.end(), ip[index]).ptr;
    }
}

bool Ui::start()
{
    configASSERT(task_ == nullptr);

    return xTaskCreate(task_entry, "ui", ui_stack_depth, this, ui_task_priority, &task_) ==
           pdPASS;
}

void Ui::on_humidity_changed(std::uint8_t humidity)
{
    change([humidity](State& state) { state.humidity = humidity; });
}

void Ui::on_temperature_changed(std::int16_t temperature)
{
    change([temperature](State& state) { state.temperature = temperature; });
}

void Ui::on_fill_level_changed(std::uint8_t fill_percent)
{
    change([fill_percent](State& state) { state.fill_level = fill_percent; });
}

void Ui::on_bin_state_changed(const stm32f407::BinActuatorState& bin)
{
    change([bin](State& state) {
        state.bin = bin;
        state.fill_level = bin.fill_percent;
    });
}

void Ui::on_motion_updated(const smartbin::MotionSnapshot& motion)
{
    change([motion](State& state) { state.motion = motion; });
}

void Ui::on_health_updated(const smartbin::HealthSnapshot& health)
{
    change([health](State& state) { state.health = health; });
}

void Ui::on_button_event(const stm32f407::ButtonEvent& event)
{
    if (event.type != stm32f407::ButtonEventType::PRESSED) {
        return;
    }

    std::size_t step;
    if (event.button == stm32f407::Button::SW1) {
        step = 1U;
    } else if (event.button == stm32f407::Button::SW3) {
        step = screen_count - 1U;
    } else {
        return;
    }

    change([step](State& state) {
        const std::size_t screen = static_cast<std::size_t>(state.screen);
        state.screen = static_cast<Screen>((screen + step) % screen_count);
    });
}

void Ui::on_link_state_changed(network::LinkState state)
{
    const bool link_up = state == network::LinkState::UP;
    change([link_up](State& state) { state.link_up = link_up; });
}

void Ui::on_broker_connection_changed(bool connected)
{
    change([connected](State& state) { state.broker_connected = connected; });
}

template <typename Update>
void Ui::change(Update update)
{
    configASSERT(task_ != nullptr);

    taskENTER_CRITICAL();
    update(state_);
    taskEXIT_CRITICAL();

    xTaskNotifyGive(task_);
}

void Ui::task_entry(void* context)
{
    static_cast<Ui*>(context)->run();
}

void Ui::run()
{
    display_.initialize();
    display_.set_backlight(true);

    for (;;) {
        taskENTER_CRITICAL();
        const State state = state_;
        taskEXIT_CRITICAL();

        draw(state);
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

void Ui::draw(const State& state)
{
    Line title = blank_line();
    Line value = blank_line();
    char buf[24]{};

    switch (state.screen) {
    case Screen::NETWORK: {
        constexpr std::size_t mqtt_column = 8U;
        const std::string_view mqtt = state.broker_connected ? "MQTT on" : "MQTT off";
        title = ip_line_;
        value = text_line(state.link_up ? "ETH on" : "ETH off");
        std::copy(mqtt.begin(), mqtt.end(), value.begin() + mqtt_column);
        break;
    }
    case Screen::FILL_LEVEL: {
        if (state.fill_level.has_value()) {
            const bool full = *state.fill_level >= state.bin.full_threshold_percent;
            const char* tag = state.health.fire_alarm ? "FIRE" : (full ? "FULL" : "OK");
            snprintf(buf, sizeof(buf), "Bin %3u%% %s", static_cast<unsigned>(*state.fill_level), tag);
            title = formatted_line(buf);
            snprintf(buf,
                     sizeof(buf),
                     "Lid:%s #%lu",
                     state.bin.lid_locked ? "LOCK" : "OPEN",
                     static_cast<unsigned long>(state.bin.collection_count));
            value = formatted_line(buf);
        } else {
            title = text_line("Bin Fill       %");
            value = text_line("--");
        }
        break;
    }
    case Screen::TEMPERATURE: {
        title = text_line(state.health.fire_alarm ? "Temp FIRE!    C" : "Temp (DHT/LM)  C");
        title[14] = stm32f407::Wh1602::degree;
        if (state.temperature.has_value() && state.health.analog_temp_tenths_c.has_value()) {
            snprintf(buf,
                     sizeof(buf),
                     "%.1f  A:%.1f",
                     static_cast<double>(*state.temperature) / 10.0,
                     static_cast<double>(*state.health.analog_temp_tenths_c) / 10.0);
            value = formatted_line(buf);
        } else if (state.temperature.has_value()) {
            snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(*state.temperature) / 10.0);
            value = formatted_line(buf);
        } else if (state.health.analog_temp_tenths_c.has_value()) {
            snprintf(buf,
                     sizeof(buf),
                     "A:%.1f",
                     static_cast<double>(*state.health.analog_temp_tenths_c) / 10.0);
            value = formatted_line(buf);
        } else {
            value = text_line("--");
        }
        break;
    }
    case Screen::HUMIDITY:
        title = text_line("Humidity       %");
        value = value_line(state.humidity, whole_line);
        break;
    case Screen::TILT_MOTION: {
        const char* status = state.motion.tipped
                                 ? "TIP!"
                                 : (state.motion.shock_latched ? "SHK!" : "OK");
        snprintf(buf, sizeof(buf), "Tilt IMU  %s", status);
        title = formatted_line(buf);
        if (state.motion.imu_ready) {
            snprintf(buf,
                     sizeof(buf),
                     "R%+3d P%+3d %4.2fg",
                     static_cast<int>(std::lround(state.motion.roll_deg)),
                     static_cast<int>(std::lround(state.motion.pitch_deg)),
                     static_cast<double>(state.motion.g_force));
            value = formatted_line(buf);
        } else {
            value = text_line("IMU offline");
        }
        break;
    }
    case Screen::COMPASS_IMU: {
        title = text_line("Heading  LSM9DS1");
        if (state.motion.imu_ready && state.motion.mag_ready) {
            snprintf(buf,
                     sizeof(buf),
                     "%3d deg  Pk:%.1fg",
                     static_cast<int>(std::lround(state.motion.heading_deg)),
                     static_cast<double>(state.motion.peak_g));
            value = formatted_line(buf);
        } else if (state.motion.imu_ready) {
            snprintf(buf,
                     sizeof(buf),
                     "NoMag    Pk:%.1fg",
                     static_cast<double>(state.motion.peak_g));
            value = formatted_line(buf);
        } else {
            value = text_line("--");
        }
        break;
    }
    case Screen::BLACKBOX_FLASH: {
        const bool flash_ok = (state.health.hw_mask & smartbin::HW_SPI_FLASH) != 0U;
        title = text_line(flash_ok ? "BlackBox   FLASH" : "BlackBox  NO_MEM");
        snprintf(buf,
                 sizeof(buf),
                 "Ev:%lu CRC:%s",
                 static_cast<unsigned long>(state.motion.incident_count),
                 state.motion.flash_crc_ok ? "OK" : "FAIL!");
        value = formatted_line(buf);
        break;
    }
    case Screen::SYSTEM_HEALTH: {
        snprintf(buf,
                 sizeof(buf),
                 "HLTH %s WDG:%u",
                 stm32f407::reset_cause_name(state.health.reset_cause),
                 state.health.iwdg_active ? 1U : 0U);
        title = formatted_line(buf);
        const unsigned long up = static_cast<unsigned long>(state.health.uptime_s);
        if (up < 1000UL) {
            snprintf(buf,
                     sizeof(buf),
                     "H:%2luK S:%3lu %3lus",
                     static_cast<unsigned long>(state.health.heap_free_bytes / 1024U),
                     static_cast<unsigned long>(state.health.min_stack_words),
                     up);
        } else if (up < 60000UL) {
            snprintf(buf,
                     sizeof(buf),
                     "H:%2luK S:%3lu %3lum",
                     static_cast<unsigned long>(state.health.heap_free_bytes / 1024U),
                     static_cast<unsigned long>(state.health.min_stack_words),
                     up / 60UL);
        } else {
            snprintf(buf,
                     sizeof(buf),
                     "H:%2luK S:%3lu %3luh",
                     static_cast<unsigned long>(state.health.heap_free_bytes / 1024U),
                     static_cast<unsigned long>(state.health.min_stack_words),
                     up / 3600UL);
        }
        value = formatted_line(buf);
        break;
    }
    }

    display_.write(0U, 0U, {title.data(), title.size()});
    display_.write(1U, 0U, {value.data(), value.size()});
}

} // namespace ui
