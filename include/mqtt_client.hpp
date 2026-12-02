#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "ethernet.hpp"
#include "mqtt_transport.hpp"

extern "C" {
#include "core_mqtt_agent.h"
#include "event_groups.h"
}

namespace network {

struct MqttBroker {
    const char* host;
    std::uint16_t port;
};

class IBrokerConnectionListener {
public:
    virtual void on_broker_connection_changed(bool connected) = 0;

protected:
    ~IBrokerConnectionListener() = default;
};

class IMqttMessageListener {
public:
    virtual void on_mqtt_message(const char* topic,
                                 std::size_t topic_length,
                                 const char* payload,
                                 std::size_t payload_length) = 0;

protected:
    ~IMqttMessageListener() = default;
};

// Owns the broker connection and runs the coreMQTT agent task that serves it.
class MqttClient final : public ILinkStateClient {
public:
    MqttClient(MqttBroker broker, const char* client_id);

    MqttClient(const MqttClient&) = delete;
    MqttClient& operator=(const MqttClient&) = delete;
    MqttClient(MqttClient&&) = delete;
    MqttClient& operator=(MqttClient&&) = delete;

    // Listeners must be added before start() and run in the agent task.
    // Returns false when two are already added.
    bool add_broker_connection_listener(IBrokerConnectionListener& listener);
    // Subscriptions must be added before start(); topic string must remain valid.
    // Callbacks run in the agent task and must not block.
    bool subscribe(const char* topic, IMqttMessageListener& listener);
    bool start();
    void on_link_state_changed(LinkState state) override;

    // Sends a QoS 0 message and blocks until the agent has handled it.
    // Fails without blocking while disconnected from the broker.
    bool publish(const char* topic, const char* payload);
    bool is_connected() const noexcept { return connected_.load(); }

private:
    static constexpr std::size_t max_listeners = 4U;
    static constexpr std::size_t max_subscriptions = 4U;

    struct Subscription {
        const char* topic;
        IMqttMessageListener* listener;
    };

    static void task_entry(void* context);
    static void incoming_publish_callback(MQTTAgentContext_t* agent,
                                          std::uint16_t packet_id,
                                          MQTTPublishInfo_t* publish_info);

    void run();
    bool connect_to_broker();
    void enqueue_subscriptions();
    void handle_incoming_publish(const MQTTPublishInfo_t& publish_info);
    void set_connected(bool connected);

    MqttBroker broker_;
    const char* client_id_;
    NetworkContext network_{};
    MQTTAgentContext_t agent_{};
    std::array<std::uint8_t, 1024> network_buffer_{};
    EventGroupHandle_t link_events_ = nullptr;
    std::atomic<bool> link_up_{false};
    std::atomic<bool> connected_{false};
    std::array<IBrokerConnectionListener*, max_listeners> listeners_{};
    std::size_t listener_count_ = 0U;
    std::array<Subscription, max_subscriptions> subscriptions_{};
    std::array<MQTTSubscribeInfo_t, max_subscriptions> subscribe_infos_{};
    MQTTAgentSubscribeArgs_t subscribe_args_{};
    std::size_t subscription_count_ = 0U;
    bool started_ = false;
};

} // namespace network
