/**
 * @file client.cc
 * @brief Uses libcurl for MQTT writes and bounded first-publication reads.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-transfer.h"
#include "core/io-payload.h"
#include "core/io-task.h"
#include "core/io-wait.h"
#include "common/strings/utf8.h"

namespace Net {
namespace {

bool IsTopicString(std::string_view topic) {
    return !topic.empty() && topic.size() <= 65535 && topic.find('\0') == std::string_view::npos &&
           XOS::Common::IsValidUtf8(topic);
}

bool IsTopicName(std::string_view topic) {
    return IsTopicString(topic) && topic.find_first_of("+#") == std::string_view::npos;
}

bool IsTopicFilter(std::string_view filter) {
    if (!IsTopicString(filter)) {
        return false;
    }
    for (;;) {
        const auto end   = filter.find('/');
        const auto level = filter.substr(0, end);
        if (level.find_first_of("+#") != std::string_view::npos && level != "+" &&
            !(level == "#" && end == std::string_view::npos)) {
            return false;
        }
        if (end == std::string_view::npos) {
            return true;
        }
        filter.remove_prefix(end + 1);
    }
}

/**
 * @brief Match a valid publish topic against an MQTT 3.1.1 subscription filter.
 */
bool MatchesFilter(std::string_view filter, std::string_view topic) {
    if (topic.starts_with('$') && (filter.starts_with('#') || filter.starts_with('+'))) {
        return false;
    }
    for (;;) {
        const auto filterEnd = filter.find('/');
        const auto topicEnd  = topic.find('/');
        const auto level     = filter.substr(0, filterEnd);
        if (level == "#") {
            return true;
        }
        if (level != "+" && level != topic.substr(0, topicEnd)) {
            return false;
        }
        if (filterEnd == std::string_view::npos) {
            return topicEnd == std::string_view::npos;
        }
        filter.remove_prefix(filterEnd + 1);
        if (topicEnd == std::string_view::npos) {
            return filter == "#";
        }
        topic.remove_prefix(topicEnd + 1);
    }
}

/**
 * @brief Retains the first MQTT variable header and payload.
 */
struct Publication {
    std::size_t limit_;

    /**
     * @brief Easy handle used to obtain the current MQTT packet length.
     */
    CURL* handle_ = nullptr;

    /**
     * @brief Combined topic header and payload bytes collected by the callback.
     */
    std::string bytes_;

    /**
     * @brief Exception raised while allocating or validating the packet.
     */
    std::exception_ptr failure_;

    /**
     * @brief True once the write callback receives the final byte of this packet.
     */
    bool complete_ = false;

    /**
     * @brief Shared allowance for the buffered MQTT publication.
     */
    Detail::PayloadReservation reservation_{Detail::IoPayloadBudget()};
};

/**
 * @brief Prepare an MQTT or MQTTS transfer and enforce the TLS policy.
 * @param options Transfer options.
 * @param url Absolute broker URL with a topic path.
 * @param stop Optional cancellation token.
 * @param error Error buffer that outlives the handle.
 * @param filter Output for a decoded subscription filter. Null for a publication.
 * @return Configured libcurl easy handle.
 */
Detail::EasyHandle Connect(
    const TransferOptions& options,
    const std::string&     url,
    const Net::StopToken& stop,
    char*                  error,
    std::string*           filter = nullptr) {
    const bool secure   = url.starts_with("mqtts://");
    const auto boundary = url.find('/', secure ? 8 : 7);
    if ((!secure && !url.starts_with("mqtt://")) || (!secure && options.require_tls_) ||
        boundary == std::string::npos || boundary + 1 == url.size() ||
        url.find_first_of("?#") != std::string::npos || url.find('\0') != std::string::npos) {
        throw std::invalid_argument(
            "MQTT requires an absolute broker URL with an encoded topic and appropriate TLS");
    }
    const auto* protocol = secure ? "mqtts" : "mqtt";
    Detail::RequireProtocol(protocol);
    const std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
    if (!parsed) {
        throw std::bad_alloc();
    }
    if (curl_url_set(
            parsed.get(), CURLUPART_URL, url.c_str(), CURLU_PATH_AS_IS | CURLU_DISALLOW_USER) !=
        CURLUE_OK) {
        throw std::invalid_argument("Invalid MQTT broker URL");
    }
    char* decoded = nullptr;
    if (curl_url_get(parsed.get(), CURLUPART_PATH, &decoded, CURLU_URLDECODE) != CURLUE_OK) {
        throw std::invalid_argument("Invalid MQTT topic encoding");
    }
    const std::unique_ptr<char, decltype(&curl_free)> path(decoded, curl_free);
    const std::string_view name = std::string_view(path.get()).substr(1);
    if (filter ? !IsTopicFilter(name) : !IsTopicName(name)) {
        throw std::invalid_argument(filter ? "Invalid MQTT topic filter" : "Invalid MQTT topic");
    }
    if (filter) {
        *filter = name;
    }
    auto handle = Detail::ConfigureTransfer(options, url, protocol, stop, error);
    Detail::SetOption(handle.get(), CURLOPT_DISALLOW_USERNAME_IN_URL, 1L);
    Detail::SetOption(handle.get(), CURLOPT_PATH_AS_IS, 1L);
    return handle;
}

