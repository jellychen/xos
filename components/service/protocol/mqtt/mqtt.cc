/**
 * @file mqtt.cc
 * @brief Implements the MQTT 3.1.1 clean-session packet exchange.
 */

#include "mqtt.h"

#include "../../../../common/strings/utf8.h"

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Maximum unfragmented MQTT packet.
 */
constexpr std::size_t kPacketLimit = 1024 * 1024;

/**
 * @brief Per-session limits on subscription count and stored filter bytes.
 */
constexpr std::size_t kFilterCountLimit = 128;
constexpr std::size_t kFilterBytesLimit = 64 * 1024;

/**
 * @brief Read an MQTT two-byte length or packet identifier.
 * @param bytes In/out bytes positioned at the field.
 * @param value Host-order unsigned number.
 * @return True when two bytes were consumed.
 */
bool Read16(std::string_view& bytes, unsigned& value) {
    if (bytes.size() < 2) {
        return false;
    }
    value = (static_cast<unsigned char>(bytes[0]) << 8U) | static_cast<unsigned char>(bytes[1]);
    bytes.remove_prefix(2);
    return true;
}

/**
 * @brief Read a two-byte-length-prefixed MQTT string.
 * @param bytes In/out packet body.
 * @param value Borrowed value in this packet.
 * @param utf8 Validate UTF-8 and reject NUL for text fields.
 * @return True on success.
 */
bool ReadValue(std::string_view& bytes, std::string_view& value, bool utf8 = true) {
    unsigned size = 0;
    if (!Read16(bytes, size) || size > bytes.size()) {
        return false;
    }
    value = bytes.substr(0, size);
    bytes.remove_prefix(size);
    return !utf8 || (value.find('\0') == value.npos && Common::IsValidUtf8(value));
}

/**
 * @brief Append a two-byte big-endian field.
 * @param output Destination packet.
 * @param value Low 16 bits to serialize.
 */
void Put16(std::string& output, unsigned value) {
    output.push_back(static_cast<char>(value >> 8U));
    output.push_back(static_cast<char>(value & 255U));
}

/**
 * @brief Frame an MQTT packet using the canonical remaining-length field.
 * @param type Header byte containing the packet type and flags.
 * @param bytes Complete packet body.
 * @return Complete owned packet.
 */
std::string Frame(unsigned type, std::string_view bytes) {
    std::string output(1, static_cast<char>(type));
    auto        remaining = bytes.size();
    do {
        const auto digit = remaining % 128;
        remaining /= 128;
        output.push_back(static_cast<char>(digit | (remaining != 0 ? 128U : 0U)));
    } while (remaining != 0);
    output.append(bytes);
    return output;
}

/**
 * @brief Check placement of subscription wildcards.
 * @param filter Candidate MQTT topic filter.
 * @return True for a nonempty filter using valid full-level wildcards.
 */
