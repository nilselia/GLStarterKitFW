extern "C" {
#include "FreeRTOS.h"
}

#include <array>
#include <cstddef>
#include <cstring>

#include <printf/printf.h>

#include "stm32f407/analog_temp.hpp"
#include "stm32f407/board.hpp"
#include "stm32f407/console.hpp"
#include "stm32f407/device_id.hpp"
#include "stm32f407/dht11.hpp"
#include "stm32f407/eeprom_eui48.hpp"
#include "stm32f407/fill_sensor.hpp"
#include "stm32f407/hardware_safety.hpp"
#include "stm32f407/i2c1_bus.hpp"
#include "stm32f407/keyboard.hpp"
#include "stm32f407/lsm9ds1.hpp"
#include "stm32f407/spi_flash.hpp"
#include "stm32f407/wh1602.hpp"

#include "command_parser.hpp"
#include "ethernet.hpp"
#include "fill_level_publisher.hpp"
#include "health_monitor.hpp"
#include "humidity_publisher.hpp"
#include "leds_controller.hpp"
#include "location_publisher.hpp"
#include "motion_monitor.hpp"
#include "mqtt_client.hpp"
#include "mqtt_client_id.hpp"
#include "settings.hpp"
#include "smart_bin_telemetry.hpp"
#include "tcp_echo_server.hpp"
#include "temperature_publisher.hpp"
#include "ui.hpp"

namespace {

constexpr const char* bin_command_topic = "smartcity/objects/bin-001/command";
std::array<char, 64> device_command_topic{};

class BinCommandHandler final : public network::IMqttMessageListener {
public:
    BinCommandHandler(stm32f407::FillSensor& fill_sensor,
                      smartbin::MotionMonitor& motion_monitor,
                      smartbin::HealthMonitor& health_monitor,
                      smartbin::SmartBinTelemetry& telemetry)
        : fill_sensor_(fill_sensor)
        , motion_monitor_(motion_monitor)
        , health_monitor_(health_monitor)
        , telemetry_(telemetry)
    {
    }

