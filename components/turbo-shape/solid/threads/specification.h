/**
 * @file specification.h
 * @brief Resolves physical thread dimensions and cutter geometry.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_SPECIFICATION_H
#define TS_SOLID_THREADS_SPECIFICATION_H

#include "groove.h"
#include "limits.h"
#include "series.h"

#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Threads {

/**
 * @brief Profiles accepted for user-defined threads.
 */
enum class Custom : std::uint8_t {
    /**
     * @brief Symmetric included angle.
     */
    V,
    /**
     * @brief Metric trapezoid.
     */
    TRAPEZOIDAL,
    /**
     * @brief Acme flank and clearance.
     */
    ACME,
    /**
     * @brief Three and thirty degree flanks.
     */
    METRIC_BUTTRESS,
    /**
     * @brief Seven and forty-five degree flanks.
     */
    INCH_BUTTRESS,
    /**
     * @brief Parallel flanks.
     */
    SQUARE
};

/**
 * @brief Resolved thread dimensions with separate cutter and nominal data.
 */
struct Specification {
    /**
     * @brief Owning canonical designation and catalogue identity.
     */
    std::string name_;

    /**
     * @brief Optional written tolerance and number of helical starts.
     */
    std::string  class_;
    std::uint8_t starts_ = 1;

    /**
     * @brief Catalogue series and designation flags.
     */
    Item item_   = Item::CUSTOM;
    bool listed_ = false, left_hand_ = false;

    /**
     * @brief Nominal major diameter and pitch in millimetres.
     */
    double major_ = 0., pitch_ = 0.;

    /**
     * @brief Nominal ISO pipe size in sixteenths of an inch.
     */
    unsigned pipe_size_ = 0;

    /**
     * @brief External and internal basic radial intervals in millimetres.
     */
    glm::dvec2 shaft_{}, hole_{};

    /**
     * @brief Crest, pitch and root diameters on the shaft and in the bore in millimetres.
     */
    glm::dvec3 external_{}, internal_{};

    /**
     * @brief Low and high external flank angles in radians.
     */
    glm::dvec2 angles_{};

    /**
     * @brief Diameter taper, distance to the gauge plane and useful length when specified.
     */
    std::optional<double> taper_, gauge_, length_;
};

/**
 * @brief Reads a listed designation or a supported numeric thread callout.
 * @param name Designation with optional class, lead and left-hand suffix.
 * @return Resolved dimensions or no value on refusal.
 */
[[nodiscard]] std::optional<Specification> Find(std::string_view name);

/**
 * @brief Checks and formats one custom size to six decimal places.
 * @param profile Basic form.
 * @param major Diameter in millimetres.
 * @param pitch Pitch in millimetres.
 * @param angle Included V angle in degrees, ignored for other forms.
 * @return Canonical designation or no value on an invalid dimension.
 */
[[nodiscard]] std::optional<std::string>
CustomDesignation(Custom profile, double major, double pitch, double angle = 60.);

/**
 * @brief Resolves a listed size first, then applies supported special sizing rules.
 * @param item Requested series.
 * @param major Diameter in millimetres.
 * @param pitch Pitch in millimetres.
 * @return Canonical label or no value for an unsupported combination.
 */
[[nodiscard]] std::optional<std::string> WriteSize(Item item, double major, double pitch);

/**
 * @brief Appends a class and handedness to a resolved thread name.
 * @param name Basic designation.
 * @param tolerance Optional class text of at most 64 bytes.
 * @param left Append the left-hand suffix.
 * @return Formatted callout or no value on a bad base or class length.
 */
[[nodiscard]] std::optional<std::string>
Spell(std::string_view name, std::optional<std::string_view> tolerance = {}, bool left = false);

/**
 * @brief Returns the basic radial interval before cutter overrun.
 * @param thread Resolved diameter data.
 * @param side Side of the mating pair.
 * @return Inner and outer radii in millimetres.
 */
[[nodiscard]] glm::dvec2 Span(const Specification& thread, Side side) noexcept;

/**
 * @brief Computes an axial cutting groove at basic size.
 * @param thread Resolved dimensions.
 * @param side Material side.
 * @return Checked cutter or no value for a round or invalid groove.
 */
[[nodiscard]] std::optional<Groove> BasicGroove(const Specification& thread, Side side) noexcept;

/**
 * @brief Places the cutter at the middle of supplied class limits.
 * @param thread Resolved thread.
 * @param side Side to cut.
 * @param limits Matching class limits in millimetres, null for basic size.
 * @return Checked cutter or no value for an impossible or mismatched class.
 */
[[nodiscard]] std::optional<Groove>
ModelledGroove(const Specification& thread, Side side, const Limits* limits = nullptr) noexcept;

/**
 * @brief Computes the face diameter required by the modelled thread.
 * @param thread Resolved thread.
 * @param side Side to cut.
 * @param limits Matching class limits, null for basic size.
 * @return Diameter in millimetres or no value on refusal.
 */
[[nodiscard]] std::optional<double> ModelledCrestDiameter(
    const Specification& thread,
    Side                 side,
    const Limits*        limits = nullptr) noexcept;

}

#endif