/**
 * @brief Assemble the first publication from libcurl's variable-header and payload bytes.
 * @param data Received bytes borrowed until return.
 * @param size Byte size of one element.
 * @param count Number of elements.
 * @param context Publication state for the current request.
 * @return Bytes accepted, or a write failure to stop after a whole publication.
 */
std::size_t
ReadPublication(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&      publication = *static_cast<Publication*>(context);
    const auto bytes       = size * count;
    try {
        curl_off_t length = 0;
        Detail::CheckCurl(
            curl_easy_getinfo(publication.handle_, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length));
        if (length < 2 || publication.bytes_.size() > static_cast<std::uintmax_t>(length) ||
            bytes > static_cast<std::uintmax_t>(length) - publication.bytes_.size()) {
            throw Error(ErrorKind::TRANSPORT, "Invalid MQTT publication length");
        }
        if (static_cast<std::uintmax_t>(length) > publication.limit_) {
            throw Error(ErrorKind::RESPONSE_TOO_LARGE, "MQTT publication exceeded the byte limit");
        }
        if (!publication.reservation_.TryAdd(bytes)) {
            throw Error(ErrorKind::BACKPRESSURE, "MQTT response payload budget reached");
        }
        publication.bytes_.append(data, bytes);
        publication.complete_ = publication.bytes_.size() == static_cast<std::uintmax_t>(length);
        return publication.complete_ ? CURL_WRITEFUNC_ERROR : bytes;
    } catch (...) {
        publication.failure_ = std::current_exception();
        return CURL_WRITEFUNC_ERROR;
    }
}

/**
 * @brief Subscribe on the reactor and return one MQTT message.
 * @param options Shared broker options.
 * @param url Broker URL with an encoded topic or filter.
 * @param stop Optional cancellation token.
 * @return Operation completing with one publication.
 */
Detail::IoTask<MqttMessage> ReceiveMessage(
    std::shared_ptr<const TransferOptions> options,
    std::string                            url,
    Net::StopToken                        stop) {
    char        error[CURL_ERROR_SIZE]{};
    Publication publication{.limit_ = options->max_bytes_};
    std::string filter;
    auto        handle  = Connect(*options, url, stop, error, &filter);
    publication.handle_ = handle.get();
    Detail::SetOption(handle.get(), CURLOPT_WRITEFUNCTION, &ReadPublication);
    Detail::SetOption(handle.get(), CURLOPT_WRITEDATA, &publication);
    const auto result = (co_await Detail::AwaitCurl(handle.get())).first;
    if (publication.failure_) {
        std::rethrow_exception(publication.failure_);
    }
    if (!publication.complete_) {
        Detail::CheckTransferResult(result, error, stop);
        throw Error(
            ErrorKind::TRANSPORT, "MQTT broker ended the subscription before a publication");
    }

    auto&      bytes       = publication.bytes_;
    const auto topicLength = static_cast<std::size_t>(
        (static_cast<unsigned char>(bytes[0]) << 8) | static_cast<unsigned char>(bytes[1]));
    if (topicLength == 0 || topicLength > bytes.size() - 2) {
        throw Error(ErrorKind::TRANSPORT, "Invalid MQTT topic header");
    }
    const auto name = std::string_view(bytes).substr(2, topicLength);
    if (!IsTopicName(name) || !MatchesFilter(filter, name)) {
        throw Error(ErrorKind::TRANSPORT, "MQTT publication did not match the subscription filter");
    }
    std::string topic(name);
    bytes.erase(0, topicLength + 2);
    co_return MqttMessage{std::move(topic), std::move(bytes)};
}

