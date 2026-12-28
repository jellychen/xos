/**
 * @file variable-band.h
 * @brief Fits a variable-radius band on two planar supports.
 * @details Adapted from SMLib SmCircularCrossSectionFSG. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_BAND_H
#define TS_SOLID_BLEND_VARIABLE_BAND_H

#include "variable-trace.h"
#include "solid/curve/curve.h"
#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

struct VariableChart;

/**
 * @brief Traces a band in the frame of its two unit contacts.
 * @param law Complete chain law.
 * @param section Unit contact section.
 * @param a Start of the physical edge.
 * @param b End of the physical edge.
 * @param metric Squared center offset per unit radius.
 * @param width Common support width.
 * @param normalized Whether support parameters span a unit square.
 * @param edge Parameter interval of this edge.
 * @param cumulative Whether to accumulate spans after each reversal.
 * @param capStep Test initial offset residuals and clipped outward trials at physical endpoints.
 * @return Balanced stations or an empty trace on failure.
 */
[[nodiscard]] std::vector<VariableStation> TraceVariableBand(
    const Curve&              law,
    const Curve&              section,
    glm::dvec3                a,
    glm::dvec3                b,
    double                    metric,
    double                    width,
    bool                      normalized,
    std::optional<glm::dvec2> edge,
    bool                      cumulative,
    bool                      capStep = false);

/**
 * @brief Fits a band without re-solving contacts after the common width is known.
 * @param trace Balanced stations in the physical frame.
 * @param section Shared unit section.
 * @param a Start of the edge.
 * @param b End of the edge.
 * @param range Parameter interval assigned to the band.
 * @param chart Optional untrimmed integration chart.
 * @return Bounded band or an empty handle on failure.
 */
[[nodiscard]] Surface FitVariableBand(
    std::span<const VariableStation> trace,
    const Curve&                     section,
    glm::dvec3                       a,
    glm::dvec3                       b,
    glm::dvec2                       range,
    VariableChart*                   chart);

/**
 * @brief Fits a traced rail pair and a family of interpolated circular sections.
 * @param law Radius profile ordered along the physical spine.
 * @param section Unit section relative to the spine.
 * @param a Start point of the spine.
 * @param b End point of the spine.
 * @param metric Squared distance of the unit-radius center from the spine.
 * @param width Shared support width in radius units.
 * @param normalized Whether support UVs use a unit square.
 * @param edge Optional interval of the full law assigned to this edge.
 * @param chart Optional storage for the outward integration chart before trimming.
 * @param cumulative Rebuild trace parameters at each change of traversal direction.
 * @return Clamped tensor band over the assigned interval, or a failure handle.
 */
[[nodiscard]] Surface VariableBand(
    const Curve&              law,
    const Curve&              section,
    glm::dvec3                a,
    glm::dvec3                b,
    double                    metric,
    double                    width,
    bool                      normalized = false,
    std::optional<glm::dvec2> edge       = {},
    VariableChart*            chart      = nullptr,
    bool                      cumulative = false);

}

#endif
