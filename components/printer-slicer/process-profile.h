/**
 * @file
 * @brief Defines the nozzle-dependent geometry of a reusable slicing process.
 */

#ifndef PRINTER_SLICER_PROCESS_PROFILE_H
#define PRINTER_SLICER_PROCESS_PROFILE_H

#include <string>
#include <vector>

namespace XOS::PrinterSlicer {

/**
 * @brief Configures deposition geometry without replacing per-object passes or support edits.
 */
struct ProcessProfile {
    /**
     * @brief Zero selects 112.5% nozzle width and 50% nozzle height respectively.
     * A zero first height follows the regular layer setting. Units are mm.
     */
    double line_width_mm_ = 0.0, layer_height_mm_ = 0.0, first_layer_height_mm_ = 0.0;

    /**
     * @brief Optional model and nozzle allowlists. Empty lists impose no restrictions.
     */
    std::vector<std::string> compatible_models_{};
    std::vector<double>      compatible_nozzles_mm_{};
};

}

#endif
