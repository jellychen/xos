/**
 * @file async-delivery.h
 * @brief Bounds and dispatches asynchronous Net operation completions.
 */

#ifndef NXR_NET_CORE_ASYNC_DELIVERY_H
#define NXR_NET_CORE_ASYNC_DELIVERY_H

#include "async-callback.h"
#include "callback-pool.h"
#include "error.h"
#include "protocol/dhcp/lease.h"
#include "protocol/dns/response.h"
#include "protocol/mqtt/message.h"
#include "protocol/snmp/value.h"
#include "protocol/ssh/result.h"
#include "protocol/ssdp/device.h"
#include "protocol/websocket/message.h"

#include <atomic>
#include <cstddef>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace Net::Detail {

/**
 * @brief Count fixed-size callback values.
 * @tparam T Type retained by the callback.
 * @return Bytes occupied by the value.
 */
template <typename T>
std::size_t CallbackBytes(const T&) {
    return sizeof(T);
}

/**
 * @brief Count owned string storage in transport callback results.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const std::string& value) {
    return sizeof(value) + value.capacity();
}

/**
 * @brief Count an MQTT message and its owned topic and payload.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const MqttMessage& value) {
    return sizeof(value) + value.topic_.capacity() + value.payload_.capacity();
}

/**
 * @brief Count an SNMP result and its byte buffer.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const SnmpValue& value) {
    return sizeof(value) + value.bytes_.capacity();
}

/**
 * @brief Count an SSH result and its output buffers.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const SshResult& value) {
    return sizeof(value) + value.stdout_.capacity() + value.stderr_.capacity();
}

/**
 * @brief Count a WebSocket message and its payload.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const WebSocketMessage& value) {
    return sizeof(value) + value.data_.capacity();
}

/**
 * @brief Count the owned fields of an SSDP discovery result.
 * @param value Discovered device retained by the callback.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const SsdpDevice& value) {
    return sizeof(value) + value.usn_.capacity() + value.search_target_.capacity() +
           value.location_.capacity() + value.server_.capacity();
}

/**
 * @brief Count DNS records and their owned names and values.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const DnsResponse& value) {
    std::size_t bytes = sizeof(value) + value.answers_.capacity() * sizeof(DnsRecord);
    for (const auto& answer : value.answers_) {
        bytes += answer.name_.capacity() + answer.data_.capacity();
    }
    return bytes;
}

/**
 * @brief Count an HTTP response and its body, URL and headers.
 * @param value Response retained directly or in an exception.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const Response& value) {
    std::size_t bytes = sizeof(value) + value.body_.capacity() + value.url_.capacity();
    for (const auto& [name, content] : value.headers_) {
        bytes += sizeof(Headers::value_type) + name.capacity() + content.capacity();
    }
    return bytes;
}

/**
 * @brief Count a vector's allocation and any storage owned by its populated entries.
 * @tparam T Element type retained by the callback.
 * @param values Callback result.
 * @return Estimated retained bytes.
 */
template <typename T>
std::size_t CallbackBytes(const std::vector<T>& values) {
    auto bytes = sizeof(values) + values.capacity() * sizeof(T);
    for (const auto& value : values) {
        bytes += CallbackBytes(value) - sizeof(T);
    }
    return bytes;
}

/**
 * @brief Count a DHCP lease and the owned address lists.
 * @param value Callback result.
 * @return Estimated retained bytes.
 */
inline std::size_t CallbackBytes(const DhcpLease& value) {
    return sizeof(value) + value.address_.capacity() + value.server_.capacity() +
           value.subnet_mask_.capacity() + CallbackBytes(value.routers_) +
           CallbackBytes(value.dns_servers_);
}

/**
 * @brief Limit admitted operation callbacks and their retained result storage.
 */
inline constinit PayloadBudget asyncCallbackSlots{8192};
inline constinit PayloadBudget asyncCallbackBytes{64 * 1024 * 1024};

