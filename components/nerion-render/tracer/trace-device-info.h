/**
 * @file trace-device-info.h
 * @brief Runtime metadata and selector for a path-tracing device.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DEVICE_INFO_H
#define NXR_RENDER_TRACER_TRACE_DEVICE_INFO_H

#include "trace-backend.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Nerion {

/**
 * @brief Device class reported by the selected platform backend.
 */
enum class TraceDeviceType {
    /**
     * @brief CPU or GPU class was not reported by the backend.
     */
    UNKNOWN,
    /**
     * @brief Host CPU.
     */
    CPU,
    /**
     * @brief GPU integrated with the host processor.
     */
    INTEGRATED_GPU,
    /**
     * @brief Discrete GPU, including external graphics hardware.
     */
    DISCRETE_GPU,
    /**
     * @brief GPU presented by a virtual machine or graphics virtualization layer.
     */
    VIRTUAL_GPU,
};

/**
 * @brief Descriptor of a device usable by one explicit tracer backend.
 */
struct TraceDeviceInfo {
    /**
     * @brief Backend and its local enumeration index. Pass the pair to TraceOptions to select it.
     */
    TraceBackend backend_{TraceBackend::CPU};
    unsigned     index_{};

    /**
     * @brief Runtime device name and reported hardware class.
     */
    std::string     name_;
    TraceDeviceType type_{TraceDeviceType::UNKNOWN};

    /**
     * @brief Vendor and device identifiers when reported. Zero means unknown.
     */
    std::uint32_t vendor_id_{}, device_id_{};

    /**
     * @brief Dedicated or device-local memory in bytes, or zero if it cannot be reported.
     */
    std::uint64_t device_memory_bytes_{};

    /**
     * @brief Whether the runtime can identify dedicated ray-tracing hardware.
     * @details An empty value means the driver exposes no separate hardware indicator.
     */
    std::optional<bool> hardware_ray_tracing_;

    /**
     * @brief Stable physical adapter identifiers shared with external GPU filters.
     * @details Backend ordinals are not interchangeable. Prefer the UUID, then the
     *          Windows LUID when the driver cannot expose a cross-API UUID.
     */
    std::optional<std::array<std::uint8_t, 16>> uuid_;
    std::optional<std::array<std::uint8_t, 8>>  luid_;

    /**
     * @brief Maximum independently indexed path textures. Zero selects packed texels.
     */
    unsigned bindless_texture_limit_{};
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_DEVICE_INFO_H
