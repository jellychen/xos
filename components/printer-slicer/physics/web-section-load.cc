/**
 * @file
 * @brief Solves the static rectangular-beam constraints used by automatic support webs.
 */

#include "web-section-load.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Assembles the combined eccentric and transverse contact load case.
 * @param material Valid calibrated material and load profile.
 * @param contacts Number of carried contacts.
 * @param length Upper bound on the load path length in mm.
 * @param alongOffset Longitudinal load offset in mm.
 * @param crossOffset Transverse load offset in mm.
 * @return Rectangular section design loads.
 */
WebSectionLoad WebSectionLoad::FromContacts(
    const SupportMechanics& material,
    std::size_t             contacts,
    double                  length,
    double                  alongOffset,
    double                  crossOffset) noexcept {
    WebSectionLoad load;
    const double   lateral = contacts * material.lateral_load_per_tip_n_;
    load.force_            = contacts * material.axial_load_per_tip_n_;
    load.moment_x_         = lateral * length + load.force_ * crossOffset;
    load.moment_y_         = lateral * length + load.force_ * alongOffset;
    load.allowable_mpa_    = material.allowable_stress_mpa_ / material.safety_factor_;
    const double effective = material.effective_length_factor_ * length / std::numbers::pi;
    load.required_inertia_ =
        load.force_ * effective * effective * material.safety_factor_ / material.modulus_mpa_;
    if (material.maximum_tip_deflection_mm_) {
        const double compliance =
            length * length *
            (lateral * length / 3.0 + load.force_ * std::hypot(alongOffset, crossOffset) / 2.0);
        const double inertia = (compliance * material.safety_factor_ / material.modulus_mpa_) /
                               *material.maximum_tip_deflection_mm_;
        load.required_inertia_ = std::max(load.required_inertia_, inertia);
    }
    return load;
}

/**
 * @brief Tests the actual selected section against stress, buckling and displacement demands.
 * @param along Projected length in mm.
 * @param across Projected thickness in mm.
 * @return Lowest capacity margin.
 */
double WebSectionLoad::Margin(double along, double across) const noexcept {
    const double stress =
        (force_ + 6.0 * (moment_x_ / across + moment_y_ / along)) / (along * across);
    const double inertia   = along * across * std::min(along * along, across * across) / 12.0;
    const double stiffness = required_inertia_ > 0.0 ? inertia / required_inertia_
                                                     : std::numeric_limits<double>::infinity();
    return std::min(allowable_mpa_ / stress, stiffness);
}

/**
 * @brief Solves the combined stress quadratic and both principal inertia inequalities.
 * @param across Projected transverse thickness in mm.
 * @return Smallest admissible projected length.
 */
double WebSectionLoad::MinimumLength(double across) const noexcept {
    const double k      = allowable_mpa_ * across;
    const double linear = force_ + 6.0 * moment_x_ / across;
    const double stressLength =
        (linear + std::hypot(linear, std::sqrt(24.0 * k * moment_y_))) / (2.0 * k);
    return std::max(
        {stressLength,
         std::cbrt(12.0 * required_inertia_ / across),
         12.0 * required_inertia_ / (across * across * across)});
}

}
