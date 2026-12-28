/**
 * @file morph-map.h
 * @brief Internal projection and fit data shared by surface morphing.
 * @details C++20 adaptation of solidcore-deform. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_MORPH_MAP_H
#define TS_SOLID_HELD_MORPH_MAP_H

#include "morph.h"
#include "sheet-view.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief One bounded surface with its face-use orientation.
 */
struct MorphFace {
    Surface    surface_;
    glm::dvec2 min_, span_;
    bool       reversed_;
};

/**
 * @brief Planar source rectangle or straight source edge, in native parameter units.
 */
struct MorphRegion {
    PlaneForm  frame_;
    glm::dvec2 low_, high_;
};

/**
 * @brief Surface transfer specialized for a plane base and a polynomial control.
 */
struct MorphMap {
    HeldMorph  options_;
    MorphFace  base_, control_;
    glm::dvec3 direction_, grad_u_, grad_v_;
    double     surface_second_ = 0., normal_first_ = 0., normal_second_ = 0.;

    /**
     * @brief Resolves the two projections and initializes derivative bounds.
     * @param base Reference view.
     * @param from Index in the reference view.
     * @param control Destination view.
     * @param to Index in the destination view.
     * @param options Borrowed user settings.
     * @return Prepared mapping or no value for invalid references or options.
     */
    static std::optional<MorphMap> Create(
        SheetView        base,
        std::size_t      from,
        SheetView        control,
        std::size_t      to,
        const HeldMorph& options);

    /**
     * @brief Returns the exact rotation and translation for unclamped isometries.
     * @param target Source geometry to enclose.
     * @return A rigid placement or no value when a refit is required.
     */
    [[nodiscard]] std::optional<glm::dmat4> Rigid(const Body& target) const;

    /**
     * @brief Maps a world position, retaining the residual of a clamped normal projection.
     * @param p Source point.
     * @return Destination or no value on a projection miss or singular normal.
     */
    [[nodiscard]] std::optional<glm::dvec3> At(glm::dvec3 p) const;

    /**
     * @brief Calculates a rectangular map and its first partials.
     * @param source Source face rectangle or edge.
     * @param parameter Source parameters.
     * @return Mapped position and first derivatives or no value on failure.
     */
    [[nodiscard]] std::optional<SurfaceJet> Jet(const MorphRegion& source, glm::dvec2 parameter)
        const;

    /**
     * @brief Bounds the second directional differential on a projection with fixed clamp state.
     * @param source Source face rectangle or edge.
     * @return Upper bounds on UU, UV and VV derivatives, absent for unresolved clamping.
     */
    [[nodiscard]] std::optional<glm::dvec3> Curvature(const MorphRegion& source) const;
};

/**
 * @brief Interpolates and certifies a mapped face, starting at five samples per direction.
 * @param map Validated surface correspondence.
 * @param source Original planar support and trim bounds.
 * @return A certified tensor or an invalid handle.
 */
[[nodiscard]] Surface MorphPatch(const MorphMap& map, const MorphRegion& source);

/**
 * @brief Interpolates and certifies a mapped edge with fixed endpoints.
 * @param map Validated surface correspondence.
 * @param source Straight edge with V derivative zero.
 * @param start Required starting vertex.
 * @param end Required ending vertex.
 * @return A certified cubic spline or no value.
 */
[[nodiscard]] std::optional<Curve>
MorphEdge(const MorphMap& map, const MorphRegion& source, glm::dvec3 start, glm::dvec3 end);

/**
 * @brief Bounds displacement of an entire pinned edge during a partial edit.
 * @param map Validated surface correspondence.
 * @param source Undeformed shared edge.
 * @return True if it remains within the requested tolerance throughout.
 */
[[nodiscard]] bool MorphFixed(const MorphMap& map, const MorphRegion& source);

}

#endif