    void on_mqtt_message(const char*,
                         std::size_t,
                         const char* payload,
                         std::size_t payload_length) override
    {
        const smartbin::ParsedCommand cmd = smartbin::parse_remote_command(payload, payload_length);
        switch (cmd.action) {
        case smartbin::RemoteAction::EMPTY_BIN:
            fill_sensor_.empty();
            printf("MQTT cmd: EMPTY_BIN\n");
            break;
        case smartbin::RemoteAction::LOCK_LID:
            fill_sensor_.set_lock_mode(stm32f407::LidLockMode::FORCE_LOCK);
            printf("MQTT cmd: LOCK_LID\n");
            break;
        case smartbin::RemoteAction::UNLOCK_LID:
            fill_sensor_.set_lock_mode(stm32f407::LidLockMode::FORCE_UNLOCK);
            printf("MQTT cmd: UNLOCK_LID\n");
            break;
        case smartbin::RemoteAction::AUTO_LID:
            fill_sensor_.set_lock_mode(stm32f407::LidLockMode::AUTO);
            printf("MQTT cmd: AUTO_LID\n");
            break;
        case smartbin::RemoteAction::SET_THRESHOLD:
            fill_sensor_.set_full_threshold(cmd.value);
            printf("MQTT cmd: SET_THRESHOLD=%u\n", static_cast<unsigned>(cmd.value));
            break;
        case smartbin::RemoteAction::READ_INCIDENT:
            telemetry_.request_incident_upload();
            printf("MQTT cmd: READ_INCIDENT\n");
            break;
        case smartbin::RemoteAction::CALIBRATE_IMU:
            motion_monitor_.request_calibrate();
            printf("MQTT cmd: CALIBRATE_IMU\n");
            break;
        case smartbin::RemoteAction::TAMPER_TEST:
            motion_monitor_.request_tamper_test();
            printf("MQTT cmd: TAMPER_TEST\n");
            break;
        case smartbin::RemoteAction::CLEAR_ALERTS:
            motion_monitor_.request_clear_alerts();
            health_monitor_.clear_fire_alarm();
            printf("MQTT cmd: CLEAR_ALERTS\n");
            break;
        case smartbin::RemoteAction::NONE:
        default:
            break;
        }
    }

private:
    stm32f407::FillSensor& fill_sensor_;
    smartbin::MotionMonitor& motion_monitor_;
    smartbin::HealthMonitor& health_monitor_;
    smartbin::SmartBinTelemetry& telemetry_;
};

// Capture reset cause early before RCC flags are touched.
const stm32f407::ResetCause boot_reset_cause = stm32f407::capture_reset_cause();

stm32f407::I2c1Bus i2c1_bus;
stm32f407::Lsm9ds1 imu_sensor{i2c1_bus};
stm32f407::EepromEui48 eeprom_eui48{i2c1_bus};
stm32f407::SpiFlash spi_flash;
stm32f407::AnalogTempSensor analog_temp_sensor;

network::Ethernet ethernet{Settings::ethernet_config};
network::TcpEchoServer echo_server;
stm32f407::Keyboard keyboard;

const stm32f407::DeviceId device_id = stm32f407::read_device_id();
const MqttClientId mqtt_client_id = make_mqtt_client_id(device_id);
network::MqttClient mqtt_client{Settings::mqtt_broker, mqtt_client_id.data()};
network::TemperaturePublisher temperature_publisher{mqtt_client, device_id};
network::HumidityPublisher humidity_publisher{mqtt_client, device_id};
network::FillLevelPublisher fill_level_publisher{mqtt_client, device_id};
network::LocationPublisher location_publisher{mqtt_client};
LedsController leds_controller{mqtt_client, device_id};

stm32f407::Dht11 climate_sensor;
stm32f407::FillSensor fill_sensor{i2c1_bus, Settings::bin_full_threshold_percent};
smartbin::HealthMonitor health_monitor{analog_temp_sensor, fill_sensor, boot_reset_cause};
smartbin::MotionMonitor motion_monitor{imu_sensor, spi_flash, health_monitor};
smartbin::SmartBinTelemetry smart_telemetry{
    mqtt_client, device_id, fill_sensor, motion_monitor, health_monitor, spi_flash, eeprom_eui48};
BinCommandHandler bin_command_handler{fill_sensor, motion_monitor, health_monitor, smart_telemetry};

stm32f407::Wh1602 display;
ui::Ui user_interface{display, Settings::ethernet_config.ip};

} // namespace

