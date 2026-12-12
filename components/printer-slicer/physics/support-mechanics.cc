/**
 * @file
 * @brief Describes the linked solver capability and validates measured material/load inputs.
 */

#include "support-mechanics.h"

#include <cmath>

namespace XOS::PrinterSlicer {

/**
 * @brief Reports which mechanical implementation was linked into the slicer.
 * @return True when static support sizing is available.
 */
bool IsSupportPhysicsAvailable() noexcept {
#if defined(PRINTER_SLICER_WITHOUT_PHYSICS)
    return false;
#else
    return true;
#endif
}

/**
 * @brief Checks material, force, serviceability, section and safety limits.
 * @param lineWidth Nominal deposition width in millimeters.
 * @return NONE or a field-specific error.
 */
SliceError TreeSupportMechanics::Validate(double lineWidth) const noexcept {
    if (!(lineWidth >= 0.02 && lineWidth <= 10.0)) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Mechanical sizing requires a line width between 0.02 and 10 mm."};
    }
    if (!(modulus_mpa_ > 0.0 && modulus_mpa_ <= 1e6)) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Support modulus must be positive and at most 1000000 MPa."};
    }
    if (!(allowable_stress_mpa_ > 0.0 && allowable_stress_mpa_ <= 1e4)) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Allowable support stress must be positive and at most 10000 MPa."};
    }
    if (!(axial_load_per_tip_n_ >= 0 && axial_load_per_tip_n_ <= 1e4 &&
          lateral_load_per_tip_n_ >= 0 && lateral_load_per_tip_n_ <= 1e4) ||
        (axial_load_per_tip_n_ == 0 && lateral_load_per_tip_n_ == 0)) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Tip loads must be between 0 and 10000 N with at least one positive component."};
    }
    if (!(safety_factor_ >= 1 && safety_factor_ <= 10)) {
        return {ErrorCode::INVALID_OPTIONS, "Support safety factor must be between one and ten."};
    }
    if (!(effective_length_factor_ >= 1 && effective_length_factor_ <= 10)) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Support effective length factor must be between one and ten."};
    }
    if (!(maximum_radius_mm_ >= 1.2 * lineWidth && maximum_radius_mm_ <= 25)) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Maximum support radius must be at least 1.2 line widths and at most 25 mm."};
    }
    if (maximum_tip_deflection_mm_ &&
        !(*maximum_tip_deflection_mm_ > 0 && std::isfinite(*maximum_tip_deflection_mm_))) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Maximum support tip deflection must be finite and positive."};
    }
    if (web_sizing_ < SupportWebSizing::BALANCED || web_sizing_ > SupportWebSizing::FULL) {
        return {ErrorCode::INVALID_OPTIONS, "Unknown automatic support web sizing preference."};
    }
    return {};
}

}
