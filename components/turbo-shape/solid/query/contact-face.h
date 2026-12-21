/**
 * @file contact-face.h
 * @brief Retains the planar trim frame used for face moments and flush contacts.
 * @details Adapted from SolidCore flush_contact.rs. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_CONTACT_FACE_H
#define TS_SOLID_QUERY_CONTACT_FACE_H

#include "body-query.h"
#include "face-index.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief A bounded plane with a right-handed frame and oriented spatial edge uses.
 */
struct ContactFace {
    /**
     * @brief Source snapshot and native face number.
     */
    const FaceIndex& index_;
    std::size_t      face_;

    /**
     * @brief Orthonormal axes and outward normal.
     */
    PlaneForm  frame_;
    glm::dvec3 normal_;

    /**
     * @brief Cartesian bounds and plane coordinates of the trim enclosure.
     */
    FaceBox    box_;
    glm::dvec2 low_, high_;

    /**
     * @brief Reads a planar support and bounds its oriented edge curves.
     * @param query Snapshot exposing the face.
     * @param index Associated immutable face index.
     * @param face Native face number.
     * @return Prepared face or no value for an unknown or nonplanar support.
     */
    [[nodiscard]] static std::optional<ContactFace>
    Read(const BodyQuery& query, const FaceIndex& index, std::size_t face);

    /**
     * @brief Resolves Cartesian positions relative to the support origin.
     * @param p World position.
     * @return Coordinates along the two frame directions.
     */
    [[nodiscard]] glm::dvec2 UV(glm::dvec3 p) const noexcept {
        const auto delta = p - frame_.origin_;
        return {glm::dot(delta, frame_.du_), glm::dot(delta, frame_.dv_)};
    }

    /**
     * @brief Reads the stored curve for a use, if present.
     * @param use Directed trim edge.
     * @return Borrowed native spline or null for a segment.
     */
    [[nodiscard]] const Curve* Spline(const EdgeUse& use) const noexcept {
        const auto& geometry = index_.body_.Shell().geometry_;
        return geometry && geometry->curves_[use.edge_] ? &*geometry->curves_[use.edge_] : nullptr;
    }

    /**
     * @brief Integrates area and first moments relative to the box midpoint.
     * @return Area and centroid or no value when integration fails.
     */
    [[nodiscard]] std::optional<std::pair<double, glm::dvec3>> Properties() const;

    /**
     * @brief Classifies a projected position against the open face interior.
     * @param p World position in the contact plane.
     * @return Interior classification, absent on an unresolved trim.
     */
    [[nodiscard]] std::optional<bool> Interior(glm::dvec3 p) const;

    /**
     * @brief Collects crossings on a line of constant U or V.
     * @param fixed Fixed coordinate index, zero for U and one for V.
     * @param level Line coordinate.
     * @param cuts Output coordinates on the free axis.
     * @return True for a resolved slice.
     */
    [[nodiscard]] bool Slice(unsigned fixed, double level, std::vector<double>& cuts) const;
};

}

#endif