/**
 * @brief Write one MQTT publication on the network reactor.
 * @param options Shared broker options.
 * @param url Absolute broker URL with an encoded topic.
 * @param data Owned or borrowed binary payload.
 * @param stop Optional cancellation token.
 * @return Operation for publication completion.
 */
Detail::IoTask<void> PublishMessage(
    std::shared_ptr<const TransferOptions> options,
    std::string                            url,
    Detail::IoPayload                      data,
    Net::StopToken                        stop) {
    char       error[CURL_ERROR_SIZE]{};
    const auto payload = data.View();
    auto       handle  = Connect(*options, url, stop, error);
    Detail::SetOption(
        handle.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
    Detail::SetOption(handle.get(), CURLOPT_POSTFIELDS, payload.empty() ? "" : payload.data());
    const auto result = (co_await Detail::AwaitCurl(handle.get())).first;
    Detail::CheckTransferResult(result, error, stop);
    co_return std::monostate{};
}

}  // namespace

/**
 * @brief Validate and retain MQTT options.
 * @param options MQTT timeout, size limits and authentication.
 */
MqttClient::MqttClient(TransferOptions options) {
    Detail::ValidateTransferOptions(options);
    options.ca_file_ = Detail::ResolveTrustFile(std::move(options.ca_file_));
    options_ = std::make_shared<const TransferOptions>(std::move(options));
}

/**
 * @brief Publish a QoS 0 MQTT message.
 * @param url Absolute broker URL with an encoded topic.
 * @param payload Binary data to send.
 * @param stop Optional cancellation token.
 */
void MqttClient::Publish(std::string_view url, std::string_view payload, Net::StopToken stop)
    const {
    if (payload.size() > options_->max_bytes_) {
        throw std::invalid_argument("MQTT payload exceeds the configured byte limit");
    }
    PublishMessage(options_, std::string(url), Detail::IoPayload(payload), stop)
        .Start(Detail::Deadline(options_->timeout_), stop)
        .get();
}

/**
 * @brief Publish a message on the shared I/O reactor.
 * @param url Absolute URL copied into the operation.
 * @param payload Binary data copied into the operation.
 * @param stop Optional cancellation token.
 * @return Future for publication completion.
 */
std::future<void> MqttClient::PublishAsync(
    std::string_view url,
    std::string_view payload,
    Net::StopToken  stop) const {
    return Detail::SubmitFuture<void>([&](auto completion) {
        StartPublish(url, payload, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param url Absolute URL copied into the operation.
 * @param payload Binary data copied into the operation.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> MqttClient::PublishWithCallback(
    std::string_view url,
    std::string_view payload,
    AsyncCallback<void> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<void>(std::move(onComplete), [&](auto completion) {
        StartPublish(url, payload, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param url Absolute URL copied into the operation.
 * @param payload Binary data copied into the operation.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void MqttClient::StartPublish(
    std::string_view url,
    std::string_view payload,
    Net::StopToken stop,
    Detail::Completion<void> completion) const {
    if (payload.size() > options_->max_bytes_) {
        throw std::invalid_argument("MQTT payload exceeds the configured byte limit");
    }
    PublishMessage(options_, std::string(url), Detail::IoPayload::Copy(payload), stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

/**
 * @brief Subscribe at QoS 0 and return the first publication.
 * @param url Absolute broker URL with an encoded topic or filter.
 * @param stop Optional cancellation token.
 * @return First complete MQTT publication.
 */
MqttMessage MqttClient::Receive(std::string_view url, Net::StopToken stop) const {
    return ReceiveAsync(url, stop).get();
}

/**
 * @brief Receive a message on the shared I/O reactor.
 * @param url Absolute subscription URL copied into the operation.
 * @param stop Optional cancellation token.
 * @return Future for the topic and payload.
 */
std::future<MqttMessage> MqttClient::ReceiveAsync(std::string_view url, Net::StopToken stop)
    const {
    return Detail::SubmitFuture<MqttMessage>([&](auto completion) {
        StartReceive(url, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param url Absolute subscription URL copied into the operation.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> MqttClient::ReceiveWithCallback(
    std::string_view url,
    AsyncCallback<MqttMessage> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<MqttMessage>(std::move(onComplete), [&](auto completion) {
        StartReceive(url, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param url Absolute subscription URL copied into the operation.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void MqttClient::StartReceive(
    std::string_view url,
    Net::StopToken stop,
    Detail::Completion<MqttMessage> completion) const {
    ReceiveMessage(options_, std::string(url), stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net
