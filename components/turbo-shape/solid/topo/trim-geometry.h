/**
 * @file trim-geometry.h
 * @brief Stores exact tensor faces, shared splines and the parameterization of each edge use.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TRIM_GEOMETRY_H
#define TS_SOLID_TOPO_TRIM_GEOMETRY_H

#include "trim-band.h"
#include "solid/curve/parameter-map.h"
#include "solid/surface/surface.h"

#include <cstdint>
#include <memory>

namespace XOS::TS::Solid {

namespace Detail {
struct BallForm;
class PeriodicTurn;
}

/**
 * @brief Immutable geometry tables accompanying the incidence of a curved shell.
 * @details The tables follow the indices of Boundary. Planar-only bodies retain no tables.
 */
struct TrimGeometry {
    /**
     * @brief Original primitive retained for exact seam checks on a two-pole shell.
     */
    std::shared_ptr<const Detail::BallForm> ball_;

    /**
     * @brief One support per face. The orientation flag reverses its native normal.
     */
    std::vector<Surface>       surfaces_;
    std::vector<unsigned char> reversed_;

    /**
     * @brief Optional per-face circular bands with fitted rails. Empty for ordinary shells.
     */
    std::vector<std::shared_ptr<const Detail::TrimBand>> bands_;

    /**
     * @brief Looks up a fitted chart without allocating for other faces.
     * @param face Face index.
     * @return Immutable chart when the face uses a band.
     */
    [[nodiscard]] const Detail::TrimBand* Band(std::size_t face) const noexcept {
        return face < bands_.size() ? bands_[face].get() : nullptr;
    }

    /**
     * @brief One spatial definition per edge. An absent curve denotes a linear segment.
     */
    std::vector<std::optional<Curve>> curves_;

    /**
     * @brief Per-use parameter maps from increasing edge parameter to surface coordinate.
     * Sides 0 and 1 run along U at minimum or maximum V, 2 and 3 along V at minimum
     * or maximum U. For trimmed axial walls the map records angular or height
     * stations at knots. TrimPoint projects the original curve between stations.
     * Band maps store normalized edge fractions. Planar uses carry side 4. A profiled cylinder has
     * a circular base (5), angular segments (6) and generators (7), projected from spatial edges.
     * Traced periodic uses (8) store their directed curves in turn_ and retain
     * only the certified gap in the parameter map.
     */
    std::vector<ParameterMap>  maps_;
    std::vector<unsigned char> sides_;

    /**
     * @brief Transverse UV coordinate at the two limits of the increasing side coordinate.
     * They agree on an iso-curve and may differ after a small endpoint repair near a pole.
     */
    std::vector<glm::dvec2> transverse_;

    /**
     * @brief Per-edge geometric tolerance and face-independent upper gap in model units.
     */
    std::vector<double> tolerances_;
    double              gap_ = 0.;

    /**
     * @brief Largest declared input uncertainty in millimeters for re-export only.
     */
    double uncertainty_ = 0.;

    /**
     * @brief Verified complete turn with one circular edge per meridian junction.
     */
    std::shared_ptr<const Detail::PeriodicTurn> turn_;
};

}

#endif
