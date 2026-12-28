/**
 * @file dxf-conversion.h
 * @brief Shares private path admission and encoding helpers.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_DXF_CONVERSION_H
#define TS_SOLID_IO_DXF_CONVERSION_H

#include "dxf-path.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Selects the Cartesian control polygon, copying only a conic's three stored points.
 * @param piece Borrowed noncircular piece.
 * @param buffer Scratch storage for rational quadratics.
 * @return A view valid until the inputs change.
 */
[[nodiscard]] std::span<const glm::dvec2> DxfControls(
    const SketchSegment&       piece,
    std::array<glm::dvec2, 3>& buffer) noexcept;

/**
 * @brief Tests a Cartesian point after both coordinates pass through a scalar writer.
 * @param point Source coordinates.
 * @param encode Optional decode-after-write function.
 * @return Finite written point or no value.
 */
[[nodiscard]] std::optional<glm::dvec2> DxfEncoded(glm::dvec2 point, DxfEncoding encode);

/**
 * @brief Classifies a complete chain of rational quadratics.
 * @param path Admitted closed path.
 * @return Certified complete ellipse or no match.
 */
[[nodiscard]] std::optional<EllipseArc> DxfEllipse(std::span<const SketchSegment> path) noexcept;

/**
 * @brief Certifies that a bulge preserves the original circle support.
 * @param a Departure point.
 * @param b Arrival point.
 * @param bulge Signed quarter-angle tangent.
 * @param arc Source circular support.
 * @return True only for a reconstructible support within rounding budgets.
 */
[[nodiscard]] bool
CanPackDxf(glm::dvec2 a, glm::dvec2 b, double bulge, const CircularArc& arc) noexcept;

/**
 * @brief Groups continuous line and arc runs after admission and whole-curve recognition.
 * @param path Admitted segments.
 * @param closed Allows closing a single continuous run.
 * @param options Writer precision checks.
 * @return Owned records or the original failure.
 */
[[nodiscard]] DxfResult<std::vector<DxfShape>>
DxfRuns(std::span<const SketchSegment> path, bool closed, const DxfOptions& options);

}

#endif
