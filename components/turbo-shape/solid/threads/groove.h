/**
 * @file groove.h
 * @brief Defines the axial cutting profile of a thread.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_GROOVE_H
#define TS_SOLID_THREADS_GROOVE_H

#include <array>
#include <optional>
#include <utility>

#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Threads {

/**
 * @brief A closed four-corner cutter in the radius and axial plane, plus its width.
 */
using CutSection = std::pair<std::array<glm::dvec2, 4>, double>;

/**
 * @brief Straight-sided thread cutter. All lengths are millimetres.
 */
struct Groove {
    /**
     * @brief Lower and upper flank angles in radians.
     */
    glm::dvec2 flanks_{};

    /**
     * @brief Crest radius, flat width, root radius and basic radial depth.
     */
    double crest_ = 0., flat_ = 0., root_ = 0., depth_ = 0.;

    /**
     * @brief True for a bore cut, false for an external cut.
     */
    bool internal_ = false;

    /**
     * @brief Diameter change per axial unit, gauge distance and useful length for tapered threads.
     */
    std::optional<double> taper_, gauge_, length_;

    /**
     * @brief Axial pitch in millimetres.
     */
    double pitch_ = 0.;

    /**
     * @brief Evaluates the axial cut width at a radius.
     * @param radius Distance from the axis in millimetres.
     * @return Signed width in millimetres.
     */
    [[nodiscard]] double Width(double radius) const noexcept;

    /**
     * @brief Resolves the two flank offsets independently.
     * @param radius Radial location in millimetres.
     * @return Lower and upper distances from the root centre.
     */
    [[nodiscard]] glm::dvec2 Extents(double radius) const noexcept;

    /**
     * @brief Reads the basic outer radius.
     * @return Radius in millimetres.
     */
    [[nodiscard]] double MajorRadius() const noexcept;

    /**
     * @brief Translates the entire groove radially without changing its depth.
     * @param diameter New major diameter in millimetres.
     * @return Shifted copy.
     */
    [[nodiscard]] Groove AtMajor(double diameter) const noexcept;

    /**
     * @brief Moves the gauged diameter to the start of a tapered thread.
     * @return Starting diameter in millimetres.
     */
    [[nodiscard]] double StartMajor() const noexcept;

    /**
     * @brief Limits cutter overrun to leave material at the crest.
     * @return Radial overrun in millimetres.
     */
    [[nodiscard]] double Reach() const noexcept;

    /**
     * @brief Builds the straight or tapered axial cutter polygon.
     * @param faceRadius Radius of the cylindrical stock in millimetres, unused for tapers.
     * @return Four counterclockwise radius and axial coordinate pairs and their cutting width.
     */
    [[nodiscard]] CutSection Section(double faceRadius) const noexcept;
};

}

#endif
