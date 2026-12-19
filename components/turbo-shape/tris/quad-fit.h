/**
 * @file quad-fit.h
 * @brief Fits an existing layout to an original scan without changing the connectivity.
 */

#ifndef TS_TRIS_QUAD_FIT_H
#define TS_TRIS_QUAD_FIT_H

#include "quad-audit.h"

namespace XOS::TS::Detail::Grid {
/**
 * @brief Distributes scan residuals among the three vertices of the nearest triangle.
 * @param samples Original source samples.
 * @param radius Reference length for scale-independent weights.
 * @param fixed Optional fixed-vertex mask.
 * @param verts Current layout positions.
 * @param triangles Current triangulation of the layout.
 * @param focus Emphasize large errors near missing protrusions.
 * @param targets Per-vertex sums of weighted corrections.
 * @param weights Corresponding sums of weights.
 */
void AccumulateResiduals(
    std::span<const glm::vec3>     samples,
    double                         radius,
    std::span<const unsigned char> fixed,
    std::span<const glm::vec3>     verts,
    std::span<const Index>         triangles,
    bool                           focus,
    std::vector<Vec>&              targets,
    std::vector<double>&           weights);

/**
 * @brief Predicts coordinates for a fixed polygon graph, without publishing a mesh.
 * @param samples Source vertex coordinates.
 * @param source Projection index on the unreduced input.
 * @param layout Read-only seed positions and face rings.
 * @return Unverified coordinates for independent audit, or an empty vector on failure.
 */
[[nodiscard]] std::vector<glm::vec3> FitPositions(
    std::span<const glm::vec3> samples,
    const TriangleProjector&   source,
    const Soup&                layout);

/**
 * @brief Checks the input layout and its fitted geometry before accepting any change.
 * @param samples Reference positions in the source index.
 * @param original Complete source surface.
 * @param source Full-resolution projection index.
 * @param layout Supplied quad connectivity and independent corner attributes.
 * @param volumeLimit Maximum relative drift of any one closed shell.
 * @param report Input limits and measured quality on return.
 * @return Owned, audited quad mesh or null on failure.
 */
[[nodiscard]] std::shared_ptr<Soup> RefitLayout(
    std::span<const glm::vec3> samples,
    const Field&               original,
    const TriangleProjector&   source,
    const Soup&                layout,
    double                     volumeLimit,
    QuadReport&                report);
}

#endif
