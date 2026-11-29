#include "temperature_publisher.hpp"

#include <charconv>
#include <cstddef>
#include <cstring>
#include <initializer_list>

extern "C" {
#include "task.h"
}

namespace {

constexpr configSTACK_DEPTH_TYPE publisher_stack_depth = 512U;
constexpr UBaseType_t publisher_task_priority = tskIDLE_PRIORITY + 1U;
constexpr TickType_t retry_period = pdMS_TO_TICKS(1000U);
constexpr TickType_t heartbeat_period = pdMS_TO_TICKS(10000U);

// Formats tenths of a degree Celsius as a bare number such as -12.3.
std::array<char, 32> make_payload(std::int16_t temperature)
{
    std::array<char, 32> payload{};
    char* end = payload.begin();
    int magnitude = temperature;
    if (magnitude < 0) {
        *end++ = '-';
        magnitude = -magnitude;
    }
    end = std::to_chars(end, payload.end(), magnitude / 10).ptr;
    *end++ = '.';
    *end = static_cast<char>('0' + magnitude % 10);
    return payload;
}

} // namespace

namespace network {

TemperaturePublisher::TemperaturePublisher(MqttClient& client,
                                           const stm32f407::DeviceId& device_id)
    : client_(client)
{
    std::size_t length = 0U;
    for (const char* part : {"SBC/", device_id.data(), "/temperature"}) {
        const std::size_t part_length = std::strlen(part);
        std::memcpy(topic_.data() + length, part, part_length);
        length += part_length;
    }
}

bool TemperaturePublisher::start()
{
    changes_ = xQueueCreate(1U, sizeof(std::int16_t));
    if (changes_ == nullptr) {
        return false;
    }

    return xTaskCreate(task_entry,
                       "temperature",
                       publisher_stack_depth,
                       this,
                       publisher_task_priority,
                       nullptr) == pdPASS;
}

void TemperaturePublisher::on_temperature_changed(std::int16_t temperature)
{
    (void)xQueueOverwrite(changes_, &temperature);
}

void TemperaturePublisher::task_entry(void* context)
{
    static_cast<TemperaturePublisher*>(context)->run();
}

void TemperaturePublisher::run()
{
    std::int16_t temperature = 0;
    bool has_value = false;
    bool pending = false;
    for (;;) {
        const TickType_t wait_ticks =
            !has_value ? portMAX_DELAY : (pending ? retry_period : heartbeat_period);
        if (xQueueReceive(changes_, &temperature, wait_ticks) == pdPASS) {
            has_value = true;
        }
        if (has_value) {
            pending = !client_.publish(topic_.data(), make_payload(temperature).data());
        }
    }
}

} // namespace network
