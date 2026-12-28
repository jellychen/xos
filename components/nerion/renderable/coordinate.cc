/**
 * @file coordinate.cc
 * @brief Construction plane defaults and live style edits.
 */

#include "coordinate.h"

namespace XOS::Nerion {

/**
 * @brief Make the guides available to all camera layers until a caller narrows their mask.
 */
Coordinate::Coordinate() noexcept {
    layers_.EnableAll();
}

/**
 * @brief Preserve the master switch while replacing the local plane mask.
 * @param xy Select the XY plane.
 * @param xz Select the XZ plane.
 * @param yz Select the YZ plane.
 * @return This node for chained changes.
 */
Coordinate& Coordinate::SetPlanes(bool xy, bool xz, bool yz) noexcept {
    xy_ = xy;
    xz_ = xz;
    yz_ = yz;
    return *this;
}

/**
 * @brief Set a uniform logical stroke width before applying any axis-specific overrides.
 * @param width Requested logical pixel width.
 * @return This node for chained changes.
 */
Coordinate& Coordinate::SetLineWidth(float width) noexcept {
    grid_width_ = width;
    x_width_    = width;
    y_width_    = width;
    z_width_    = width;
    return *this;
}

/**
 * @brief Restore the working radius while preserving user styling.
 */
void Coordinate::Reset() noexcept {
    max_distance_ = default_distance_;
}

}  // namespace XOS::Nerion
