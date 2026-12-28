/**
 * @file trace-device-scene.h
 * @brief Immutable inputs for native device path integrators.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DEVICE_SCENE_H
#define NXR_RENDER_TRACER_TRACE_DEVICE_SCENE_H

#include "trace-scene.h"

#include <glm/vec4.hpp>

#include <array>
#include <string_view>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Packed camera, surfaces and lighting consumed by the device path kernels.
 */
struct TraceDeviceScene {
    /**
     * @brief Camera, background, probe and atlas controls. Immutable GGX data is appended
     *        during upload so cache comparisons touch only the frame-dependent rows.
     */
    std::array<glm::vec4, 18> view_{};

    /**
     * @brief Shared film lookup data for all dispatches using this scene.
     */
    TraceFilm film_;

    /**
     * @brief Normals, optional colors, UVs and texture blocks. Five vectors per material,
     *        four per light and two per face. The last face word stores the color plane offset.
     */
    std::vector<glm::vec4>  vertices_, materials_, lighting_;
    std::vector<glm::uvec4> faces_;

    /**
     * @brief Deduplicated image owners for a bindless path queue. Empty for packed storage.
     */
    std::vector<std::shared_ptr<const Texture>> images_;

    /**
     * @brief Immutable radiance atlases and the incident sphere's equal-area CDF.
     */
    std::shared_ptr<const Texture>            environment_, sky_;
    std::shared_ptr<const std::vector<float>> environment_cdf_;

    /**
     * @brief Borrow a contiguous shader view without copying the shared importance table.
     * @return Empty for a disabled or uniform environment.
     */
    [[nodiscard]] std::span<const float> EnvironmentCdf() const noexcept {
        return environment_cdf_ ? std::span<const float>{*environment_cdf_}
                                : std::span<const float>{};
    }

    /**
     * @brief Number of punctual and rectangular lights available to next-event estimation.
     */
    unsigned light_count_{};

    /**
     * @brief Scene features that require additional device shader branches.
     */
    static constexpr unsigned transmission_feature_ = 1u;
    static constexpr unsigned environment_feature_  = 2u;
    static constexpr unsigned sky_feature_          = 4u;
    static constexpr unsigned rect_light_feature_   = 8u;
    /**
     * @brief Bits four and five are reserved for Metal lighting specializations.
     */
    static constexpr unsigned color_map_feature_ = 1u << 6;

    /**
     * @brief Enable weighted closure lists without specializing for the graph topology.
     */
    static constexpr unsigned closures_feature_ = 1u << 11;

    /**
     * @brief Include volume sampling when the graph contains a scattering closure.
     */
    static constexpr unsigned volume_scatter_feature_ = 1u << 12;

    /**
     * @brief Include AO and Raycast traversal with a shared per-draw object lookup.
     */
    static constexpr unsigned occlusion_feature_ = 1u << 13;

    /**
     * @brief Union of the required features for this dispatch.
     */
    unsigned shader_features_{};
};

/**
 * @brief Pack a captured scene for the supported device shading kernels.
 * @param scene Prepared geometry and immutable material data.
 * @param stop Cancellation during packing.
 * @param backend Execution backend whose material encoding is required.
 * @param unsupported Diagnostic on the first unsupported scene feature, if any.
 * @param textureLimit Maximum indexed path images, zero for packed storage.
 * @return Device inputs, or an empty value when the device cannot represent a feature.
 */
[[nodiscard]] std::optional<TraceDeviceScene> PackTraceDeviceScene(
    const TraceScene& scene,
    TraceStopToken    stop,
    TraceBackend      backend,
    std::string_view& unsupported,
    unsigned          textureLimit = 0);

/**
 * @brief Measure or upload the packed path inputs and immutable GGX grids.
 * @param scene Captured device records borrowed for this call.
 * @param destination Empty to query the size, or writable mapped storage.
 * @return Total storage requirement in bytes.
 * @throws std::length_error If offsets overflow or the supplied destination is too small.
 */
std::size_t PackTraceDeviceStorage(
    const TraceDeviceScene& scene,
    std::span<std::byte>    destination = {});

/**
 * @brief Add readback of premultiplied sample sums to the progressive frame.
 * @param tile First pixel of the tile in the frame.
 * @param extent Cropped tile dimensions.
 * @param frameWidth Full image row stride, in pixels.
 * @param sums Top-down contiguous tile readback.
 * @param pixels Full-frame accumulation target.
 */
void AccumulateTraceDeviceTile(
    std::size_t      tile,
    PixelSize        extent,
    unsigned         frameWidth,
    const glm::vec4* sums,
    std::span<Color> pixels);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_DEVICE_SCENE_H
