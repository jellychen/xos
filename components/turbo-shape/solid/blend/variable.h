/**
 * @file variable.h
 * @brief Constructs a straight variable-radius band and its shared trims.
 * @details Adapted from SMLib SmVariableRadiusFS and SmCircularCrossSectionFSG. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_H
#define TS_SOLID_BLEND_VARIABLE_H

#include "radius-spline.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Selects the original analytic rail or one of the two traced planar charts.
 */
enum class VariableFit {
    /**
     * @brief Use the radius spline directly as the longitudinal basis.
     */
    ANALYTIC,
    /**
     * @brief Trace on support planes whose two coordinates are physical lengths.
     */
    PHYSICAL,
    /**
     * @brief Trace on swept supports whose axial and transverse intervals are normalized.
     */
    NORMALIZED,
    /**
     * @brief Trace normalized rails and march the two orthogonal terminal caps independently.
     */
    TRACED_CAPS,
    /**
     * @brief Project the traced cap edges back onto the fitted bands for UV integration.
     */
    PROJECTED_CAPS,
    /**
     * @brief Experimental projected caps with cumulative reversal before and after extension.
     */
    BIDIRECTIONAL_CAPS,
    /**
     * @brief Experimental bidirectional fit using compatible measured section sizes.
     */
    CONTACT_SECTIONS
};

namespace Detail {

using XOS::TS::Solid::VariableFit;

/**
 * @brief Builds one open convex chain between planar supports and transverse end caps.
 * @param shell Checked source shell, borrowed for this operation.
 * @param selected Distinct physical edge indices in arbitrary order.
 * @param start Finite point defining which chain endpoint carries the first radius.
 * @param law Checked clamped law along the whole chain.
 * @return Closed candidate or a failure handle.
 */
[[nodiscard]] Body VariableBlend(
    const Boundary&           shell,
    std::span<const unsigned> selected,
    glm::dvec3                start,
    const RadiusSpline&       law);

/**
 * @brief Fits an open collinear chain in the specified support chart and validates the complete
 * shell.
 * @param shell Checked planar stock.
 * @param selected Distinct physical edges in arbitrary order, with shared contact sections.
 * @param start Starting endpoint of the trace and radius law.
 * @param law Checked clamped law in trace order.
 * @param fit Rail construction and support chart.
 * @return Checked closed candidate or a failure handle. Tracing never falls back to another fit.
 */
[[nodiscard]] Body VariableBlend(
    const Boundary&           shell,
    std::span<const unsigned> selected,
    glm::dvec3                start,
    const RadiusSpline&       law,
    VariableFit               fit);

}
}

#endif
