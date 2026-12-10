/**
 * @file
 * @brief Describes an automatically sampled roof contact and its editable position.
 */

#ifndef PRINTER_SLICER_SUPPORT_CONTACT_H
#define PRINTER_SLICER_SUPPORT_CONTACT_H

#include <cstddef>
#include <limits>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief A contact produced by the automatic pass. Copy it to the job's edits to move it.
 */
struct SupportContact {
    /**
     * @brief Stable input XY and bed-relative underside Z for this mesh and sampling profile.
     */
    glm::dvec3 sampled_{0.0};
    /**
     * @brief Requested or realized contact XY in input coordinates.
     */
    glm::dvec2 position_{0.0};
    /**
     * @brief Layer carrying the deposited roof contact below its separation gap.
     */
    std::size_t support_layer_ = std::numeric_limits<std::size_t>::max();
};

}

#endif
