/**
 * @file hatching.h
 * @brief Clips continuous, dashed and dotted families to an exact planar profile.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_HATCHING_H
#define TS_SOLID_SKETCH_HATCH_HATCHING_H

#include "solid/sketch/region-query.h"

#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Parallel lines with a repeating dash sequence in millimetres.
 */
struct HatchFamily {
    /**
     * @brief Tangent angle in radians and a point on line zero.
     */
    double     angle_ = 0.;
    glm::dvec2 origin_{};

    /**
     * @brief Phase advance along the tangent and signed spacing along its left normal.
     */
    double delta_x_ = 0., delta_y_ = 1.;

    /**
     * @brief Positive draws, negative skips and zero stamps a dot. Empty draws continuously.
     */
    std::vector<double> dashes_;
};

/**
 * @brief Ordered stroke endpoints or the centre of a single pen dot.
 */
using HatchMark = std::variant<PlanarLine, glm::dvec2>;

/**
 * @brief Produces drawing geometry without altering any sketch or body.
 */
class Hatching {
public:

    /**
     * @brief Limits shared across all families of one profile.
     */
    static constexpr std::size_t kMaxFamilies = 64, kMaxInputPieces = 8192, kMaxDashes = 6;

    /**
     * @brief Clips a pattern to polygon loops or a canonical disk or annulus.
     * @details Polygon sides must meet exactly. Holes are strictly internal and disjoint.
     * @param families Families in drawing order, borrowing their dash storage for the call.
     * @param region Borrowed outer loop and holes in the same millimetre frame.
     * @param error Optional destination for a static diagnostic, cleared on success.
     * @return Complete ordered marks, possibly empty, or no value on refusal or exhaustion.
     */
    [[nodiscard]] static std::optional<std::vector<HatchMark>> ClipLineFamily(
        std::span<const HatchFamily> families,
        const ProfileRegion&         region,
        std::string_view*            error = nullptr);

    /**
     * @brief Creates the outer loop of a filled pen disk as two positive semicircles.
     * @param at Pen centre in millimetres.
     * @param width Full pen diameter in millimetres.
     * @return Owned loop for ProfileRegion, absent if the radius cannot move both coordinates.
     */
    [[nodiscard]] static std::optional<std::array<SketchSegment, 2>> DotRegion(
        glm::dvec2 at,
        double     width) noexcept;
};

}

#endif
