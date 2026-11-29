#include "fill_level_publisher.hpp"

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

// Formats whole percent as a bare number such as 85.
std::array<char, 24> make_payload(std::uint8_t fill_percent)
{
    std::array<char, 24> payload{};
    std::to_chars(payload.begin(), payload.end(), fill_percent);
    return payload;
}

} // namespace

namespace network {

FillLevelPublisher::FillLevelPublisher(MqttClient& client, const stm32f407::DeviceId& device_id)
    : client_(client)
{
    std::size_t length = 0U;
    for (const char* part : {"SBC/", device_id.data(), "/fill_level"}) {
        const std::size_t part_length = std::strlen(part);
        std::memcpy(topic_.data() + length, part, part_length);
        length += part_length;
    }
}

bool FillLevelPublisher::start()
{
    changes_ = xQueueCreate(1U, sizeof(std::uint8_t));
    if (changes_ == nullptr) {
        return false;
    }

    return xTaskCreate(task_entry,
                       "fill_level",
                       publisher_stack_depth,
                       this,
                       publisher_task_priority,
                       nullptr) == pdPASS;
}

void FillLevelPublisher::on_fill_level_changed(std::uint8_t fill_percent)
{
    (void)xQueueOverwrite(changes_, &fill_percent);
}

void FillLevelPublisher::task_entry(void* context)
{
    static_cast<FillLevelPublisher*>(context)->run();
}

void FillLevelPublisher::run()
{
    std::uint8_t fill_percent = 0U;
    bool has_value = false;
    bool pending = false;
    for (;;) {
        const TickType_t wait_ticks =
            !has_value ? portMAX_DELAY : (pending ? retry_period : heartbeat_period);
        if (xQueueReceive(changes_, &fill_percent, wait_ticks) == pdPASS) {
            has_value = true;
        }
        if (has_value) {
            pending = !client_.publish(topic_.data(), make_payload(fill_percent).data());
        }
    }
}

} // namespace network
