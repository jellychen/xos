/**
 * @file class-limits.h
 * @brief Determines thread diameter tolerances from a class label.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_CLASS_LIMITS_H
#define TS_SOLID_THREADS_CLASS_LIMITS_H

#include "drill.h"
#include "grade.h"

namespace XOS::TS::Solid::Threads {

/**
 * @brief Class dimensions with separate cutter and published unit conversions.
 */
struct ClassLimits {
    /**
     * @brief Limits in the standard unit, inches for inch series.
     */
    Limits native_;
    /**
     * @brief True when the standard uses inches.
     */
    bool inch_ = false;
    /**
     * @brief Converts limits to cutter dimensions without display rounding.
     * @return Diameter bounds in millimetres.
     */
    [[nodiscard]] Limits Millimetres() const noexcept;
    /**
     * @brief Converts inch limits to the four decimal places used in printed tables.
     * @return Published dimensions in millimetres.
     */
    [[nodiscard]] Limits Published() const noexcept;
};

/**
 * @brief Lists supported classes in catalogue order.
 * @param thread Resolved designation.
 * @return Side and name of each available class.
 */
[[nodiscard]] std::vector<Grade> Grades(const Specification& thread);

/**
 * @brief Evaluates one class in native units and millimetres.
 * @param thread Resolved designation.
 * @param grade Exact class label and side.
 * @return Diameter limits, absent for unknown classes or gauge-only tapers.
 */
[[nodiscard]] std::optional<ClassLimits> LimitsFor(
    const Specification& thread,
    Grade                grade) noexcept;

/**
 * @brief Places a polygonal cutter using unrounded class limits.
 * @param thread Resolved designation.
 * @param grade Exact class label and side.
 * @return Valid cutter for an offered class, if any.
 */
[[nodiscard]] std::optional<Groove> ModelledGroove(
    const Specification& thread,
    Grade                grade) noexcept;

/**
 * @brief Evaluates a tolerance-adjusted crest.
 * @param thread Resolved designation.
 * @param grade Exact class label and side.
 * @return Crest diameter in millimetres for a valid cutter.
 */
[[nodiscard]] std::optional<double> ModelledCrestDiameter(
    const Specification& thread,
    Grade                grade) noexcept;

/**
 * @brief Computes a tapped hole interval from the published limits.
 * @param thread Resolved designation.
 * @param grade Internal class.
 * @return Ordered diameters in millimetres or no eligible interval.
 */
[[nodiscard]] std::optional<glm::dvec2> TapDrillRange(
    const Specification& thread,
    Grade                grade) noexcept;

}

#endif
