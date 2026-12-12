/**
 * @file
 * @brief Defines a reusable feedstock process and its hardware restrictions.
 */

#ifndef PRINTER_SLICER_FILAMENT_PROFILE_H
#define PRINTER_SLICER_FILAMENT_PROFILE_H

#include <optional>
#include <string>
#include <vector>

namespace XOS::PrinterSlicer {

/**
 * @brief Stores material settings independently of a particular spool or machine.
 */
struct FilamentProfile {
    /**
     * @brief Feedstock designation or supplier product code.
     */
    std::string material_{};

    /**
     * @brief Nominal feedstock diameter in mm and target temperatures in degrees Celsius.
     */
    double   diameter_mm_ = 1.75;
    unsigned nozzle_c_ = 200, bed_c_ = 60;

    /**
     * @brief Optional calibrated melt throughput in mm³/s, capped by the machine limit.
     */
    std::optional<double> max_flow_mm3_s_{};

    /**
     * @brief Optional minimum nozzle diameter and model allowlist. Empty permits any model.
     */
    double                   minimum_nozzle_mm_ = 0.0;
    std::vector<std::string> compatible_models_{};
};

}

#endif
