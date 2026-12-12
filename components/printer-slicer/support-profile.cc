/**
 * @file
 * @brief Validates reusable support settings and reports the specific rejected parameter.
 */

#include "support-profile.h"

namespace XOS::PrinterSlicer {

/**
 * @brief Checks the support process and optional measured load case without allocating.
 * @param lineWidth Nominal bead width in millimeters.
 * @return NONE for a usable profile, otherwise INVALID_OPTIONS with a field-specific message.
 */
SliceError SupportProfile::Validate(double lineWidth) const noexcept {
    if (!(lineWidth >= 0.02 && lineWidth <= 10.0)) {
        return {ErrorCode::INVALID_OPTIONS, "Nominal line width must be between 0.02 and 10 mm."};
    }
    if (pattern_ < SupportPattern::LINES || pattern_ > SupportPattern::AUTO) {
        return {ErrorCode::INVALID_OPTIONS, "Unknown support pattern."};
    }
    if (placement_ < SupportPlacement::BUILD_PLATE || placement_ > SupportPlacement::EVERYWHERE) {
        return {ErrorCode::INVALID_OPTIONS, "Unknown support placement."};
    }
    if (!(overhang_angle_deg_ >= 5.0 && overhang_angle_deg_ <= 89.0)) {
        return {
            ErrorCode::INVALID_OPTIONS, "Support overhang angle must be between 5 and 89 degrees."};
    }
    if (!(xy_gap_mm_ >= 0.0 && xy_gap_mm_ <= 10.0)) {
        return {ErrorCode::INVALID_OPTIONS, "Support XY gap must be between 0 and 10 mm."};
    }
    if (!(z_gap_mm_ >= 0.0 && z_gap_mm_ <= 10.0)) {
        return {ErrorCode::INVALID_OPTIONS, "Support Z gap must be between 0 and 10 mm."};
    }
    if (!(density_ >= 0.0 && density_ <= 1.0)) {
        return {ErrorCode::INVALID_OPTIONS, "Support density must be between zero and one."};
    }
    if (interface_layers_ > 32) {
        return {ErrorCode::INVALID_OPTIONS, "Support interface exceeds 32 layers."};
    }
    if (physics_ < SupportPhysicsMode::WHEN_CALIBRATED || physics_ > SupportPhysicsMode::DISABLED) {
        return {ErrorCode::INVALID_OPTIONS, "Unknown support physics mode."};
    }
    if (!enabled_ || physics_ == SupportPhysicsMode::DISABLED ||
        (physics_ == SupportPhysicsMode::WHEN_CALIBRATED && !mechanics_)) {
        return {};
    }
    if (!IsSupportPhysicsAvailable()) {
        return {
            ErrorCode::PHYSICS_UNAVAILABLE, "This slicer build does not include support physics."};
    }
    if (!mechanics_) {
        return {
            ErrorCode::INVALID_OPTIONS,
            "Enabled support physics requires a calibrated material and tip loads."};
    }
    if (pattern_ != SupportPattern::TREE && pattern_ != SupportPattern::AUTO) {
        return {
            ErrorCode::INVALID_OPTIONS, "Mechanical sizing requires tree or automatic support."};
    }
    return mechanics_->Validate(lineWidth);
}

}
