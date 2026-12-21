/**
 * @file region-contact.h
 * @brief Classifies shared boundaries of material regions in a retained record.
 * @details C++20 adaptation of SolidCore cad-values brep/part.rs. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_REGION_CONTACT_H
#define TS_SOLID_TOPO_REGION_CONTACT_H

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

class Body;
class Topology;

/**
 * @brief Strongest shared boundary, in increasing dimension.
 */
enum class ContactKind {
    /**
     * @brief Exact vertex copy or shared vertex.
     */
    VERTEX,
    /**
     * @brief Shared edge or matching oriented curve and interval.
     */
    EDGE,
    /**
     * @brief Both regions refer to the same face.
     */
    FACE
};

/**
 * @brief One unordered pair returned by RegionContacts in ascending order.
 */
struct RegionContact {
    /**
     * @brief Positions among material regions, skipping the exterior and cavities.
     */
    std::array<std::size_t, 2> regions_;

    /**
     * @brief Highest dimension shared by these regions.
     */
    ContactKind kind_;
};

/**
 * @brief Finds shared record boundaries without welding or intersection tests.
 * @param topology Numbered regions, shells and incidence.
 * @param points Coordinates in canonical vertex order.
 * @param intervals Directed parameter ranges in canonical edge order.
 * @param sameCurve Exact equivalence of both the named curve and optional NURBS form
 * for two canonical edge indices. Called only for distinct candidate copies.
 * @return Sorted contacts or no value for incomplete geometry tables or a missing comparator.
 */
[[nodiscard]] std::optional<std::vector<RegionContact>> RegionContacts(
    const Topology&                                          topology,
    std::span<const glm::dvec3>                              points,
    std::span<const glm::dvec2>                              intervals,
    const std::function<bool(std::uint32_t, std::uint32_t)>& sameCurve);

/**
 * @brief Finds exact vertex and edge copies across independent closed bodies.
 * @param bodies One shell per material region in caller order. Faces have local identity.
 * @return Sorted contacts or no value if a body is invalid.
 */
[[nodiscard]] std::optional<std::vector<RegionContact>> RegionContacts(
    std::span<const Body> bodies);

}

#endif
