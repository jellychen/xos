/**
 * @file csg.cc
 * @brief Combines signed bands without consuming either operand.
 */

#include "csg.h"

#include "distance-grid.h"

namespace XOS::TS {

/**
 * @brief Combines the two inputs into a single result.
 * @param a First operand.
 * @param b Second operand.
 * @param result Destination for the result.
 * @param intersection Flag controlling intersection.
 * @param difference Flag controlling difference.
 * @return True if the requested operation succeeds.
 */
bool VoxelsCSGBoolean::Combine(
    Voxels* a,
    Voxels* b,
    Voxels* result,
    bool    intersection,
    bool    difference) {
    if (!a || !b || !result || !a->grid_ || !b->grid_ ||
        a->grid_->Spacing() != b->grid_->Spacing()) {
        return false;
    }
    const auto step = a->grid_->Spacing();
    auto       grid = std::make_shared<Detail::DistanceGrid>(
        step, std::min(a->grid_->Limit(), b->grid_->Limit()) / step);
    grid->Combine(*a->grid_, *b->grid_, intersection, difference);
    result->grid_ = std::move(grid);
    return true;
}

/**
 * @brief Computes the occupied region covered by either operand.
 * @param a First operand.
 * @param b Second operand.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool VoxelsCSGBoolean::Union(Voxels* a, Voxels* b, Voxels* result) {
    return Combine(a, b, result, false, false);
}

/**
 * @brief Computes the common region of the two inputs.
 * @param a First operand.
 * @param b Second operand.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool VoxelsCSGBoolean::Intersection(Voxels* a, Voxels* b, Voxels* result) {
    return Combine(a, b, result, true, false);
}

/**
 * @brief Subtracts the occupied region of the second input from the first.
 * @param a First operand.
 * @param b Second operand.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool VoxelsCSGBoolean::Difference(Voxels* a, Voxels* b, Voxels* result) {
    return Combine(a, b, result, false, true);
}
}
