/**
 * @file sweep-profile.h
 * @brief Prepares exact line and arc chains of straight extrusions for distance queries.
 * @details Uses the checked SolidCore tensor and SMLib circle representation. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_SWEEP_PROFILE_H
#define TS_SOLID_QUERY_SWEEP_PROFILE_H

#include "classified-point.h"
#include "solid/topo/body.h"

#include <tuple>

namespace XOS::TS::Solid::Detail {

/**
 * @brief One segment or circular span shorter than a half turn on the first cap.
 */
struct SweepSpan {
    /**
     * @brief Arc endpoints, center, radius and original wall index.
     */
    glm::dvec3  a_, b_, center_;
    double      radius_;
    std::size_t face_;
};

/**
 * @brief Immutable trim data for a certified perpendicular extrusion.
 */
class SweepQuery {
public:

    /**
     * @brief Checks all edge incidences, supports, parameter laws and translations.
     * @param body Native snapshot.
     * @return Empty if any edge is outside the supported sweep model.
     */
    [[nodiscard]] static std::shared_ptr<const SweepQuery> Read(const Body& body);

    /**
     * @brief Finds the nearest position in the closure of a single trimmed face.
     * @param face Index on the original shell.
     * @param point Query location.
     * @return Model-space projection or no value on overflow.
     */
    [[nodiscard]] std::optional<glm::dvec3> Foot(std::size_t face, glm::dvec3 point) const;

    /**
     * @brief Distinguishes material from holes and respects the requested boundary band.
     * @param point Query position.
     * @param accept Absolute distance accepted on the shell.
     * @param band Lower bound on numerically resolvable distance.
     * @return Region and nearest boundary face, absent when ambiguous.
     */
    [[nodiscard]] std::optional<ClassifiedPoint>
    Locate(glm::dvec3 point, double accept, double band) const;

private:

    /**
     * @brief Measures all planar spans or only those of the designated wall.
     * @param point Query projected to the first deck.
     * @param face Original face, either deck for a complete crossing count.
     * @return Closest planar foot, corresponding wall and crossing parity.
     */
    [[nodiscard]] std::tuple<glm::dvec3, std::size_t, bool> Closest(
        glm::dvec3  point,
        std::size_t face) const;

    /**
     * @brief First deck origin, in-plane crossing direction and extrusion axis.
     */
    glm::dvec3               origin_{}, up_{}, axis_{};
    double                   height_ = 0.;
    std::vector<SweepSpan>   spans_;
    std::vector<std::size_t> offsets_;
};

}

#endif
