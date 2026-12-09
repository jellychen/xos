/**
 * @file
 * @brief Defines calibrated load inputs for mechanically sized tree supports.
 */

#ifndef PRINTER_SLICER_TREE_SUPPORT_MECHANICS_H
#define PRINTER_SLICER_TREE_SUPPORT_MECHANICS_H

namespace XOS::PrinterSlicer {

/**
 * @brief Inputs for an elastic tube model using effective as-printed material properties.
 * @details Values must come from the target material and printing process. Zero-initialized
 * material and load fields require calibration before mechanical sizing can be enabled.
 */
struct TreeSupportMechanics {
    /**
     * @brief Effective elastic modulus along the printed support in N/mm².
     */
    double modulus_mpa_ = 0.0;
    /**
     * @brief Allowable combined axial and bending stress in N/mm².
     */
    double allowable_stress_mpa_ = 0.0;
    /**
     * @brief Compressive load assigned to each sampled contact point in newtons.
     */
    double axial_load_per_tip_n_ = 0.0;
    /**
     * @brief Lateral load assigned to each contact point in newtons.
     */
    double lateral_load_per_tip_n_ = 0.0;
    /**
     * @brief Multiplier on the unbraced height. Two models a fixed-free column.
     */
    double effective_length_factor_ = 2.0;
    /**
     * @brief Load factor applied to the buckling and stress constraints.
     */
    double safety_factor_ = 2.0;
    /**
     * @brief Fail if the required outer radius is larger than this value in millimeters.
     */
    double maximum_radius_mm_ = 4.0;
};

}

#endif
