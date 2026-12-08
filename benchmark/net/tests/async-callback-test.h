/**
 * @file async-callback-test.h
 * @brief Asserts native callback delivery using existing loopback protocol fixtures.
 */

#ifndef NXR_NET_TEST_ASYNC_CALLBACK_TEST_H
#define NXR_NET_TEST_ASYNC_CALLBACK_TEST_H

#include "../../../components/net/core/async-callback.h"
#include "../../../components/net/core/error.h"

#include <chrono>
#include <future>
#include <memory>
#include <thread>

namespace Net::TestSupport {

/**
 * @brief Await callback delivery without keeping test-local references on the dispatcher.
 * @param done Future that is settled after the callback runs.
 */
inline void WaitForCallback(std::future<void>& done) {
    if (done.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        throw std::runtime_error("Network callback dispatch stalled");
    }
    done.get();
}

/**
 * @brief Observe one callback success on the shared background dispatcher.
 * @tparam T Owned result type, or void for success without a value.
 * @param submit Operation entry accepting the callback.
 * @return The callback's value, when the operation supplies one.
 */
template <typename T, typename Submit>
T CallbackResult(Submit submit) {
    const auto caller = std::this_thread::get_id();
    const auto result = std::make_shared<std::promise<T>>();
    auto       value  = result->get_future();
    auto       store  = [result, caller](auto... args) {
        if (std::this_thread::get_id() == caller) {
            throw std::runtime_error("Network callback ran on the submitting thread");
        }
        result->set_value(std::move(args)...);
    };
    if constexpr (std::is_void_v<T>) {
        auto done = submit([store](std::exception_ptr failure) {
            if (failure) {
                std::rethrow_exception(failure);
            }
            store();
        });
        WaitForCallback(done);
    } else {
        auto done = submit([store](std::optional<T> response, std::exception_ptr failure) {
            if (failure) {
                std::rethrow_exception(failure);
            }
            store(std::move(response.value()));
        });
        WaitForCallback(done);
    }
    if (value.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        throw std::runtime_error("Network callback future completed before delivery");
    }
    return value.get();
}

/**
 * @brief Verify that the callback and its dispatch future report the same Net error.
 * @param submit Operation entry accepting a value callback.
 * @param expected Expected network failure category.
 */
template <typename T, typename Submit>
void CallbackError(Submit submit, ErrorKind expected) {
    const auto called   = std::make_shared<std::promise<void>>();
    auto       observed = called->get_future();
    auto done = submit([called, expected](std::optional<T> result, std::exception_ptr failure) {
        if (result || !failure) {
            throw std::runtime_error("Network callback omitted the expected failure");
        }
        try {
            std::rethrow_exception(failure);
        } catch (const Error& error) {
            if (error.Kind() == expected) {
                called->set_value();
                return;
            }
            throw;
        }
    });
    try {
        WaitForCallback(done);
    } catch (const Error& error) {
        if (error.Kind() == expected &&
            observed.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            observed.get();
            return;
        }
        throw;
    }
    throw std::runtime_error("Dispatch future omitted the expected network failure");
}

}  // namespace Net::TestSupport

#endif  // NXR_NET_TEST_ASYNC_CALLBACK_TEST_H
