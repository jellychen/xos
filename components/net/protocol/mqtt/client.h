/**
 * @file client.h
 * @brief MQTT QoS 0 publication and bounded single-message subscriptions.
 */

#ifndef NXR_NET_PROTOCOL_MQTT_CLIENT_H
#define NXR_NET_PROTOCOL_MQTT_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "message.h"
#include "core/transfer-options.h"

#include <future>
#include <memory>
#include <string_view>

namespace Net {

/**
 * @brief Publishes or reads MQTT 3.1.1 messages through libcurl.
 */
class MqttClient final {
public:

    /**
     * @brief Configure MQTT credentials and transfer limits.
     * @param options Timeout, size limit and MQTT TLS settings.
     */
    explicit MqttClient(TransferOptions options = {});

    /**
     * @brief Publish one QoS 0 message.
     * @param url Absolute MQTT or MQTTS URL with the encoded publication topic in its path.
     * @param payload Binary data borrowed until return.
     * @param stop Optional cancellation token.
     */
    void Publish(std::string_view url, std::string_view payload, Net::StopToken stop = {}) const;

    /**
     * @brief Publish one message asynchronously.
     * @param url Absolute URL copied into the operation.
     * @param payload Binary data copied into the operation.
     * @param stop Optional cancellation token.
     * @return Future for completion of the QoS 0 write.
     */
    [[nodiscard]] std::future<void>
    PublishAsync(std::string_view url, std::string_view payload, Net::StopToken stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param url Absolute URL copied into the operation.
     * @param payload Binary data copied into the operation.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> PublishWithCallback(
        std::string_view url,
        std::string_view payload,
        AsyncCallback<void> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief Subscribe at QoS 0, receive one publication and close the transfer.
     * @param url Absolute URL with an encoded topic or filter in its path.
     * @param stop Optional cancellation token.
     * @return First complete publication received before the deadline.
     */
    [[nodiscard]] MqttMessage Receive(std::string_view url, Net::StopToken stop = {}) const;

    /**
     * @brief Receive one publication asynchronously.
     * @param url Absolute subscription URL copied into the operation.
     * @param stop Optional cancellation token.
     * @return Future for the first complete message.
     */
    [[nodiscard]] std::future<MqttMessage> ReceiveAsync(
        std::string_view url,
        Net::StopToken  stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param url Absolute subscription URL copied into the operation.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> ReceiveWithCallback(
        std::string_view url,
        AsyncCallback<MqttMessage> onComplete,
        Net::StopToken stop = {}) const;

private:

    /**
     * @brief Submit with the selected completion.
     * @param url Absolute URL copied into the operation.
     * @param payload Binary data copied into the operation.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartPublish(
        std::string_view url,
        std::string_view payload,
        Net::StopToken stop,
        Detail::Completion<void> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param url Absolute subscription URL copied into the operation.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartReceive(
        std::string_view url,
        Net::StopToken stop,
        Detail::Completion<MqttMessage> completion) const;


    /**
     * @brief Shares immutable settings with outstanding transfers.
     */
    std::shared_ptr<const TransferOptions> options_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_MQTT_CLIENT_H
