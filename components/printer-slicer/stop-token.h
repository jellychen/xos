/**
 * @file
 * @brief Provides cooperative cancellation with or without standard thread support.
 */

#ifndef PRINTER_SLICER_STOP_TOKEN_H
#define PRINTER_SLICER_STOP_TOKEN_H

#include <version>

#if defined(__cpp_lib_jthread) && __has_include(<stop_token>)
#include <stop_token>
#else
#include <atomic>
#include <memory>
#endif

namespace XOS::PrinterSlicer {

#if defined(__cpp_lib_jthread) && __has_include(<stop_token>)
/**
 * @brief Preserve the native cancellation API and ABI where available.
 */
using StopToken  = std::stop_token;
using StopSource = std::stop_source;
#else
/**
 * @brief Copyable stop request view for runtimes without the C++20 stop library.
 * @details A default token has no state. Names match the standard cancellation API.
 */
class StopToken {
public:

    /**
     * @brief Tests the shared request flag without blocking or invoking callbacks.
     * @return True once any associated source has requested cancellation.
     */
    [[nodiscard]] bool stop_requested() const noexcept {
        return flag_ && flag_->load(std::memory_order_acquire);
    }

private:

    friend struct StopSource;

    /**
     * @brief Shared state stays alive even if the source is destroyed during a slice.
     */
    std::shared_ptr<std::atomic<bool>> flag_{};
};

/**
 * @brief Owns one cancellable operation on runtimes without std::stop_source.
 */
struct StopSource {
    /**
     * @brief Acquires an independently retained token.
     * @return A view of this source's flag.
     */
    [[nodiscard]] StopToken get_token() const noexcept {
        StopToken token;
        token.flag_ = flag_;
        return token;
    }

    /**
     * @brief Permanently requests cancellation of all associated operations.
     * @return True only for the first request.
     */
    bool request_stop() const noexcept {
        return flag_ && !flag_->exchange(true, std::memory_order_acq_rel);
    }

private:

    /**
     * @brief Atomically shared request flag, allocated only for a cancellation source.
     */
    std::shared_ptr<std::atomic<bool>> flag_ = std::make_shared<std::atomic<bool>>(false);
};
#endif

}

#endif
