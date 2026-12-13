/**
 * @file device.h
 * @brief Thread-confined GPU submission boundary.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_DEVICE_H
#define XOS_PICASSO_XPU_BACKEND_DEVICE_H

#include "host-context.h"
#include "unsupported-operation.h"
#include "../core/instance.h"
#include "../core/layer-effects.h"
#include "../core/placement.h"
#include "../core/pixel-source.h"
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
     * @brief Resolve rightward binary edge ties on the rasterizer's subpixel lattice.
     * @return One representable horizontal step in device pixels.
     */
    [[nodiscard]] double CenterBias() const noexcept {
        return center_bias_;
    }

    /**
     * @brief Query programmable paint evaluation with ordered destination access.
     * @return True if the device can shade transformed paints and combine destination color.
     */
    [[nodiscard]] virtual bool SupportsPaint() const noexcept {
        return false;
    }

    /**
     * @brief Query support for isolated foreground attachments.
     * @return True for devices with image sampling and offscreen render targets.
     */
    [[nodiscard]] virtual bool SupportsLayers() const noexcept {
        return GetBackend() == Backend::METAL;
    }

    /**
     * @brief Check the complete filter request before altering a save stack or target.
     * @param effects Resolved layer or image operations in device order.
     * @return True for the operations the current sampling pipeline can execute.
     */
    [[nodiscard]] virtual bool SupportsEffects(const LayerEffects& effects) const noexcept {
        return SupportsLayers() &&
               (SupportsPaint() ||
                (!effects.matrix_ && effects.operation_ == BlendOperator::SOURCE_OVER));
    }

    /**
     * @brief Allocate an independent color target using this device and queue.
     * @param width Positive crop width in pixels.
     * @param height Positive crop height in pixels.
     * @return Exclusive child target, or null if native layers are unavailable.
     * @throws std::runtime_error If target creation fails.
     */
    [[nodiscard]] virtual std::unique_ptr<Device> CreateLayer(int width, int height) {
        (void)width;
        (void)height;
        return {};
    }

    /**
     * @brief Enqueue one ordered render pass.
     * @param bands Instances borrowed until return.
     * @param clear Initial ARGB or load the previous contents when absent.
     * @param replace Write source pixels directly instead of blending over the target.
     * @throws std::runtime_error On encoding or resource failure.
     */
    virtual void Submit(
        std::span<const Instance>    bands,
        std::optional<std::uint32_t> clear,
        bool                         replace = false) = 0;

    /**
     * @brief Try a compact submission of multiple placements of a single mesh.
     * @param mesh Borrowed geometry with per-vertex coverage.
     * @param placements Ordered clip offsets and colors.
     * @param clear Replacement color or load on absence.
     * @param replace Write source pixels directly instead of blending over the target.
     * @param source Optional device-aligned pixels modulating mesh coverage.
     * @return True when accepted, false to expand through the ordinary strip stream.
     * @throws std::runtime_error On encoding failure.
     */
    virtual bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear,
        bool                         replace = false,
        const PixelSource*           source  = nullptr) {
        (void)source;
        (void)mesh;
        (void)placements;
        (void)replace;
        (void)clear;
        return false;
    }

    /**
     * @brief Replace every target pixel directly from an input image.
     * @param image Borrowed matching premultiplied ARGB image in top-down row order.
     * @throws UnsupportedOperation When the device lacks a native upload path.
     * @throws std::runtime_error On transfer failure.
     */
    virtual void Write(const Picasso::Image& image) {
        (void)image;
        throw UnsupportedOperation("GPU image transfer unavailable");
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

protected:

    /**
     * @brief Default to a 24.8 grid. Drivers with coarser precision override this at startup.
     */
    double center_bias_ = 1.0 / 256.0;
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
