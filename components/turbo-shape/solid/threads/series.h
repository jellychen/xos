/**
 * @file series.h
 * @brief Provides immutable thread series and physical size lookup.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_SERIES_H
#define TS_SOLID_THREADS_SERIES_H

#include "size.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Threads {

/**
 * @brief Application category of the thread.
 */
enum class Group : std::uint8_t {
    /**
     * @brief Fasteners.
     */
    FASTENER,
    /**
     * @brief Pipe fittings.
     */
    PIPE,
    /**
     * @brief Motion transmission.
     */
    POWER,
    /**
     * @brief Special and legacy threads.
     */
    SPECIALITY,
    /**
     * @brief User-defined threads.
     */
    CUSTOM
};

/**
 * @brief Series sharing the same size-selection rules.
 */
enum class Family : std::uint8_t {
    /**
     * @brief Series-specific rules.
     */
    NONE,
    /**
     * @brief ISO metric fasteners.
     */
    ISO_METRIC,
    /**
     * @brief Unified fasteners.
     */
    UNIFIED
};

/**
 * @brief Shape of the basic tooth.
 */
enum class Profile : std::uint8_t {
    /**
     * @brief V thread.
     */
    V,
    /**
     * @brief Rounded V.
     */
    ROUNDED_V,
    /**
     * @brief Trapezoid.
     */
    TRAPEZOIDAL,
    /**
     * @brief Asymmetric buttress.
     */
    BUTTRESS,
    /**
     * @brief Round tooth.
     */
    ROUND,
    /**
     * @brief Square tooth.
     */
    SQUARE
};

/**
 * @brief Catalogue entry with the standard flank angles and available sizes.
 */
struct Series {
    /**
     * @brief Series identifier and its display text.
     */
    Item             item_;
    std::string_view name_;
    /**
     * @brief Application category and display text.
     */
    Group            group_;
    std::string_view group_name_;
    /**
     * @brief Optional size family and basic tooth profile.
     */
    Family  family_;
    Profile profile_;
    /**
     * @brief Low and high flank angles measured from the radial direction in degrees.
     */
    glm::dvec2 flanks_;
    /**
     * @brief Native inch units, external and internal availability, special sizing and ISO tip
     * support.
     */
    bool inch_, external_, internal_, off_list_, iso_tip_;
    /**
     * @brief Native nominal rows in the immutable size table.
     */
    std::span<const Size> sizes_;
};

/**
 * @brief Lists the thread series in catalogue order.
 * @return Immutable process-lifetime range, including the custom entry.
 */
[[nodiscard]] std::span<const Series> Items() noexcept;

/**
 * @brief Reads one series without allocating.
 * @param item Catalogue identifier.
 * @return Stable descriptor or null for an invalid identifier.
 */
[[nodiscard]] const Series* ItemInfo(Item item) noexcept;

/**
 * @brief Lists the nominal rows of a series.
 * @param item Catalogue identifier.
 * @return Process-lifetime range in the original order.
 */
[[nodiscard]] std::span<const Size> Designations(Item item) noexcept;

/**
 * @brief Lists sizes for a given material side, expanding BSPT mates.
 * @param item Catalogue identifier.
 * @param side External shaft or internal hole.
 * @return Owned labels in mating order.
 */
[[nodiscard]] std::vector<std::string> DesignationsOn(Item item, Side side);

/**
 * @brief Matches a listed major diameter and pitch.
 * @param item Catalogue identifier.
 * @param major Diameter in millimetres.
 * @param pitch Axial pitch in millimetres.
 * @return First label matching both dimensions within the strict 1e-9 mm threshold.
 */
[[nodiscard]] std::optional<std::string_view>
SizeOf(Item item, double major, double pitch) noexcept;

/**
 * @brief Lists all pitches for a basic diameter.
 * @param item Catalogue identifier.
 * @param major Diameter in millimetres.
 * @return Stable labels in catalogue order.
 */
[[nodiscard]] std::vector<std::string_view> SizesAt(Item item, double major);

/**
 * @brief Finds the largest listed basic diameter.
 * @param item Catalogue identifier.
 * @return Diameter in millimetres or no value for an empty series.
 */
[[nodiscard]] std::optional<double> LargestMajor(Item item) noexcept;

}

#endif
