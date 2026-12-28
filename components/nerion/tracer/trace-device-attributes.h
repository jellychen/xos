/**
 * @file trace-device-attributes.h
 * @brief Optional device shading data for mapped and emissive surfaces.
 */

#ifndef NXR_TRACER_TRACE_DEVICE_ATTRIBUTES_H
#define NXR_TRACER_TRACE_DEVICE_ATTRIBUTES_H

#include "trace-device-scene.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Identify draws that need more than the five fixed material vectors.
 * @param draw Captured material with immutable texture references.
 * @return Whether additional records must be uploaded.
 */
[[nodiscard]] bool NeedsTraceAttributes(const Draw& draw) noexcept;

/**
 * @brief Check for active texture multipliers on a Standard material.
 * @param draw Captured draw with its original scalar controls.
 * @return True if it needs the additional surface masks.
 */
[[nodiscard]] bool HasTraceStandardMaps(const Draw& draw) noexcept;

/**
 * @brief Pack only referenced UV sets, tangent frames, texture blocks and mesh lights.
 * @param scene Prepared world-space triangles.
 * @param packed Destination, including already allocated material records.
 * @param first First free vector after normals and optional vertex colors.
 * @param stop Cancellation checked during attribute and texture copies.
 * @param tangentBase Offset of the shared tangent plane, or zero when no map needs it.
 * @return False on cancellation or unsupported texture format or size.
 */
[[nodiscard]] bool PackTraceAttributes(
    const TraceScene& scene,
    TraceDeviceScene& packed,
    std::size_t       first,
    TraceStopToken    stop,
    std::size_t&      tangentBase);

}  // namespace XOS::Nerion::Detail

#endif
