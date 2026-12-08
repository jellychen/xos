/**
 * @file completion.h
 * @brief Gives protocol producers one completion path for futures and callbacks.
 */

#ifndef NXR_NET_CORE_COMPLETION_H
#define NXR_NET_CORE_COMPLETION_H

#include "async-delivery.h"

#include <exception>
#include <future>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

namespace Net::Detail {

/**
 * @brief Deliver one result to either a future consumer or a callback consumer.
 * @tparam T Result produced by the protocol.
 */
template <typename T>
class Completion final {
public:

    using Delivery = AsyncDelivery<T>;
    using Value    = typename Delivery::Value;

    /**
     * @brief Select the future endpoint by default.
     */
    Completion() = default;

    /**
     * @brief Select callback delivery for an admitted operation.
     * @param delivery Associated callback and dispatch acknowledgment.
     */
    explicit Completion(std::shared_ptr<Delivery> delivery) : target_(std::move(delivery)) {
    }

    /**
     * @brief Get a result future from a future-mode completion.
     * @return Future obtained once before the operation is submitted.
     */
    std::future<T> get_future() {
        return std::get<std::promise<T>>(target_).get_future();
    }

    /**
     * @brief Commit the owned network result.
     * @param value Operation result for the selected consumer.
     */
    void set_value(Value value)
        requires(!std::is_void_v<T>)
    {
        if (auto* delivery = std::get_if<std::shared_ptr<Delivery>>(&target_)) {
            Delivery::Publish(*delivery, std::move(value), {});
        } else {
            std::get<std::promise<T>>(target_).set_value(std::move(value));
        }
    }

    /**
     * @brief Commit a successful void operation.
     */
    void set_value()
        requires std::is_void_v<T>
    {
        if (auto* delivery = std::get_if<std::shared_ptr<Delivery>>(&target_)) {
            Delivery::Publish(*delivery, {}, {});
        } else {
            std::get<std::promise<T>>(target_).set_value();
        }
    }

    /**
     * @brief Commit the original operation error.
     * @param failure Exception carried to the consumer.
     */
    void set_exception(std::exception_ptr failure) {
        if (auto* delivery = std::get_if<std::shared_ptr<Delivery>>(&target_)) {
            Delivery::Publish(*delivery, {}, std::move(failure));
        } else {
            std::get<std::promise<T>>(target_).set_exception(std::move(failure));
        }
    }

private:

    /**
     * @brief The single result consumer selected for this operation.
     */
    std::variant<std::promise<T>, std::shared_ptr<Delivery>> target_;
};

/**
 * @brief Start an async operation and return the normal result future.
 * @tparam T Protocol result.
 * @param submit Immediate submission accepting an owned completion.
 * @return Future containing the original result or network exception.
 */
template <typename T, typename Submit>
std::future<T> SubmitFuture(Submit submit) {
    Completion<T> completion;
    auto          result = completion.get_future();
    submit(std::move(completion));
    return result;
}

/**
 * @brief Start an async operation and return a future for callback dispatch.
 * @tparam T Protocol result.
 * @param callback User handler for success or failure.
 * @param submit Immediate submission accepting an owned completion.
 * @return Future that also preserves a failure raised by submission or the callback.
 */
template <typename T, typename Submit>
std::future<void> SubmitCallback(AsyncCallback<T> callback, Submit submit) {
    auto delivery = std::make_shared<AsyncDelivery<T>>(std::move(callback));
    auto result   = delivery->GetFuture();
    try {
        submit(Completion<T>(delivery));
    } catch (...) {
        AsyncDelivery<T>::Publish(delivery, {}, std::current_exception());
    }
    return result;
}

}  // namespace Net::Detail

#endif  // NXR_NET_CORE_COMPLETION_H
