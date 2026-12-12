/**
 * @file
 * @brief Defines calibrated material and load inputs for tree and automatic supports.
 */

#ifndef PRINTER_SLICER_PHYSICS_SUPPORT_MECHANICS_H
#define PRINTER_SLICER_PHYSICS_SUPPORT_MECHANICS_H

#include "../slice-error.h"

#include <optional>

namespace XOS::PrinterSlicer {

/**
 * @brief Controls the optional support mechanics independently of support generation.
 */
enum class SupportPhysicsMode {
    /**
     * @brief Use mechanical sizing when material and load data are provided.
     */
    WHEN_CALIBRATED,
    /**
     * @brief Require calibrated mechanical sizing for an enabled support pass.
     */
    ENABLED,
    /**
     * @brief Use geometric sizing while retaining any configured calibration.
     */
    DISABLED,
};

/**
 * @brief Reports whether this library build includes the mechanical solvers.
 * @return True when calibrated support analysis is available.
 */
[[nodiscard]] bool IsSupportPhysicsAvailable() noexcept;

/**
 * @brief Selects how automatic supports balance material and machine motion after load checks.
 */
enum class SupportWebSizing {
    /**
     * @brief Keep the contact layout and adopt a tapered core only when whole-job motion also
     * improves or ties.
     */
    BALANCED,
    /**
     * @brief Compare compact sections during the regional minimum-volume search.
     */
    MINIMUM_MATERIAL,
    /**
     * @brief Use full longitudinal cores on every load-qualified web.
     */
    FULL,
};

/**
 * @brief Inputs for support section sizing using effective as-printed material properties.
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
     * @brief Maximum tree tube radius or automatic web half-thickness, in millimeters.
     */
    double maximum_radius_mm_ = 4.0;
    /**
     * @brief Maximum lateral elastic tip displacement under factored loads in millimeters.
     * An empty limit enables stress and buckling checks alone.
     */
    std::optional<double> maximum_tip_deflection_mm_{};
    /**
     * @brief Material and motion preference for load-qualified automatic web sections.
     */
    SupportWebSizing web_sizing_ = SupportWebSizing::BALANCED;

    /**
     * @brief Checks calibrated inputs for the requested deposition width.
     * @param lineWidth Positive nominal bead width in millimeters.
     * @return NONE or a field-specific calibration error.
     */
    [[nodiscard]] SliceError Validate(double lineWidth) const noexcept;
};

/**
 * @brief Material and load profile shared by automatic webs and hollow tree branches.
 */
using SupportMechanics = TreeSupportMechanics;

}

#endif
