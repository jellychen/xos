/**
 * @file voxels.cc
 * @brief Voxels for volume modeling.
 */

#include "voxels.h"

#include "distance-grid.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Initializes the voxels from the supplied parameters.
 * @param ptr Pointer to the referenced object.
 */
Voxels::Voxels(const Detail::DistanceGridPtr& ptr) {
    operator=(ptr);
}

/**
 * @brief Initializes the voxels from the supplied parameters.
 * @param ptr Pointer to the referenced object.
 */
Voxels::Voxels(Detail::DistanceGridPtr&& ptr) {
    operator=(std::move(ptr));
}

/**
 * @brief Constructs the voxels from an existing instance.
 * @param other Instance to copy or compare.
 */
Voxels::Voxels(const Voxels& other) {
    operator=(other);
}

/**
 * @brief Transfers the voxels state from another instance.
 * @param other Instance whose contents can be moved.
 */
Voxels::Voxels(Voxels&& other) {
    operator=(std::move(other));
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param ptr Pointer to the referenced object.
 * @return Reference to the updated instance.
 */
Voxels& Voxels::operator=(const Detail::DistanceGridPtr& ptr) {
    grid_ = ptr;
    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param ptr Pointer to the referenced object.
 * @return Reference to the updated instance.
 */
Voxels& Voxels::operator=(Detail::DistanceGridPtr&& ptr) {
    grid_ = std::move(ptr);
    return *this;
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
Voxels& Voxels::operator=(const Voxels& other) {
    if (&other != this) {
        grid_ = other.grid_;
    }

    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
Voxels& Voxels::operator=(Voxels&& other) {
    grid_ = std::move(other.grid_);
    return *this;
}

/**
 * @brief Checks whether the voxels contains no elements.
 * @return True when the active range is empty.
 */
bool Voxels::Empty() const {
    return !grid_ || grid_->Empty();
}

/**
 * @brief Discards the current contents.
 * @return True if the requested operation succeeds.
 */
bool Voxels::Clear() {
    if (grid_) {
        grid_->Clear();
        return true;
    }

    return false;
}

/**
 * @brief Returns the current displacement.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool Voxels::Offset(float offset) {
    if (std::isfinite(offset) && !XOS::TS::Base::IsZero(offset) && grid_ && !grid_->Empty()) {
        grid_->Offset(offset);
        return true;
    }

    return false;
}

/**
 * @brief Applies a Laplacian smoothing step to the active distance field.
 * @return True if the requested operation succeeds.
 */
bool Voxels::Laplacian() {
    if (grid_ && !grid_->Empty()) {
        grid_->Laplacian();
        return true;
    }

    return false;
}

/**
 * @brief Detaches shared distance samples before changing local connectivity.
 * @return True if ambiguous cells required sign corrections.
 */
bool Voxels::ResolveAmbiguities() {
    if (Empty()) {
        return false;
    }
    if (grid_.use_count() > 1) {
        grid_ = std::make_shared<Detail::DistanceGrid>(*grid_);
    }
    return grid_->ResolveAmbiguities();
}

/**
 * @brief Retrieves the signed flood fill of the voxels.
 * @return True if the requested operation succeeds.
 */
bool Voxels::SignedFloodFill() {
    if (grid_ && !grid_->Empty()) {
        grid_->FloodFill();
        return true;
    }

    return false;
}

/**
 * @brief Retrieves the deep clone of the voxels.
 * @return Deep clone.
 */
Voxels Voxels::DeepClone() const {
    if (grid_) {
        return Voxels(std::make_shared<Detail::DistanceGrid>(*grid_));
    }

    return {};
}

}
