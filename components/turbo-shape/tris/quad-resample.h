/**
 * @file quad-resample.h
 * @brief Converts integer quad patches to a shared vertex grid on the source surface.
 */

#ifndef TS_TRIS_QUAD_RESAMPLE_H
#define TS_TRIS_QUAD_RESAMPLE_H

#include "quad-field.h"
#include "bvh/triangle-projector.h"

#include <memory>

namespace XOS::TS {
class Soup;

namespace Detail::Grid {

/**
 * @brief Measures the bending of opposite edges in four-way vertex fans.
 * @param mesh Closed, audited all-quad mesh.
 * @return Mean squared intrinsic change of direction, or infinity if no fan is regular.
 */
[[nodiscard]] double TrackBending(const Soup& mesh);

/**
 * @brief Partitions each original triangle with welded side midpoints and a barycenter.
 * @param original Oriented closed input with intact twin offsets.
 * @param bound Conservative floating-point displacement bound for the complete surface.
 * @return Ready-to-audit quad soup, or null on an unrepresentable index range.
 */
[[nodiscard]] std::shared_ptr<Soup> PreserveTriangles(const Field& original, double& bound);

/**
 * @brief Reconstructs a band of parallel edge loops and two square caps.
 * @param field Unconstrained closed input.
 * @param source Full-resolution triangle projector.
 * @param limit Total face budget for the chart.
 * @param density Circumferential sampling multiplier.
 * @param domain Shared lattice positions referenced by the result.
 * @return Oriented quads, empty for incompatible connectivity.
 */
[[nodiscard]] std::vector<Quad> ProfileGrid(
    const Field&             field,
    const TriangleProjector& source,
    size_t                   limit,
    double                   density,
    Field&                   domain);

/**
 * @brief Compensates for small volume drift before checking every component.
 * @param source Full-resolution reference shell.
 * @param output Candidate grid before its final audit.
 * @param limit Maximum admissible fractional change of length.
 */
void MatchSignedVolume(const TriangleProjector& source, Soup& output, double limit = .01);

/**
 * @brief Builds a shared six-chart grid on smooth, nearly ellipsoidal closed shells.
 * @param field Input mesh with prepared crease constraints.
 * @param source Original triangle projector.
 * @param limit Maximum total number of cells.
 * @param domain Output positions shared by adjacent charts.
 * @return Oriented cells, or none when the radial parameterization is unsuitable.
 */
[[nodiscard]] std::vector<Quad>
RadialGrid(const Field& field, const TriangleProjector& source, size_t limit, Field& domain);

/**
 * @brief Builds a translation-periodic grid without requiring planar source contours.
 * @param field Closed oriented triangle graph with no feature locks.
 * @param limit Maximum number of output cells.
 * @param variation Edge length variation of a previous layout, or one without a seed.
 * @param domain Shared positions of the extracted integer grid.
 * @return A complete regular lattice, or none if no suitable parameterization exists.
 */
[[nodiscard]] std::vector<Quad>
CoverGrid(const Field& field, size_t limit, double variation, Field& domain);

/**
 * @brief Aligns unequal planar cross sections and closes each periodic component.
 * @param field Oriented source triangles and adjacency.
 * @param source Projection tree on the original surface.
 * @param limit Maximum number of quads shared by the components.
 * @param domain Reduced grid points shared across the periodic seams.
 * @return A complete set of periodic cells or none on an incompatible input.
 */
[[nodiscard]] std::vector<Quad>
ContourGrid(const Field& field, const TriangleProjector& source, size_t limit, Field& domain);

/**
 * @brief Reduces a smooth grid with two independent closed edge directions.
 * @param field Recovered source positions and feature constraints.
 * @param patches Complete quad tiling before reducing the sampling rate.
 * @param source Original triangle projector.
 * @param limit Maximum requested number of cells.
 * @param reduced Whether strongly reduced scans need extra angular samples.
 * @param domain Output vertices shared across both periodic seams.
 * @return A coarser periodic lattice or no cells for an incompatible layout.
 */
[[nodiscard]] std::vector<Quad> PeriodicGrid(
    const Field&             field,
    std::span<const Quad>    patches,
    const TriangleProjector& source,
    size_t                   limit,
    bool                     reduced,
    Field&                   domain);

/**
 * @brief Realigns a closed, unconstrained scan by rotating edges and fitting the new rings.
 * @param samples Original scan vertices for bidirectional fitting.
 * @param source Original projection tree.
 * @param baseline Verified shape retained for comparison and rollback.
 * @param strips Whether to optimize triples of adjoining faces and straighten their tracks.
 * @return Independently owned grid for the final audit, or null when unchanged.
 */
[[nodiscard]] std::shared_ptr<Soup> Reflow(
    std::span<const glm::vec3> samples,
    const TriangleProjector&   source,
    const Soup&                baseline,
    bool                       strips = false);

/**
 * @brief Assigns consistent integer lengths and projects the lattice back to the input.
 * @param source Projection tree borrowing the original triangle buffers.
 * @param field Coordinates and local lattice spacing.
 * @param patches Oriented four-sided domains.
 * @param sharp Whether to keep crease samples fixed.
 * @param boundary Whether to keep open boundaries fixed.
 * @param regular Whether the patch coordinates should bypass relaxation.
 * @param limit Maximum cell count shared across all patch tracks.
 * @param samples Source vertices for bidirectional fitting of strongly reduced scans.
 * @param profile Whether a two-cap profile needs signed volume compensation.
 * @return Newly owned quad soup, or null for unrepresentable output.
 */
[[nodiscard]] std::shared_ptr<Soup> Resample(
    const TriangleProjector&   source,
    const Field&               field,
    std::span<const Quad>      patches,
    bool                       sharp,
    bool                       boundary,
    bool                       regular,
    size_t                     limit,
    std::span<const glm::vec3> samples = {},
    bool                       profile = false);

}
}

#endif
