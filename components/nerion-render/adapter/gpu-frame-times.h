/**
 * @file gpu-frame-times.h
 * @brief Stores completed GPU frame durations for optional renderer diagnostics.
 */

#ifndef NXR_RENDER_ADAPTER_GPU_FRAME_TIMES_H
#define NXR_RENDER_ADAPTER_GPU_FRAME_TIMES_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Bounded handoff from asynchronous GPU completion to the submission thread.
 */
class GpuFrameTimes final {
public:

    /**
     * @brief Record a completed command buffer's GPU duration, in milliseconds.
     */
    void Record(float milliseconds) {
        const std::lock_guard lock{mutex_};
        samples_[next_] = milliseconds;
        next_           = (next_ + 1) % samples_.size();
        count_          = std::min(count_ + 1, samples_.size());
    }

    /**
     * @brief Drain retained samples in completion order. Older samples expire on overflow.
     */
    [[nodiscard]] std::vector<float> Take() {
        const std::lock_guard lock{mutex_};
        std::vector<float>    result;
        result.reserve(count_);
        auto index = (next_ + samples_.size() - count_) % samples_.size();
        for (std::size_t i = 0; i < count_; ++i) {
            result.push_back(samples_[index]);
            index = (index + 1) % samples_.size();
        }
        count_ = 0;
        return result;
    }

private:

    /**
     * @brief Serializes completion notifications and diagnostic drains.
     */
    std::mutex mutex_;

    /**
     * @brief Retains a bounded history with zero allocation in a completion handler.
     */
    std::array<float, 128> samples_{};

    /**
     * @brief Next slot to overwrite.
     */
    std::size_t next_{};

    /**
     * @brief Number of unread samples.
     */
    std::size_t count_{};
};

}  // namespace XOS::Nerion::Detail
#endif
