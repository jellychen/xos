/**
 * @file trace-device-attributes.h
 * @brief Optional device shading data for mapped and emissive surfaces.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DEVICE_ATTRIBUTES_H
#define NXR_RENDER_TRACER_TRACE_DEVICE_ATTRIBUTES_H

#include "trace-device-scene.h"

#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Identify draws that need more than the five fixed material vectors.
 * @param draw Captured material with immutable texture references.
 * @return Whether additional records must be uploaded.
 */
[[nodiscard]] bool NeedsTraceAttributes(const Draw& draw) noexcept;

/**
 * @brief Pack only referenced UV sets, tangent frames, texture blocks and mesh lights.
 * @param scene Prepared world-space triangles.
 * @param draws Root draws followed by the independent lobes of layered surfaces.
 * @param packed Destination, including already allocated material records.
 * @param first First free vector after normals and optional vertex colors.
 * @param stop Cancellation checked during attribute and texture copies.
 * @param textureLimit Device binding capacity. Zero selects inline texels.
 * @return False on cancellation or unsupported texture format or size.
 */
[[nodiscard]] bool PackTraceAttributes(
    const TraceScene&     scene,
    std::span<const Draw> draws,
    TraceDeviceScene&     packed,
    std::size_t           first,
    TraceStopToken        stop,
    unsigned              textureLimit = 0);

}  // namespace XOS::Nerion::Detail

#endif
