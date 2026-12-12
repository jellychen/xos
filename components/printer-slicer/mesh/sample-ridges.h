/**
 * @file
 * @brief Samples elevated mesh edges with material rising on both sides.
 */

#ifndef PRINTER_SLICER_MESH_SAMPLE_RIDGES_H
#define PRINTER_SLICER_MESH_SAMPLE_RIDGES_H

#include "../slice-error.h"
#include "../stop-token.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>
#include <glm/vec3.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Samples connected ridges by arc length so face subdivision does not increase contact
 * loads.
 * @param edges Candidate ridge edges with welded vertex indices.
 * @param vertices Positions in local coordinates.
 * @param pitch Maximum contact spacing along a ridge.
 * @param stop Cancellation token.
 * @param points Destination for independent mesh contact sites.
 * @return Failure or NONE.
 */
[[nodiscard]] SliceError SampleRidges(
    std::span<const std::array<std::uint32_t, 2>> edges,
    std::span<const glm::dvec3>                   vertices,
    double                                        pitch,
    StopToken                                     stop,
    std::vector<glm::dvec3>&                      points);

}

#endif
