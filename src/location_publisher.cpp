//This file is just to simulate a GPS location for the bin. For a real GPS location, a GPS module would be needed and the code would need to be modified to read from it.
#include "location_publisher.hpp"

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

namespace {

constexpr configSTACK_DEPTH_TYPE publisher_stack_depth = 384U;
constexpr UBaseType_t publisher_task_priority = tskIDLE_PRIORITY + 1U;
constexpr TickType_t retry_period = pdMS_TO_TICKS(1000U);
constexpr TickType_t refresh_period = pdMS_TO_TICKS(10000U);

constexpr const char* location_topic = "smartcity/objects/bin-001/location";
// Simulated GPS location (actual OSM waste bin at Chalmers) matching the Smart City spec.
constexpr const char* location_payload =
    R"({"id":"bin-001","type":"waste_bin","name":"Chalmers Trash Can","latitude":57.68947,"longitude":11.97393})";

} // namespace

namespace network {

LocationPublisher::LocationPublisher(MqttClient& client)
    : client_(client)
{
}

bool LocationPublisher::start()
{
    return xTaskCreate(task_entry,
                       "location",
                       publisher_stack_depth,
                       this,
                       publisher_task_priority,
                       nullptr) == pdPASS;
}

void LocationPublisher::task_entry(void* context)
{
    static_cast<LocationPublisher*>(context)->run();
}

void LocationPublisher::run()
{
    for (;;) {
        const bool sent = client_.publish(location_topic, location_payload);
        vTaskDelay(sent ? refresh_period : retry_period);
    }
}

} // namespace network