bool IsFilter(std::string_view filter) {
    if (filter.empty()) {
        return false;
    }
    for (std::size_t index = 0; index < filter.size(); ++index) {
        if (filter[index] == '+' || filter[index] == '#') {
            if ((index > 0 && filter[index - 1] != '/') ||
                (index + 1 < filter.size() && filter[index + 1] != '/') ||
                (filter[index] == '#' && index + 1 != filter.size())) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Validate CONNECT and create an anonymous or authenticated clean session.
 * @param state Session to initialize.
 * @param bytes CONNECT packet body.
 * @param output Destination for CONNACK.
 * @param auth Optional username/password callback.
 * @return True when CONNECT succeeded.
 */
bool Connect(
    MqttState&                          state,
    std::string_view                    bytes,
    std::string&                        output,
    const EventLoop::MqttAuthenticator& auth) {
    std::string_view protocol;
    if (!ReadValue(bytes, protocol) || bytes.size() < 4 || protocol != "MQTT") {
        return false;
    }
    const auto version = static_cast<unsigned char>(bytes[0]);
    const auto flags   = static_cast<unsigned char>(bytes[1]);
    bytes.remove_prefix(4);
    unsigned         code = 0;
    std::string_view id;
    std::string_view user;
    std::string_view password;
    if (version != 4) {
        code = 1;
    } else if (
        (flags & 0x3fU) != 2U || ((flags & 64U) != 0 && (flags & 128U) == 0) ||
        !ReadValue(bytes, id) || id.size() > 128) {
        code = 2;
    } else if (
        ((flags & 128U) != 0 && !ReadValue(bytes, user)) ||
        ((flags & 64U) != 0 && !ReadValue(bytes, password, false)) || !bytes.empty()) {
        return false;
    } else if (auth && !auth(user, password)) {
        code = 4;
    } else {
        state.connected_ = true;
        state.client_id_ = id;
    }
    const char reply[]{0, static_cast<char>(code)};
    output.append(Frame(0x20, std::string_view(reply, sizeof(reply))));
    return code == 0;
}

/**
 * @brief Add a valid subscription if it fits the session's remaining budget.
 * @param state Session that will retain the filter.
 * @param filter Borrowed filter text.
 * @return True when the filter is already present or has been added.
 */
bool Subscribe(MqttState& state, std::string_view filter) {
    if (!IsFilter(filter)) {
        return false;
    }
    auto key = std::string(filter);
    if (state.filters_.contains(key)) {
        return true;
    }
    if (state.filters_.size() >= kFilterCountLimit ||
        filter.size() > kFilterBytesLimit - state.filter_bytes_) {
        return false;
    }
    state.filters_.insert(std::move(key));
    state.filter_bytes_ += filter.size();
    return true;
}

/**
 * @brief Apply one SUBSCRIBE or UNSUBSCRIBE packet and acknowledge its identifier.
 * @param state Session with the current subscription set.
 * @param bytes Incoming packet body.
 * @param output Packets to send to this session.
 * @param subscribe True for SUBSCRIBE, false for UNSUBSCRIBE.
 * @return True for a valid packet with at least one filter.
 */
bool Subscription(MqttState& state, std::string_view bytes, std::string& output, bool subscribe) {
    unsigned id = 0;
    if (!Read16(bytes, id) || id == 0 || bytes.empty()) {
        return false;
    }
    std::string reply;
    Put16(reply, id);
    while (!bytes.empty()) {
        std::string_view filter;
        if (!ReadValue(bytes, filter)) {
            return false;
        }
        if (subscribe) {
            if (bytes.empty() || static_cast<unsigned char>(bytes.front()) > 2U) {
                return false;
            }
            bytes.remove_prefix(1);
            reply.push_back(Subscribe(state, filter) ? '\0' : static_cast<char>(0x80U));
        } else {
            if (!IsFilter(filter)) {
                return false;
            }
            if (state.filters_.erase(std::string(filter)) != 0) {
                state.filter_bytes_ -= filter.size();
            }
        }
    }
    output.append(Frame(subscribe ? 0x90 : 0xb0, reply));
    return true;
}

}  // namespace

/**
 * @brief Match one complete topic against a subscription filter.
 * @param filter Validated topic filter.
 * @param topic Nonempty topic name.
 * @return True when every topic level is matched.
 */
bool MatchesMqtt(std::string_view filter, std::string_view topic) {
    if (topic.starts_with('$') && (filter.starts_with('#') || filter.starts_with('+'))) {
        return false;
    }
    while (true) {
        const auto nextFilter = filter.find('/');
        const auto nextTopic  = topic.find('/');
        const auto level      = filter.substr(0, nextFilter);
        if (level == "#") {
            return true;
        }
        if (level != "+" && level != topic.substr(0, nextTopic)) {
            return false;
        }
        if (nextFilter == filter.npos || nextTopic == topic.npos) {
            return (nextFilter == filter.npos && nextTopic == topic.npos) ||
                   (nextTopic == topic.npos && filter.substr(nextFilter + 1) == "#");
        }
        filter.remove_prefix(nextFilter + 1);
        topic.remove_prefix(nextTopic + 1);
    }
}

/**
 * @brief Encode a delivery at the broker's supported outbound QoS.
 * @param topic Valid MQTT topic name.
 * @param payload Message bytes.
 * @return Complete packet.
 */
std::string EncodeMqtt(std::string_view topic, std::string_view payload) {
    std::string body;
    Put16(body, static_cast<unsigned>(topic.size()));
    body.append(topic).append(payload);
    return Frame(0x30, body);
}

/**
 * @brief Consume MQTT packets through the last fully received frame.
 * @param state MQTT session to update.
 * @param input Unconsumed stream bytes.
 * @param output Outgoing responses for this client.
 * @param auth Optional authentication policy.
 * @param publish Broker fan-out callback.
 * @return True on orderly disconnect or invalid or unsupported input.
 */
bool ProcessMqtt(
    MqttState&                                                     state,
    std::string&                                                   input,
    std::string&                                                   output,
    const EventLoop::MqttAuthenticator&                            auth,
    const std::function<void(std::string_view, std::string_view)>& publish) {
    std::size_t offset = 0;
    while (input.size() - offset >= 2) {
        const auto    packet = std::string_view(input).substr(offset);
        const auto    type   = static_cast<unsigned char>(packet[0]);
        std::size_t   index  = 1;
        std::size_t   length = 0;
        unsigned char byte   = 128;
        for (; index < packet.size() && index <= 4 && (byte & 128U) != 0; ++index) {
            byte = static_cast<unsigned char>(packet[index]);
            length |= static_cast<std::size_t>(byte & 127U) << ((index - 1) * 7U);
        }
        if (length > kPacketLimit || (index > 4 && (byte & 128U) != 0) ||
            (index > 2 && byte == 0) || output.size() > kPacketLimit) {
            return true;
        }
        if ((byte & 128U) || packet.size() - index < length) {
            break;
        }
        auto bytes = packet.substr(index, length);
        offset += index + length;
        if (!state.connected_) {
            if (type != 0x10 || !Connect(state, bytes, output, auth)) {
                return true;
            }
        } else if ((type & 0xf0U) == 0x30U) {
            std::string_view topic;
            unsigned         id  = 0;
            const auto       qos = (type >> 1U) & 3U;
            if (qos > 1 || (type & 1U) != 0 || (qos == 0 && (type & 8U) != 0) ||
                !ReadValue(bytes, topic) || topic.empty() ||
                topic.find_first_of("+#") != topic.npos ||
                (qos == 1 && (!Read16(bytes, id) || id == 0))) {
                return true;
            }
            if (qos == 1) {
                std::string reply;
                Put16(reply, id);
                output.append(Frame(0x40, reply));
            }
            publish(topic, bytes);
        } else if (type == 0x82 || type == 0xa2) {
            if (!Subscription(state, bytes, output, type == 0x82)) {
                return true;
            }
        } else if (type == 0xc0 && bytes.empty()) {
            output.append(Frame(0xd0, {}));
        } else {
            // DISCONNECT and unsupported client packet types end this clean session.
            return true;
        }
    }
    input.erase(0, offset);
    return false;
}

}  // namespace XOS::Service::Detail
