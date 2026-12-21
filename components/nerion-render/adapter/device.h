/**
 * @file device.h
 * @brief Defines the common graphics device interface used by the renderer.
 */

#ifndef NXR_RENDER_ADAPTER_DEVICE_H
#define NXR_RENDER_ADAPTER_DEVICE_H

#include "../core/image.h"
#include "../platform/surface.h"
#include "../isolated-options.h"
#include "../host-texture.h"
#include "frame.h"
#include "offscreen-completion-profile.h"
#include "present-result.h"
#include "readback-profile.h"

#include <memory>
#include <string_view>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Backend interface for a single submission device. Only Isolated calls these methods.
 */
class Device {
public:

    /**
     * @brief Release API objects on the submission thread.
     */
    virtual ~Device() = default;

    /**
     * @brief Submission-thread guard shared by all logical renderers using this command stream.
     */
    bool submitting_{};

    /**
     * @brief Whether an exception from the active submission may have touched retained images.
     * @details The caller initializes this conservatively. A backend can clear it before
     * reporting a known rejection that occurred before recording or allocating targets.
     */
    bool may_have_failed_writes_{true};

    /**
     * @brief Identify the active graphics implementation.
     */
    [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;

    /**
     * @brief Report a supported width or height for ordinary sampled 2D textures.
     * @details The default is a conservative limit for Metal and Vulkan. GLES reports its
     * native limit because the GLES 3.0 minimum can be smaller.
     */
    [[nodiscard]] virtual int MaxSampledTextureExtent() const noexcept {
        return 4096;
    }

    /**
     * @brief Largest supported axis of a native scalar texture. Zero selects CPU projection.
     */
    [[nodiscard]] virtual int MaxVolumeTextureExtent() const noexcept {
        return 0;
    }

    /**
     * @brief Count successfully created forward mesh programs on the submission thread.
     * @return Cumulative native pipeline or program builds for this device.
     */
    [[nodiscard]] virtual std::uint64_t ForwardPipelineBuildCount() const noexcept {
        return 0;
    }

    /**
     * @brief Count resident forward pipeline or program entries after the last submission.
     * @return Number of reusable entries, excluding resources retained by pending GPU work.
     */
    [[nodiscard]] virtual std::size_t ForwardPipelineCacheSize() const noexcept {
        return 0;
    }

    /**
     * @brief Retire reusable forward entries outside a submission. Fixed programs need no trimming.
     * @param keep Maximum remaining cache size.
     * @throws std::runtime_error If acquiring the device context fails.
     */
    virtual void TrimForwardPipelineCache([[maybe_unused]] std::size_t keep) {
    }

    /**
     * @brief Report whether this device can record the opaque contact occlusion passes.
     */
    [[nodiscard]] virtual bool SupportsScreenSpaceAmbientOcclusion() const noexcept = 0;

    /**
     * @brief Report whether this device can trace and resolve scene diffuse bounce lighting.
     * @return True when the scene irradiance and optional history paths are available.
     */
    [[nodiscard]] virtual bool SupportsScreenSpaceIndirectLight() const noexcept {
        return SupportsScreenSpaceAmbientOcclusion();
    }

    /**
     * @brief Report whether this device can trace and resolve scene specular reflections.
     * @return True when the opaque reflection and optional history paths are available.
     */
    [[nodiscard]] virtual bool SupportsScreenSpaceReflections() const noexcept {
        return SupportsScreenSpaceAmbientOcclusion();
    }

    /**
     * @brief Whether the active device can blend into and filter RGBA16F scene textures.
     */
    [[nodiscard]] virtual bool SupportsHdrComposition() const noexcept {
        return false;
    }

    /**
     * @brief Return a native driver description when the backend exposes one.
     */
    [[nodiscard]] virtual std::string_view GetDriverName() const noexcept {
        return {};
    }

    /**
     * @brief Report whether this build and backend can render a GPU-backed SkiaView.
     */
    [[nodiscard]] virtual bool SupportsSkia() const noexcept {
        return false;
    }

    /**
     * @brief Verify the offscreen graphics device is usable before the first frame.
     * @details Backends that open their device during construction already satisfy this step.
     * @throws std::runtime_error If the backend cannot initialize its graphics device.
     */
    virtual void InitializeOffscreen() {
    }

    /**
     * @brief Bind the surface owned by the host.
     */
    virtual void Attach(const Surface& surface) = 0;

    /**
     * @brief Stop using the native surface while retaining device resources.
     */
    virtual void Detach() = 0;

    /**
     * @brief Resize backend resources after the host drawable has been updated.
     */
    virtual void Resize(PixelSize, float) {
    }

    /**
     * @brief Encode the submitted frame and attempt one presentation.
     * @param frame Recorded operations and their retained attachment bindings.
     * @return Surface status and whether a rejected presentation still touched retained images.
     */
    [[nodiscard]] virtual PresentResult Present(const Frame& frame) = 0;

    /**
     * @brief Submit offscreen View updates on the graphics queue without presentation or readback.
     */
    virtual void Update(const Frame& frame) = 0;

    /**
     * @brief Submit the finished frame into a native host texture without pixel readback.
     * @param frame Frame plan with a resolved color output.
     * @param target Destination on the submission device.
     */
    virtual void RenderToTexture(const Frame& frame, const HostTexture& target) = 0;

    /**
     * @brief Render the complete offscreen frame and wait for graphics completion.
     * @param frame Frame including the final color output at attachment zero.
     * @param profile Optional host timing of preparation, encoding, submission and completion.
     * @details The caller can time completion without copying pixels or waiting on a surface.
     *          Use Present or Update for asynchronous application submissions.
     */
    virtual void RenderOffscreenAndWait(
        const Frame&                frame,
        OffscreenCompletionProfile* profile = nullptr) = 0;

    /**
     * @brief Return completed GPU durations where the device supports optional timing.
     */
    [[nodiscard]] virtual std::vector<float> TakeGpuFrameTimes() {
        return {};
    }

    /**
     * @brief Encode the frame offscreen and return top-down RGBA8 pixels after GPU completion.
     * @param frame Compositor plan to encode into the offscreen output.
     * @param profile Optional telemetry destination. Null uses the ordinary readback path.
     * @return Owned, top-down RGBA8 image.
     */
    [[nodiscard]] virtual Image Readback(
        const Frame&     frame,
        ReadbackProfile* profile = nullptr) = 0;
};

#if defined(NXR_RENDER_HAS_D3D12)

/**
 * @brief Open a native Windows graphics device or retain the host direct queue.
 * @param options Raster and host-device configuration.
 * @return Device responsible for all work submitted on this stream.
 */
[[nodiscard]] std::unique_ptr<Device> MakeD3D12Device(const IsolatedOptions& options);
#endif

#if defined(NXR_RENDER_HAS_METAL)

/**
 * @brief Create a Metal device and the initial shader pipelines.
 */
[[nodiscard]] std::unique_ptr<Device> MakeMetalDevice(const IsolatedOptions& options);
#endif

#if defined(NXR_RENDER_HAS_GLES)

/**
 * @brief Load the supplied EGL implementation and initialize one GLES context.
 */
[[nodiscard]] std::unique_ptr<Device> MakeGlesDevice(
    const IsolatedOptions& options,
    const Surface*         surface = nullptr);
#endif

#if defined(NXR_RENDER_HAS_VULKAN)

/**
 * @brief Create the Vulkan device for this build.
 */
[[nodiscard]] std::unique_ptr<Device> MakeVulkanDevice(const IsolatedOptions& options);
#endif

/**
 * @brief Select the requested backend or the platform default, reporting unavailable choices.
 */
[[nodiscard]] std::unique_ptr<Device> MakeDevice(
    const IsolatedOptions& options,
    const Surface*         surface = nullptr);

}  // namespace XOS::Nerion::Detail
#endif
