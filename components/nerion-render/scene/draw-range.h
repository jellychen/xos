/**
 * @file draw-range.h
 * @brief One contiguous interval of source elements selected for rendering.
 */

#ifndef NXR_RENDER_SCENE_DRAW_RANGE_H
#define NXR_RENDER_SCENE_DRAW_RANGE_H

#include <atomic>
#include <cstdint>
#include <limits>

namespace XOS::Nerion {

/**
 * @brief Select source indices, vertices, or instance records without modifying their buffers.
 */
struct DrawRange {
    /**
     * @brief Request every remaining element from first_ onward.
     */
    static constexpr auto all_ = std::numeric_limits<std::uint32_t>::max();

    /**
     * @brief Zero-based offset in the geometry's authored order.
     */
    std::uint32_t first_{};

    /**
     * @brief Number of source elements, or all_ to extend to the end.
     */
    std::uint32_t count_{all_};

    /**
     * @brief Compare two ranges without considering a geometry's element count.
     */
    [[nodiscard]] bool operator==(const DrawRange&) const noexcept = default;
};

namespace Detail {

/**
 * @brief Publish a geometry's selected range as a single snapshot and preserve value copying.
 */
class DrawRangeState final {
public:

    /**
     * @brief Start with the full geometry selected.
     */
    DrawRangeState() noexcept = default;

    /**
     * @brief Copy the current interval into independent storage.
     * @param other Source range state.
     */
    DrawRangeState(const DrawRangeState& other) noexcept {
        Store(other.Load());
    }

    /**
     * @brief Copy the current interval into this storage.
     * @param other Source range state.
     * @return This state after publication.
     */
    DrawRangeState& operator=(const DrawRangeState& other) noexcept {
        Store(other.Load());
        return *this;
    }

    /**
     * @brief Capture the start and count from the same update.
     * @return Authored interval before clamping to the source size.
     */
    [[nodiscard]] DrawRange Load() const noexcept {
        const auto bits = bits_.load(std::memory_order_relaxed);
        return {static_cast<std::uint32_t>(bits >> 32), static_cast<std::uint32_t>(bits)};
    }

    /**
     * @brief Publish both interval limits together for subsequent frame readers.
     * @param range Next range. Geometry buffers are immutable and need no publication here.
     */
    void Store(DrawRange range) noexcept {
        const auto bits = (std::uint64_t{range.first_} << 32) | range.count_;
        bits_.store(bits, std::memory_order_relaxed);
    }

private:

    /**
     * @brief Source offset in the high word and element count in the low word.
     */
    std::atomic<std::uint64_t> bits_{DrawRange::all_};
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
