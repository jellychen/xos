/**
 * @file wayland-configure-scenario.h
 * @brief Shares the exact configure and pixel expectations of the Wayland resize fixture.
 */

#ifndef NXR_BENCHMARK_UI_TESTS_WAYLAND_CONFIGURE_SCENARIO_H
#define NXR_BENCHMARK_UI_TESTS_WAYLAND_CONFIGURE_SCENARIO_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace XOS::UI::Test {

/**
 * @brief Logical client size and buffer scale expected for one accepted frame.
 */
struct ConfigureSize {
    /**
     * @brief Client width in logical pixels.
     */
    int width_;

    /**
     * @brief Client height in logical pixels.
     */
    int height_;

    /**
     * @brief Integer physical pixels per logical pixel.
     */
    int scale_;
};

/**
 * @brief Frames that fill all buffer slots and recover after a scale change.
 */
constexpr std::array<ConfigureSize, 4> kConfigureWarmup{
    {{900, 610, 1}, {930, 620, 1}, {960, 630, 1}, {980, 650, 2}}
};

/**
 * @brief Number of shrinking and expanding resize frames after buffer recovery.
 */
constexpr std::size_t kConfigureResizeSteps = 80;

/**
 * @brief Number of frames the private compositor expects before delivering the final tick.
 */
constexpr std::size_t kConfigureFrames = kConfigureWarmup.size() + kConfigureResizeSteps;

/**
 * @brief Logical row count reused by resize and native finger scrolling.
 */
constexpr std::size_t kConfigureRows = 50000;

/**
 * @brief Fixed row height installed before checking exact scroll offsets.
 */
constexpr int kScrollRowHeight = 24;

/**
 * @brief Distance of one of the two successive native finger scroll deltas.
 */
constexpr int kFingerStep = 24;

/**
 * @brief Interval between device samples and between compositor frame callbacks.
 */
constexpr int kScrollFrameMs = 16;

/**
 * @brief Hold all output buffers for this many milliseconds after the latest configure is acked.
 */
constexpr int kConfigureHoldMs = 30;

/**
 * @brief Determine the exact accepted geometry at a zero-based submission index.
 * @param index Index in the warmup and resize sequence.
 * @return Latest expected size in its configure batch.
 */
constexpr ConfigureSize GetConfigureSize(std::size_t index) noexcept {
    if (index < kConfigureWarmup.size()) {
        return kConfigureWarmup[index];
    }
    const auto step     = index - kConfigureWarmup.size() + 1;
    const auto distance = static_cast<int>(std::min(step, kConfigureResizeSteps - step));
    return {980 - 2 * distance, 650 - distance, step < 40 ? 2 : 1};
}

/**
 * @brief Encode the attachment index as the marker at its top-left corner.
 * @param index Zero-based frame index from the shared sequence.
 * @param layered True to leave the marker 50 percent translucent.
 * @return Unpremultiplied color for the client to draw.
 */
constexpr std::uint32_t GetConfigureMarker(std::size_t index, bool layered = false) noexcept {
    return layered ? 0x80246800u | static_cast<std::uint32_t>(index * 2)
                   : 0xFF246800u | static_cast<std::uint32_t>(index);
}
}

#endif
