/**
 * @file mqtt-message.h
 * @brief An MQTT topic and its binary payload.
 */

#ifndef NXR_NET_PROTOCOL_MQTT_MQTT_MESSAGE_H
#define NXR_NET_PROTOCOL_MQTT_MQTT_MESSAGE_H

#include <string>

namespace Net {

/**
 * @brief Owns one received QoS 0 publication.
 */
struct MqttMessage {
    /**
     * @brief Topic supplied by the publishing client.
     */
    std::string topic_;

    /**
     * @brief Exact publication payload bytes.
     */
    std::string payload_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_MQTT_MQTT_MESSAGE_H
