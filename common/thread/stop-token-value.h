/**
 * @file stop-token-value.h
 * @brief Selects and defines the token used to observe a cancellation request.
 */

#ifndef COMMON_THREAD_STOP_TOKEN_VALUE_H
#define COMMON_THREAD_STOP_TOKEN_VALUE_H

#include <version>

// Some SDKs ship the header without enabling the declarations. All three types must agree.
#if defined(__cpp_lib_jthread) && __has_include(<stop_token>) && !defined(NXR_NET_PORTABLE_STOP_TOKEN)
#define COMMON_USE_STD_STOP_TOKEN 1
#include <stop_token>
#else
#define COMMON_USE_STD_STOP_TOKEN 0
#include "stop-state.h"
#endif

namespace XOS::Common {

#if COMMON_USE_STD_STOP_TOKEN

/**
 * @brief Standard token for SDKs with native C++20 cancellation.
 */
using StopToken = std::stop_token;

#else

/**
 * @brief Observe one cancellation source using the C++20 stop token interface.
 */
class StopToken final {
public:

    /**
     * @brief Create a token without a cancellation source.
     */
    StopToken() noexcept = default;

    /**
     * @brief Observe the shared cancellation flag.
     * @return True after any source requests cancellation.
     */
    [[nodiscard]] bool stop_requested() const noexcept {
        return state_ && state_->stopped_.load(std::memory_order_acquire);
    }

    /**
     * @brief Check whether cancellation can occur or has already occurred.
     * @return True if a source still exists or has issued a request.
     */
    [[nodiscard]] bool stop_possible() const noexcept {
        return state_ &&
               (state_->sources_.load(std::memory_order_acquire) != 0 || stop_requested());
    }

    /**
     * @brief Compare the cancellation states observed by two tokens.
     * @param left First token to compare.
     * @param right Second token to compare.
     * @return True for the same shared state or two empty tokens.
     */
    friend bool operator==(const StopToken& left, const StopToken& right) noexcept = default;

private:

    friend class StopSource;
    template <typename>
    friend class StopCallback;

    /**
     * @brief Retain the state shared by a source.
     * @param state Shared state, which may be empty.
     */
    explicit StopToken(const std::shared_ptr<Detail::StopState>& state) noexcept : state_(state) {
    }

    /**
     * @brief State retained for observations after the source is released.
     */
    std::shared_ptr<Detail::StopState> state_;
};

#endif  // COMMON_USE_STD_STOP_TOKEN

}  // namespace XOS::Common

#endif  // COMMON_THREAD_STOP_TOKEN_VALUE_H
