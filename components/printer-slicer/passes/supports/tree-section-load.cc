/**
 * @file
 * @brief Sizes hollow support branches for combined bending, compression, and elastic buckling.
 */

#include "tree-section-load.h"

#include <numbers>
#include <numeric>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Checks the section stresses and Euler critical load for the configured case.
 * @param mechanics Effective printed material and load factors.
 * @param width Single bead thickness.
 * @param radius Tube outer radius.
 * @param height Unbraced member length.
 * @param eccentricity Maximum offset of the carried load.
 * @param tips Supported contact count.
 * @return True if the section meets the engineering screening model.
 */
bool SupportsTreeLoad(
    const TreeSupportMechanics& mechanics,
    double                      width,
    double                      radius,
    double                      height,
    double                      eccentricity,
    std::size_t                 tips) noexcept {
    if (!(radius >= width && width > 0.0 && height > 0.0 && eccentricity >= 0.0)) {
        return false;
    }

    // Factored formulas avoid cancellation between almost equal large radii.
    const double inner   = radius - width;
    const double area    = std::numbers::pi * width * (radius + inner);
    const double inertia = area * (radius * radius + inner * inner) * 0.25;
    const double count   = static_cast<double>(tips);
    const double force   = count * mechanics.axial_load_per_tip_n_;
    const double moment = force * eccentricity + count * mechanics.lateral_load_per_tip_n_ * height;
    const double effectiveLength = mechanics.effective_length_factor_ * height;
    const double critical = std::numbers::pi * std::numbers::pi * mechanics.modulus_mpa_ * inertia /
                            (effectiveLength * effectiveLength);
    const double stress = force / area + moment * radius / inertia;
    return critical >= mechanics.safety_factor_ * force &&
           stress * mechanics.safety_factor_ <= mechanics.allowable_stress_mpa_;
}

/**
 * @brief Resolves the least local radius for a fixed bead width and monotone load target.
 * @param mechanics Effective printed material and load factors.
 * @param width Single bead thickness.
 * @param height Unbraced member length.
 * @param eccentricity Maximum offset of the carried load.
 * @param tips Supported contact count.
 * @return A passing radius within the configured limit, or no value.
 */
std::optional<double> RequiredTreeRadius(
    const TreeSupportMechanics& mechanics,
    double                      width,
    double                      height,
    double                      eccentricity,
    std::size_t                 tips) noexcept {
    // Keep a hollow core even at the smallest supported cross-section.
    double low  = width * 1.2;
    double high = mechanics.maximum_radius_mm_;
    if (high < low || !SupportsTreeLoad(mechanics, width, high, height, eccentricity, tips)) {
        return std::nullopt;
    }
    if (SupportsTreeLoad(mechanics, width, low, height, eccentricity, tips)) {
        return low;
    }

    // Compression, bending stress, and Euler utilization all decrease as radius increases.
    for (int i = 0; i < 32; ++i) {
        const double mid = std::midpoint(low, high);
        if (SupportsTreeLoad(mechanics, width, mid, height, eccentricity, tips)) {
            high = mid;
        } else {
            low = mid;
        }
    }
    return high;
}

}