/**
 * @brief Own an admitted callback until the dispatcher has run and retired it.
 * @tparam T Network operation result type.
 */
template <typename T>
class AsyncDelivery final {
public:

    /**
     * @brief Storage for a result, with a placeholder for void operations.
     */
    using Value = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

    /**
     * @brief Validate the callback and reserve a slot before starting network work.
     * @param callback Owned user completion.
     * @throws std::invalid_argument If the callback is empty.
     * @throws Error If no callback slot is available.
     */
    explicit AsyncDelivery(AsyncCallback<T> callback)
        : callback_(std::move(callback)), slot_(asyncCallbackSlots), payload_(asyncCallbackBytes) {
        if (!callback_) {
            throw std::invalid_argument("Network completion callback must not be empty");
        }
        if (!slot_.TryAdd(1)) {
            throw Error(ErrorKind::BACKPRESSURE, "Network completion callback queue is full");
        }
        CallbackPool::Operations();
    }

    /**
     * @brief Return the future that observes dispatch and callback exceptions.
     * @return Future obtained once before the operation is submitted.
     */
    std::future<void> GetFuture() {
        return done_.get_future();
    }

    /**
     * @brief Retain a completed outcome and dispatch it without waiting on the I/O worker.
     * @param delivery Callback owner acquired before submission.
     * @param value Result to transfer to the callback on success.
     * @param failure Original operation exception, if available.
     */
    static void Publish(
        const std::shared_ptr<AsyncDelivery>& delivery,
        std::optional<Value>                  value,
        std::exception_ptr                    failure) noexcept {
        if (delivery->dispatched_.test_and_set(std::memory_order_relaxed)) {
            return;
        }
        try {
            const auto bytes = value ? CallbackBytes(*value) : ErrorResponseBytes(failure);
            if (!delivery->payload_.TryAdd(bytes)) {
                value.reset();
                failure = std::make_exception_ptr(Error(
                    ErrorKind::BACKPRESSURE, "Network completion callback payload budget is full"));
            }
            CallbackPool::Operations().Post(
                [delivery, value = std::move(value), failure = std::move(failure)]() mutable {
                    try {
                        if constexpr (std::is_void_v<T>) {
                            delivery->callback_(failure);
                        } else {
                            delivery->callback_(std::move(value), failure);
                        }
                    } catch (...) {
                        failure = std::current_exception();
                    }
                    value.reset();
                    delivery->Finish(std::move(failure));
                    delivery->callback_ = {};
                });
        } catch (...) {
            delivery->Finish(std::current_exception());
        }
    }

private:

    /**
     * @brief Count response storage retained by the operation exception.
     * @param failure Optional exception containing an HTTP response.
     * @return Estimated retained bytes, or zero when there is no response.
     */
    static std::size_t ErrorResponseBytes(const std::exception_ptr& failure) noexcept {
        if (!failure) {
            return 0;
        }
        try {
            std::rethrow_exception(failure);
        } catch (const Error& error) {
            // A platform may rethrow a copy. Inspect that copy while the handler owns it.
            const auto* response = error.GetResponse();
            return response ? CallbackBytes(*response) : 0;
        } catch (...) {
            return 0;
        }
    }

    /**
     * @brief Release admission before publishing the dispatch outcome.
     * @param failure Operation or callback exception, or an empty success value.
     */
    void Finish(std::exception_ptr failure) noexcept {
        payload_.Reset();
        slot_.Reset();
        if (failure) {
            done_.set_exception(std::move(failure));
        } else {
            done_.set_value();
        }
    }

    /**
     * @brief Application callback and its slot and payload reservations.
     */
    AsyncCallback<T>   callback_;
    PayloadReservation slot_, payload_;

    /**
     * @brief Terminal dispatch claim and acknowledgment settled after delivery.
     */
    std::atomic_flag   dispatched_{};
    std::promise<void> done_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_CORE_ASYNC_DELIVERY_H
