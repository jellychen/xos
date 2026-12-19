/**
 * @file planar-shell.h
 * @brief Reuses a verified extrusion domain during fixed-topology thickness edits.
 */

#ifndef TS_SURFACE_DOCTOR_PLANAR_SHELL_H
#define TS_SURFACE_DOCTOR_PLANAR_SHELL_H

#include "surface/operator/deformation/shell-control.h"

#include <span>

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Certifies two disjoint height fields over the same inspected planar domain.
 * @details Only the owning drag session may reuse this after the topology and the
 * immutable controls have been checked. Unsupported domains need a full inspection.
 */
class PlanarShell {
public:

    /**
     * @brief Measures a clean sheet before it is replaced with its checked extrusion.
     * @param source Original clean sheet including its holes and seams.
     * @param controls One signed displacement per live source vertex.
     * @return Empty certificate unless projection and face orientation are unambiguous.
     */
    static PlanarShell Measure(
        const Mesh&                                   source,
        std::span<const DeformationOps::ShellControl> controls);

    /**
     * @brief Tests the actual rounded height ranges on both layers.
     * @param result Private position-only branch of the last accepted shell.
     * @param front Original handles on the upper layer.
     * @param back Original handles on the lower layer.
     * @return True only if separation and all geometric margins are proven.
     */
    [[nodiscard]] bool Covers(
        const Mesh&                                   result,
        std::span<const DeformationOps::ShellControl> front,
        std::span<const DeformationOps::ShellControl> back) const;

private:

    /**
     * @brief Coordinate perpendicular to the shared plane, or negative if unavailable.
     */
    int axis_ = -1;

    /**
     * @brief Direction of the outward face normals along the selected coordinate.
     */
    double sign_ = 1;

    /**
     * @brief Projected bounding diagonal and lower bound on local feature size.
     */
    double span_    = 0;
    double feature_ = 0;
};

}

#endif
