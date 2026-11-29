#pragma once

#include "mqtt_client.hpp"

namespace network {

// Publishes the Smart City waste bin's simulated GPS identity and coordinates
// directly from the STM32F407 board to smartcity/objects/bin-001/location.
class LocationPublisher {
public:
    explicit LocationPublisher(MqttClient& client);

    LocationPublisher(const LocationPublisher&) = delete;
    LocationPublisher& operator=(const LocationPublisher&) = delete;
    LocationPublisher(LocationPublisher&&) = delete;
    LocationPublisher& operator=(LocationPublisher&&) = delete;

    bool start();

private:
    static void task_entry(void* context);

    void run();

    MqttClient& client_;
};

} // namespace network
