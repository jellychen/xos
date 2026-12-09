/**
 * @file
 * @brief Provides stable planar orientation and anchored ring area calculations.
 */

#ifndef PRINTER_SLICER_GEOMETRY_RING_AREA_H
#define PRINTER_SLICER_GEOMETRY_RING_AREA_H

#include <span>

#include <glm/vec2.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Evaluates orientation with a wider intermediate on platforms that provide one.
 * @param a First reference point.
 * @param b Second reference point.
 * @param c Tested point.
 * @return Signed cross product of AB and AC.
 */
inline long double Orient(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) noexcept {
    const auto x = static_cast<long double>(b.x) - a.x;
    const auto y = static_cast<long double>(b.y) - a.y;
    return x * (static_cast<long double>(c.y) - a.y) - y * (static_cast<long double>(c.x) - a.x);
}

/**
 * @brief Computes signed area in a frame anchored at the first vertex.
 * @param ring Contour vertices in input XY.
 * @return Twice the signed area in square millimeters.
 */
inline long double TwiceRingArea(std::span<const glm::dvec2> ring) noexcept {
    long double area = 0;
    for (std::size_t i = 1; i + 1 < ring.size(); ++i) {
        area += Orient(ring.front(), ring[i], ring[i + 1]);
    }
    return area;
}

}

#endif
