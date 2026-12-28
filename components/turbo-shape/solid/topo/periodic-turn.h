/**
 * @file periodic-turn.h
 * @brief Preserves circular loops and paired parameter seams of edited full turns.
 * @details Modelled on the periodic topology of SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_PERIODIC_TURN_H
#define TS_SOLID_TOPO_PERIODIC_TURN_H

#include "body.h"
#include "rotation-axis.h"

#include <vector>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Owns a complete periodic sweep or the directed trims of a traced cylinder.
 * @details Only kernel-generated complete turns and traced chamfers are accepted. A copied
 * incidence must reproduce the entire generating boundary before allowing circular loops.
 */
class PeriodicTurn {
public:

    /**
     * @brief Turns a closed chain of meridian curves about its axis.
     * @param profile Connected section including any straight axis interval.
     * @param axis Directed axis in model coordinates.
     * @return Periodic solid or an invalid handle if the charts do not close.
     */
    [[nodiscard]] static Body Create(std::span<const Curve> profile, const RotationAxis& axis);

    /**
     * @brief Turns a closed linear section through a full revolution.
     * @param profile Radius and height pairs.
     * @param base Starting meridian and origin.
     * @return Periodic solid or an invalid handle on failure.
     */
    [[nodiscard]] static Body Create(std::span<const glm::dvec2> profile, const PlaneForm& base);

    /**
     * @brief Sews traced circular chamfers on a cylinder in its local frame.
     * @param radius Stock radius.
     * @param height Positive axial length.
     * @param lower Setback at zero, or zero to keep the base.
     * @param upper Setback at height, or zero to keep the top.
     * @return Independent candidate only after checking the complete contact rails.
     */
    [[nodiscard]] static Body Chamfer(double radius, double height, double lower, double upper);

    /**
     * @brief Joins selected pairs of semicircular walls on a verified extrusion.
     * @param charts Validated split patches with both planar caps first.
     * @param pairs Ordered first face of each circular pair.
     * @return Closed mixed-profile boundary or an invalid handle.
     */
    [[nodiscard]] static Body JoinProfile(Body charts, std::span<const std::uint32_t> pairs);

    /**
     * @brief Maps a mixed extrusion's source chart to its merged face.
     * @param chart Face index of Charts().
     * @return Native face or no value outside a mixed full-circle profile.
     */
    [[nodiscard]] std::optional<std::uint32_t> ProfileFace(std::uint32_t chart) const noexcept;

    /**
     * @brief Borrows the exact directed trim curves of a traced cylinder.
     * @return One UV curve per edge use, empty for regular sector sweeps.
     */
    [[nodiscard]] std::span<const Curve> Trims() const noexcept {
        return trims_;
    }

    /**
     * @brief Verifies the original circular boundaries and opposite parameter seams.
     * @param shell Candidate incidence with immutable supports.
     * @return True for an exact match to the generating sweep.
     */
    [[nodiscard]] bool Matches(const Boundary& shell) const;

    /**
     * @brief Reconstructs a detached periodic shell from the immutable construction data.
     * @return Independent incidence and newly constructed surfaces.
     */
    [[nodiscard]] Body Rebuild() const;

    /**
     * @brief Borrows the regular chart representation for STEP exchange.
     * @return Sectorized body, empty for traced chamfers without exchange charts.
     */
    [[nodiscard]] const Body& Charts() const noexcept {
        return charts_;
    }

    /**
     * @brief Packs the verified sectors with periodic face labels and normalized UVs.
     * @param tolerance Maximum chord error in model units.
     * @param origin Render origin.
     * @return Welded mesh or an explicit mesh failure.
     */
    [[nodiscard]] RenderMesh Mesh(double tolerance, const glm::dvec3& origin) const;

private:

    friend class BodyMotion;

    /**
     * @brief Retains a verified full turn without a reference cycle.
     * @param charts Validated sectors.
     * @param owner Native output used to recognize unchanged snapshots.
     */
    PeriodicTurn(Body charts, const std::shared_ptr<BodyData>& owner)
        : charts_(std::move(charts)), owner_(owner) {
    }

    /**
     * @brief Assembles each complete cycle of adjacent charts into a single support.
     * @param charts Internally generated meridian sweep.
     * @param pairs Selected pairs of adjacent wall charts for a mixed profile.
     * @return Independent closed periodic shell.
     */
    [[nodiscard]] static Body Join(Body charts, std::span<const std::uint32_t> pairs = {});

    /**
     * @brief Samples the exact shared rings at common polar angles.
     * @param shell Verified chamfer boundary.
     * @param tolerance World error budget.
     * @param origin Render origin.
     * @return Welded and checked display shell.
     */
    [[nodiscard]] RenderMesh
    RimMesh(const Boundary& shell, double tolerance, const glm::dvec3& origin) const;

    /**
     * @brief Immutable tessellation charts and a weak link to the original record.
     */
    Body                          charts_;
    std::weak_ptr<const BodyData> owner_;

    /**
     * @brief First half-wall indices of complete circles in a mixed extrusion.
     */
    std::vector<std::uint32_t> pairs_;

    /**
     * @brief Local stock dimensions, two setbacks and directed native UV trims.
     */
    glm::dvec4         stock_{};
    std::vector<Curve> trims_;
};
}

#endif