int main()
{
    if (!stm32f407::initialize_system_clock()) {
        stm32f407::halt();
    }

    stm32f407::initialize_board();

    if (!stm32f407::start_console()) {
        stm32f407::halt();
    }

    printf("SmartCity Waste Bin Pro | Device=%s | Reset=%s\n",
           device_id.data(),
           stm32f407::reset_cause_name(boot_reset_cause));

    // Bring up shared onboard hardware buses (graceful degradation if any peripheral is absent).
    const bool i2c_ok = i2c1_bus.init();
    const bool imu_ok = i2c_ok && imu_sensor.init();
    const bool eeprom_ok = i2c_ok && eeprom_eui48.read();
    const bool flash_ok = spi_flash.init();
    const bool adc_ok = analog_temp_sensor.init();

    health_monitor.set_hw_mask_bit(smartbin::HW_I2C1, i2c_ok);
    health_monitor.set_hw_mask_bit(smartbin::HW_LSM9DS1_AG, imu_ok);
    health_monitor.set_hw_mask_bit(smartbin::HW_LSM9DS1_MAG, imu_sensor.is_mag_ready());
    health_monitor.set_hw_mask_bit(smartbin::HW_SPI_FLASH, flash_ok);
    health_monitor.set_hw_mask_bit(smartbin::HW_EEPROM, eeprom_ok);
    health_monitor.set_hw_mask_bit(smartbin::HW_ANALOG_TEMP, adc_ok);

    printf("HW probe: I2C1=%d IMU=%d MAG=%d FLASH=%d EEPROM=%d(%s) LM335=%d\n",
           i2c_ok,
           imu_ok,
           imu_sensor.is_mag_ready(),
           flash_ok,
           eeprom_ok,
           eeprom_eui48.formatted(),
           adc_ok);

    // Restore persistent bin config (Sector 0) and Black-Box incident log (Sectors 1..8).
    float pitch_zero = 0.0F;
    float roll_zero = 0.0F;
    bool imu_calibrated = false;
    (void)smart_telemetry.restore_from_flash(pitch_zero, roll_zero, imu_calibrated);
    motion_monitor.load_from_flash(pitch_zero, roll_zero, imu_calibrated);

    snprintf(device_command_topic.data(),
             device_command_topic.size(),
             "SBC/%s/command",
             device_id.data());

    // The UI's task must exist before any of its sources can report to it.
    if (!user_interface.start() || !keyboard.add_listener(user_interface)) {
        stm32f407::halt();
    }

    if (!leds_controller.start() || !keyboard.add_listener(leds_controller) ||
        !keyboard.add_listener(fill_sensor)) {
        stm32f407::halt();
    }
    keyboard.start();

    if (!ethernet.start() || !echo_server.start() || !ethernet.add_link_state_client(echo_server) ||
        !ethernet.add_link_state_client(user_interface)) {
        stm32f407::halt();
    }

    if (!mqtt_client.add_broker_connection_listener(user_interface) ||
        !mqtt_client.subscribe(bin_command_topic, bin_command_handler) ||
        !mqtt_client.subscribe(device_command_topic.data(), bin_command_handler) ||
        !mqtt_client.start() || !ethernet.add_link_state_client(mqtt_client) ||
        !temperature_publisher.start() || !humidity_publisher.start() ||
        !fill_level_publisher.start() || !location_publisher.start()) {
        stm32f407::halt();
    }

    if (!climate_sensor.add_humidity_listener(humidity_publisher,
                                              Settings::humidity_reporting_threshold) ||
        !climate_sensor.add_temperature_listener(temperature_publisher,
                                                 Settings::temperature_reporting_threshold) ||
        !climate_sensor.add_humidity_listener(user_interface, Settings::ui_humidity_threshold) ||
        !climate_sensor.add_temperature_listener(user_interface,
                                                 Settings::ui_temperature_threshold) ||
        !climate_sensor.add_temperature_listener(health_monitor, 1U)) {
        stm32f407::halt();
    }

    if (!fill_sensor.add_fill_level_listener(fill_level_publisher,
                                             Settings::fill_reporting_threshold) ||
        !fill_sensor.add_fill_level_listener(user_interface, Settings::ui_fill_threshold) ||
        !fill_sensor.add_state_listener(user_interface) ||
        !fill_sensor.add_state_listener(smart_telemetry) || !fill_sensor.start()) {
        stm32f407::halt();
    }

    health_monitor.set_motion_monitor(&motion_monitor);
    health_monitor.set_listener(&user_interface);
    motion_monitor.set_listener(&user_interface);

    if (!health_monitor.start() || !motion_monitor.start() || !smart_telemetry.start()) {
        stm32f407::halt();
    }

    health_monitor.register_stack_task(user_interface.task_handle());
    health_monitor.register_stack_task(fill_sensor.task_handle());
    health_monitor.register_stack_task(motion_monitor.task_handle());
    health_monitor.register_stack_task(smart_telemetry.task_handle());

    climate_sensor.start();

    printf("Starting FreeRTOS scheduler (IWDG supervised)\n");

    vTaskStartScheduler();
    stm32f407::halt();
}
