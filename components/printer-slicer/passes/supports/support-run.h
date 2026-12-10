/**
 * @file
 * @brief Keeps exact edited roof sites together during regional support planning.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_RUN_H
#define PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_RUN_H

#include <vector>

#include <glm/vec2.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief One ordered run of required contacts on an unsupported scan interval.
 */
struct SupportRun {
    /**
     * @brief Required physical sites in local XY after individual contact edits.
     */
    std::vector<glm::dvec2> contacts_;
    /**
     * @brief Transverse coordinate of the original sample row in millimeters.
     */
    double offset_;
    /**
     * @brief Whether the interval needs a continuous bearing web.
     */
    bool continuous_;
};

}

#endif
