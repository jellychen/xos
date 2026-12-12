/**
 * @file
 * @brief Supplies fail-closed mechanical entry points for builds without support physics.
 */

#include "tree-load-path.h"
#include "tree-section-load.h"
#include "web-section-load.h"

#include <limits>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Declines calibrated sizing of a routed tree in a geometry-only build.
 * @return PHYSICS_UNAVAILABLE before modifying the tree.
 */
SliceError SizeLoadedTree(
    std::span<const Layer>,
    const SupportMechanics&,
    double,
    StopToken,
    std::vector<std::vector<SupportBranch>>&) {
    return {ErrorCode::PHYSICS_UNAVAILABLE, "This slicer build does not include support physics."};
}

/**
 * @brief Supplies an empty design case when the web solver is omitted.
 * @return Inactive section demand. Public job validation rejects requests for this solver.
 */
WebSectionLoad WebSectionLoad::FromContacts(
    const SupportMechanics&,
    std::size_t,
    double,
    double,
    double) noexcept {
    return {};
}

/**
 * @brief Declines qualification of a web without a solver.
 * @return Zero capacity margin.
 */
double WebSectionLoad::Margin(double, double) const noexcept {
    return 0.0;
}

/**
 * @brief Declines shortening a web without a solver.
 * @return No finite admissible length.
 */
double WebSectionLoad::MinimumLength(double) const noexcept {
    return std::numeric_limits<double>::infinity();
}

/**
 * @brief Declines qualification of a tube without the calibrated solver.
 * @return False.
 */
bool SupportsTreeLoad(
    const SupportMechanics&,
    double,
    double,
    double,
    double,
    std::size_t) noexcept {
    return false;
}

/**
 * @brief Declines radius selection without the calibrated solver.
 * @return Empty radius.
 */
std::optional<double>
RequiredTreeRadius(const SupportMechanics&, double, double, double, std::size_t) noexcept {
    return std::nullopt;
}

}
