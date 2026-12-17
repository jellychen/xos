/**
 * @file tris-builder.cc
 * @brief Tris builder for triangle mesh.
 */

#include "tris-builder.h"

namespace XOS::TS {

/**
 * @brief Initializes the tris builder with its default state.
 */
TrisBuilder::TrisBuilder() {
    tris_ = std::make_shared<Tris>();
}

/**
 * @brief Reserves space for the input positions.
 * @param count Number of entries to process.
 */
void TrisBuilder::PreallocVerticesMem(size_t count) {
    if (count > 0) {
        tris_->vertices_.reserve(count);
    }
}

/**
 * @brief Reserves space for triangle corner indices.
 * @param count Number of entries to process.
 */
void TrisBuilder::PreallocIndicesMem(size_t count) {
    if (count) {
        tris_->indices_.reserve(count);
    }
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void TrisBuilder::AddVertex(float x, float y, float z) {
    tris_->vertices_.emplace_back(glm::vec3(x, y, z));
}

/**
 * @brief Appends the vertex.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void TrisBuilder::AppendVertex(float x, float y, float z) {
    AddVertex(x, y, z);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param point Point in model coordinates.
 */
void TrisBuilder::AddVertex(const glm::vec3& point) {
    tris_->vertices_.emplace_back(point);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param i0 Int used for this operation.
 * @param i1 Int used for this operation.
 * @param i2 Int used for this operation.
 */
void TrisBuilder::AddFace(int i0, int i1, int i2) {
    if (i0 < 0 || i1 < 0 || i2 < 0) {
        return;
    }

    if (i0 == i1) {
        return;
    }
    if (i0 == i2) {
        return;
    }
    if (i1 == i2) {
        return;
    }
    tris_->indices_.emplace_back(i0);
    tris_->indices_.emplace_back(i1);
    tris_->indices_.emplace_back(i2);
}

/**
 * @brief Submits the supplied work for execution.
 * @return Shared ownership of the resulting tris.
 */
std::shared_ptr<Tris> TrisBuilder::Commit() {
    return std::move(tris_);
}

}
