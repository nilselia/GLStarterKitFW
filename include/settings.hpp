#pragma once

#include <cstdint>

#include "ethernet.hpp"
#include "mqtt_client.hpp"

class Settings {
public:
    Settings() = delete;

    static constexpr network::EthernetConfig ethernet_config{
        {192U, 168U, 137U, 42U},
        {255U, 255U, 255U, 0U},
        {192U, 168U, 137U, 1U},
        {192U, 168U, 137U, 1U},
    };

    static constexpr network::MqttBroker mqtt_broker{"test.mosquitto.org", 1883U};

    // Whole percent and tenths of a degree Celsius (0.1 C), matching the LCD UI.
    static constexpr std::uint8_t humidity_reporting_threshold = 1U;
    static constexpr std::uint16_t temperature_reporting_threshold = 1U;

    // One step of each Screen's last shown digit: 0.1 C and 1 %.
    static constexpr std::uint16_t ui_temperature_threshold = 1U;
    static constexpr std::uint8_t ui_humidity_threshold = 1U;

    // Smart Waste Bin thresholds (PCA9685 PWM ch0/ch1/ch2 + LSM9DS1 + dual temp fire safety).
    static constexpr std::uint8_t bin_full_threshold_percent = 80U;
    static constexpr std::uint8_t fill_reporting_threshold = 1U;
    static constexpr std::uint8_t ui_fill_threshold = 1U;

    // Safety thresholds: fire/overheat (50.0 C), vandalism shock (2.2 g), tip-over (35 deg).
    static constexpr std::int16_t fire_alarm_tenths_c = 500;
    static constexpr std::int16_t fire_clear_tenths_c = 440;
    static constexpr float shock_threshold_g = 2.2F;
    static constexpr float tip_trigger_deg = 35.0F;
    static constexpr float tip_clear_deg = 20.0F;
};
