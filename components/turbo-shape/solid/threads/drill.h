/**
 * @file drill.h
 * @brief Selects tap drills for a resolved thread.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_DRILL_H
#define TS_SOLID_THREADS_DRILL_H

#include "specification.h"

namespace XOS::TS::Solid::Threads {

/**
 * @brief Origin of a tapping diameter.
 */
enum class DrillSource : std::uint8_t {
    /**
     * @brief ISO metric coarse.
     */
    COARSE,
    /**
     * @brief ISO metric fine.
     */
    FINE,
    /**
     * @brief ISO unified coarse.
     */
    UNC,
    /**
     * @brief ISO unified fine.
     */
    UNF,
    /**
     * @brief Parallel pipe.
     */
    G,
    /**
     * @brief Parallel internal mating pipe.
     */
    RP,
    /**
     * @brief Inch handbook.
     */
    HANDBOOK,
    /**
     * @brief Cable gland rule.
     */
    PG,
    /**
     * @brief Basic minor diameter.
     */
    BASIC,
    /**
     * @brief Calculated fallback.
     */
    RULE
};

/**
 * @brief Tap drill table class.
 */
enum class DrillClass : std::uint8_t {
    /**
     * @brief ISO table.
     */
    ISO,
    /**
     * @brief Handbook 1B or 2B.
     */
    B1_AND_2,
    /**
     * @brief Handbook 3B.
     */
    B3
};

/**
 * @brief A tap drill and its optional handbook hole estimate.
 */
struct Drill {
    /**
     * @brief Diameter in millimetres, including for inch stock.
     */
    double diameter_ = 0.;
    /**
     * @brief Table provenance and fit class for table entries.
     */
    DrillSource source_ = DrillSource::RULE;
    DrillClass  class_  = DrillClass::ISO;
    /**
     * @brief Thread engagement percentages at the drill and probable hole.
     */
    std::optional<int> percent_, hole_percent_;
    /**
     * @brief Probable oversize and hole in inches, followed by the hole in millimetres.
     */
    std::optional<double> oversize_, hole_, hole_mm_;
    /**
     * @brief An ISO drill marked outside ISO R 235.
     */
    bool marked_ = false;
};

/**
 * @brief Enumerates standard drills, preserving table and class order.
 * @param thread Resolved size.
 * @return Available stock sizes with millimetre diameters.
 */
[[nodiscard]] std::vector<Drill> TapDrills(const Specification& thread);

/**
 * @brief Chooses the nearest 75 percent handbook drill, ISO entry or rule fallback.
 * @param thread Resolved size.
 * @return Selected drill with its source, or no positive diameter.
 */
[[nodiscard]] std::optional<Drill> DefaultDrill(const Specification& thread) noexcept;

/**
 * @brief Computes the preferred tapping diameter.
 * @param thread Resolved size.
 * @return Diameter in millimetres, if valid.
 */
[[nodiscard]] std::optional<double> DefaultTapDrill(const Specification& thread) noexcept;

/**
 * @brief Bounds the permitted tapping diameters.
 * @param thread Resolved size.
 * @param limits Optional internal class limits in displayed millimetres.
 * @return Ordered low and high diameters, or no admissible range.
 */
[[nodiscard]] std::optional<glm::dvec2> TapDrillRange(
    const Specification& thread,
    const Limits*        limits = nullptr) noexcept;

}

#endif
