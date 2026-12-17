/**
 * @file mesh-2d.cc
 * @brief Mesh 2d for geometry primitives.
 */

#include "mesh-2d.h"

namespace XOS::TS::Math {

/**
 * @brief Checks whether the mesh2D contains no elements.
 * @return True when the active range is empty.
 */
bool Mesh2D::Empty() const {
    return vertices_.empty() || indices_.empty();
}

/**
 * @brief Discards the current contents.
 */
void Mesh2D::Clear() {
    vertices_.clear();
    indices_.clear();
}

/**
 * @brief Counts the stored vertices.
 * @return Number of active vertices.
 */
uint32_t Mesh2D::VerticesCount() const {
    return vertices_.size();
}

/**
 * @brief Reports the number of indices.
 * @return Number of indices in the active range.
 */
uint32_t Mesh2D::IndicesCount() const {
    return indices_.size();
}

}
