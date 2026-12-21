/**
 * @file trim-band.h
 * @brief Binds a trimmed circular fillet to two subarcs and two fitted rails.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TRIM_BAND_H
#define TS_SOLID_TOPO_TRIM_BAND_H

#include "solid/surface/surface.h"
#include "solid/surface/trim-curve.h"

#include <array>

namespace XOS::TS::Solid {
struct Boundary;
struct TrimGeometry;

namespace Detail {
/**
 * @brief Outward quarter-circle meridian with longitude along native U.
 */
struct TrimBand {
    /**
     * @brief Axis frame at the wide rim, major radius and signed axial rise.
     */
    PlaneForm frame_;
    double    radius_, rise_;

    /**
     * @brief Uses in order of minimum V, maximum V, minimum U and maximum U.
     */
    std::array<unsigned, 4>                 uses_;
    std::array<std::optional<TrimCurve>, 2> rails_;

    /**
     * @brief Evaluates the native trim at a spatial edge parameter.
     * @param net Circular tensor.
     * @param side Boundary role.
     * @param edge Spatial curve.
     * @param t Increasing edge parameter.
     * @return Native UV on the corresponding rim or fitted rail.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    Point(const Tensor& net, unsigned side, const Curve& edge, double t) const noexcept;

    /**
     * @brief Checks a reconstructed chart including every interior fit control.
     * @param other Chart rebuilt from the same incidence.
     * @return Whether both describe the same native paths.
     */
    [[nodiscard]] bool Matches(const TrimBand& other) const noexcept;
};

/**
 * @brief Verifies that a small endpoint mismatch belongs to a shared fillet corner.
 * @param shell Candidate with fitted rails.
 * @param pair Uses of the spatial rim.
 * @param vertex Topological endpoint.
 * @param gap Distance from the trimmed arc.
 * @return True only at a plane, band and cylindrical profile junction.
 */
[[nodiscard]] bool
BandCorner(const Boundary& shell, glm::uvec2 pair, unsigned vertex, double gap) noexcept;

/**
 * @brief Certifies supported circular trims before their neighboring cylinders are bound.
 * @param shell Candidate shell.
 * @param g Writable geometry.
 * @param face Tensor support.
 * @param resolution Positional rounding allowance.
 * @return True for an ordinary patch or a fully bound band.
 */
[[nodiscard]] bool PrepareBand(Boundary& shell, TrimGeometry& g, unsigned face, double resolution);
}
}

#endif
