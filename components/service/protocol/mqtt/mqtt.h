/**
 * @file mqtt.h
 * @brief Declares state and packet helpers for an MQTT 3.1.1 listener.
 */

#ifndef XOS_SERVICE_MQTT_H
#define XOS_SERVICE_MQTT_H

#include "../../service.h"

#include <unordered_set>

namespace XOS::Service::Detail {

/**
 * @brief Tracks one MQTT connection and its clean-session subscriptions.
 */
struct MqttState {
    /**
     * @brief Subscribed topic filters.
     */
    std::unordered_set<std::string> filters_;
    /**
     * @brief Combined size of retained filter text.
     */
    std::size_t filter_bytes_ = 0;
    /**
     * @brief Client identifier from CONNECT.
     */
    std::string client_id_;
    /**
     * @brief CONNECT completed successfully.
     */
    bool connected_ = false;
};

/**
 * @brief Parse complete MQTT packets and apply their session state changes.
 * @param state Receiving session.
 * @param input Unconsumed stream data.
 * @param output Responses queued for this client.
 * @param auth Optional authentication callback.
 * @param publish Callback to deliver a publication to matching sessions.
 * @return True if the connection should close.
 */
bool ProcessMqtt(
    MqttState&                                                     state,
    std::string&                                                   input,
    std::string&                                                   output,
    const EventLoop::MqttAuthenticator&                            auth,
    const std::function<void(std::string_view, std::string_view)>& publish);

/**
 * @brief Test an MQTT topic against an exact or wildcard subscription.
 * @param filter Validated MQTT topic filter.
 * @param topic Valid MQTT topic name.
 * @return True on a full topic match.
 */
bool MatchesMqtt(std::string_view filter, std::string_view topic);

/**
 * @brief Make a server-to-client QoS 0 PUBLISH packet.
 * @param topic Topic name.
 * @param payload Uninterpreted application bytes.
 * @return Complete MQTT packet.
 */
std::string EncodeMqtt(std::string_view topic, std::string_view payload);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_MQTT_H
