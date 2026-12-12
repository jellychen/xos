/**
 * @file device.h
 * @brief Thread-confined GPU submission boundary.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_DEVICE_H
#define XOS_PICASSO_XPU_BACKEND_DEVICE_H

#include "host-context.h"
#include "../geometry/instance.h"
#include "../geometry/placement.h"
#include "../../images/image.h"

#include <optional>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Owns a persistent target and queue until the canvas is destroyed on its recording thread.
 */
class Device {
public:

    /**
     * @brief Release host references after handing pending resources to the GPU.
     */
    virtual ~Device() = default;

    /**
     * @brief Invalidate cached GL state. Explicit command encoders bind fresh state.
     */
    virtual void ResetStatus() noexcept {
    }

    /**
     * @brief Query the actual graphics API.
     * @return Concrete backend.
     */
    [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;

    /**
     * @brief Enqueue one ordered render pass.
     * @param bands Instances borrowed until return.
     * @param clear Initial ARGB or load the previous contents when absent.
     * @throws std::runtime_error On encoding or resource failure.
     */
    virtual void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) = 0;

    /**
     * @brief Try a compact submission of multiple placements of a single mesh.
     * @param mesh Borrowed geometry with per-vertex coverage.
     * @param placements Ordered clip offsets and colors.
     * @param clear Replacement color or load on absence.
     * @return True when accepted, false to expand through the ordinary strip stream.
     * @throws std::runtime_error On encoding failure.
     */
    virtual bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear) {
        (void)mesh;
        (void)placements;
        (void)clear;
        return false;
    }

    /**
     * @brief Wait for all prior submissions.
     * @throws std::runtime_error On queue failure.
     */
    virtual void Wait() = 0;

    /**
     * @brief Copy completed pixels into a matching image.
     * @param image Borrowed top-down destination.
     * @throws std::runtime_error On copy or mapping failure.
     */
    virtual void Read(Picasso::Image& image) = 0;
};

/**
 * @brief Open a hardware renderer.
 * @param width Output width in pixels.
 * @param height Output height in pixels.
 * @param host Requested graphics API.
 * @return Exclusive initialized device.
 * @throws std::invalid_argument For unsupported dimensions.
 * @throws std::runtime_error If no compatible adapter is available.
 */
[[nodiscard]] std::unique_ptr<Device> OpenDevice(int width, int height, const HostContext& host);

}

#endif
