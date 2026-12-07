/**
 * @file stop-signal.h
 * @brief Combines transfer cancellation with an optional operation stop signal.
 */

#ifndef XOS_TORRENT_STOP_SIGNAL_H
#define XOS_TORRENT_STOP_SIGNAL_H

#include <atomic>

namespace XOS::Torrent::Detail {

/**
 * @brief Borrowed flags that remain valid throughout one network operation.
 */
class StopSignal {
public:

    /**
     * @brief Observes cancellation and, optionally, the last piece completing elsewhere.
     * @param primary Transfer or session cancellation flag.
     * @param secondary Optional operation stop flag.
     */
    StopSignal(const std::atomic_bool& primary, const std::atomic_bool* secondary = nullptr)
        : primary_(primary), secondary_(secondary) {
    }

    /**
     * @brief Checks both flags without waiting for another thread.
     * @return True when an observed operation should stop.
     */
    [[nodiscard]] bool IsSet() const noexcept {
        return primary_.load(std::memory_order_relaxed) ||
               (secondary_ != nullptr && secondary_->load(std::memory_order_relaxed));
    }

private:

    /**
     * @brief Primary cancellation flag.
     */
    const std::atomic_bool& primary_;
    /**
     * @brief Optional completion flag.
     */
    const std::atomic_bool* secondary_;
};

}

#endif
