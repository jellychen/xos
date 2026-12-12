/**
 * @file cancellation.h
 * @brief Selects the cancellation interface for the target C++ runtime.
 */

#ifndef XOS_LINK_PROBE_CANCELLATION_H
#define XOS_LINK_PROBE_CANCELLATION_H

#include <version>

// A single-threaded libc++ can ship empty headers for thread and future.
#if !__has_include(<future>) || !__has_include(<thread>) || !__has_include(<mutex>) || \
    !__has_include(<condition_variable>) || defined(_LIBCPP_HAS_NO_THREADS) || \
    (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS) || \
    (defined(__GLIBCXX__) && !defined(_GLIBCXX_HAS_GTHREADS))
#define XOS_LINK_PROBE_READY_ONLY 1
#include <memory>
#else
#define XOS_LINK_PROBE_READY_ONLY 0
#include "common/thread/stop-token.h"
#endif

namespace XOS::LinkProbe {

#if XOS_LINK_PROBE_READY_ONLY
/**
 * @brief Observes cancellation on a single-threaded target.
 */
class StopToken {
public:

    /**
     * @brief Construct a token without a cancellation source.
     */
    StopToken() noexcept = default;

    /**
     * @brief Read the cancellation flag retained by this token.
     * @return True once the source has requested cancellation.
     */
    [[nodiscard]] bool stop_requested() const noexcept {
        return stopped_ && *stopped_;
    }

private:

    friend struct StopSource;

    /**
     * @brief Share the source's cancellation flag.
     * @param stopped State that remains readable after the source is released.
     */
    explicit StopToken(const std::shared_ptr<bool>& stopped) noexcept : stopped_(stopped) {
    }

    /** @brief Shared cancellation flag, empty for a default token. */
    std::shared_ptr<bool> stopped_;
};

/**
 * @brief Provides cooperative cancellation without mutexes or a scheduler.
 */
struct StopSource {
    /**
     * @brief Create an observer for this source.
     * @return Token linked to this cancellation state.
     */
    [[nodiscard]] StopToken get_token() const noexcept {
        return StopToken(stopped_);
    }

    /**
     * @brief Mark the shared state as cancelled.
     * @return True only for the first request.
     */
    bool request_stop() const noexcept {
        if (!stopped_ || *stopped_) {
            return false;
        }
        *stopped_ = true;
        return true;
    }

private:

    /** @brief State shared by source copies and tokens. */
    std::shared_ptr<bool> stopped_ = std::make_shared<bool>(false);
};
#else
using StopToken  = XOS::Common::StopToken;
using StopSource = XOS::Common::StopSource;
#endif

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_CANCELLATION_H
