/**
 * @file trace-device-scene.h
 * @brief Immutable inputs for native device path integrators.
 */

#ifndef NXR_TRACER_TRACE_DEVICE_SCENE_H
#define NXR_TRACER_TRACE_DEVICE_SCENE_H

#include "trace-scene.h"

#include <glm/vec4.hpp>

#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Packed camera, surfaces and lighting consumed by the device path kernels.
 */
struct TraceDeviceScene {
    /**
     * @brief Camera, background, spherical harmonics, radiance atlas controls and GGX energy.
     */
    std::array<glm::vec4, 17 + std::tuple_size_v<TraceGgxTable>> view_;

    /**
     * @brief Normals, optional colors, UVs and texture blocks. Materials use five vectors,
     *        or seven for extended surfaces. Lights use four and faces use two.
     */
    std::vector<glm::vec4>  vertices_, materials_, lighting_;
    std::vector<glm::uvec4> faces_;

    /**
     * @brief Immutable radiance atlases and the incident sphere's equal-area CDF.
     */
    std::shared_ptr<const Texture> environment_, sky_;
    std::vector<float>             environment_cdf_;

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
     * @brief Additional material extensions. All records in a job have the same stride.
     */
    static constexpr unsigned anisotropy_feature_    = 1u << 7;
    static constexpr unsigned rough_diffuse_feature_ = 1u << 8;
    static constexpr unsigned layered_coat_feature_  = 1u << 9;
    static constexpr unsigned standard_maps_feature_ = 1u << 10;
    static constexpr unsigned extended_lobes_ = anisotropy_feature_ | rough_diffuse_feature_ |
                                             layered_coat_feature_ | standard_maps_feature_;

    /**
     * @brief Active shader features for the selected device.
     */
    unsigned shader_features_{};

    /**
     * @brief Optional exclusively leased geometry cache for synchronous device setup only.
     */
    TraceCache* cache_{};
};

/**
 * @brief Pack a captured scene for the supported device shading kernels.
 * @param scene Prepared geometry and immutable material data.
 * @param stop Cancellation during packing.
 * @param unsupported Diagnostic on the first unsupported scene feature, if any.
 * @return Device inputs, or an empty value when the device cannot represent a feature.
 */
[[nodiscard]] std::optional<TraceDeviceScene> PackTraceDeviceScene(
    const TraceScene& scene,
    TraceStopToken    stop,
    std::string_view& unsupported);

/**
 * @brief Size and serialize the storage-buffer layout used by Vulkan and WebGPU.
 * @param scene Packed immutable input.
 * @param destination Empty to return the required size, or a mapped buffer of that size.
 * @return Number of bytes occupied by the scene.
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

#endif  // NXR_TRACER_TRACE_DEVICE_SCENE_H
