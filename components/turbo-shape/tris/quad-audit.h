/**
 * @file quad-audit.h
 * @brief Checks the projected quad mesh against the full-resolution input.
 */

#ifndef TS_TRIS_QUAD_AUDIT_H
#define TS_TRIS_QUAD_AUDIT_H

#include "quad-field.h"
#include "quad-report.h"

#include "bvh/triangle-projector.h"
#include "soup/soup.h"

#include <optional>

namespace XOS::TS::Detail::Grid {
/**
 * @brief Selects publication diagonals for previously validated cell indices.
 * @param points Current coordinates.
 * @param ids Four cyclic indices per face.
 * @param triangles Storage for six indices per face.
 * @return False if any quad cannot be split into two triangles.
 */
[[nodiscard]] bool TriangulateCells(
    std::span<const glm::vec3> points,
    std::span<const Index>     ids,
    std::span<Index>           triangles);

/**
 * @brief Stores independent shape measurements in input units.
 */
struct SurfaceError {
    /**
     * @brief Peak missing shape, peak extra shape and area-weighted two-sided RMS.
     */
    double source_ = 0, result_ = 0, rms_ = 0;
};

/**
 * @brief Resamples an audited output on a denser triangular lattice.
 * @param original Unreduced reference triangles.
 * @param source Reference projection index.
 * @param mesh Audited, closed quad layout in publication precision.
 * @return Directed peak distances and area-weighted RMS, or no value for an invalid split.
 */
[[nodiscard]] std::optional<SurfaceError>
MeasureDense(const Field& original, const TriangleProjector& source, const Soup& mesh);

/**
 * @brief Measures cell quality before expensive two-sided projection.
 * @param soup Four-corner cells with validated vertex indices.
 * @param report Empty record for the new measurements.
 * @return Whether all corners remain positively oriented.
 */
[[nodiscard]] bool MeasureCells(const Soup& soup, QuadReport& report);

/**
 * @brief Offsets each fitted shell in its own normal direction to recover lost volume.
 * @param original Oriented reference surface.
 * @param mesh Independently owned candidate, still subject to the full audit.
 * @param locked Vertices that must remain fixed, or an empty span for full mobility.
 * @return Whether the correction could be computed on every shell.
 */
[[nodiscard]] bool
RestoreShellVolumes(const Field& original, Soup& mesh, std::span<const unsigned char> locked = {});

/**
 * @brief Measures geometric deviation, protected edges, topology and quad regularity.
 * @param original Original oriented graph before any simplification.
 * @param source Acceleration structure borrowing the original positions.
 * @param soup Complete candidate in its final precision.
 * @param closed Require watertight incidence on every shell.
 * @param volumeLimit Maximum allowed relative volume change of each shell.
 * @param report Limits initialized by the caller and measurements returned by the audit.
 * @param rms Optional two-sided, area-weighted error for comparing fixed layouts.
 * @return True only for a verified all-quad approximation.
 */
[[nodiscard]] bool Audit(
    const Field&             original,
    const TriangleProjector& source,
    const Soup&              soup,
    bool                     closed,
    double                   volumeLimit,
    QuadReport&              report,
    double*                  rms = nullptr);

}

#endif
