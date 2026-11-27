#pragma once

#include <array>
#include <cstdint>

#include "mqtt_client.hpp"
#include "stm32f407/device_id.hpp"
#include "stm32f407/fill_sensor.hpp"

extern "C" {
#include "FreeRTOS.h"
#include "queue.h"
}

namespace network {

// Publishes each reported bin fill level (0..100 %) to SBC/<Device ID>/fill_level,
// retrying while the broker is unreachable until a newer value replaces it.
class FillLevelPublisher final : public stm32f407::IFillLevelListener {
public:
    FillLevelPublisher(MqttClient& client, const stm32f407::DeviceId& device_id);

    FillLevelPublisher(const FillLevelPublisher&) = delete;
    FillLevelPublisher& operator=(const FillLevelPublisher&) = delete;
    FillLevelPublisher(FillLevelPublisher&&) = delete;
    FillLevelPublisher& operator=(FillLevelPublisher&&) = delete;

    bool start();
    void on_fill_level_changed(std::uint8_t fill_percent) override;

private:
    static void task_entry(void* context);

    void run();

    MqttClient& client_;
    // "SBC/" (4) + Device ID (24) + "/fill_level" (11) + NUL (1) = 40.
    std::array<char, 40> topic_{};
    QueueHandle_t changes_ = nullptr;
};

} // namespace network
