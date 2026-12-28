/**
 * @file sheet-route.h
 * @brief Checks transverse translations and bisected path corners before building swept topology.
 */

#ifndef TS_SOLID_HELD_SHEET_ROUTE_H
#define TS_SOLID_HELD_SHEET_ROUTE_H

#include "sheet-rail.h"
#include "sweep-profile.h"
#include "solid/construct/path-station.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Temporary transport and clearance certificates shared across sketch chains.
 */
struct SheetRoute {
    /**
     * @brief Placed trajectory for translations or absolute section transforms for mitres.
     */
    std::vector<SheetRail>  rails_;
    std::vector<glm::dmat4> maps_;

    /**
     * @brief Model uncertainty, chord budget and maximum stretch of a source section.
     */
    double tolerance_ = 0., limit_ = 0., stretch_ = 1.;
    bool   follow_ = false;

    /**
     * @brief Validates the joint sequence and separates the swept chains.
     * @param profile Lifted sketch with endpoint residuals.
     * @param path Spatial spans in traversal order.
     * @param frame Supported transport mode.
     * @return True if the geometry admits regular disjoint strips.
     */
    [[nodiscard]] bool Read(SweepProfile& profile, std::span<const Curve> path, SweepFrame frame);

    /**
     * @brief Builds an exact wall trimmed at both mitre stations.
     * @param curve Original sketch edge.
     * @param span Path index.
     * @return Rational wall with travel in U or an empty handle.
     */
    [[nodiscard]] Surface Mitre(const Curve& curve, std::size_t span) const;

private:

    /**
     * @brief Computes a common plane and station map at every bend.
     * @param profile Oriented input curves.
     * @param path Connected straight lines.
     * @return True when every span has positive axial width and nonadjacent spans are separate.
     */
    [[nodiscard]] bool Corners(const SweepProfile& profile, std::span<const Curve> path);
};

}

#endif
