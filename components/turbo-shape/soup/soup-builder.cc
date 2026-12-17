/**
 * @file soup-builder.cc
 * @brief Soup builder for polygon soup.
 */

#include "soup-builder.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup builder from the supplied parameters.
 * @param verticesCount Number of stored vertices.
 * @param indicesCount Number of valid index entries.
 * @param facesCount Number of polygons.
 * @throws std::invalid_argument Arguments error.
 */
SoupBuilder::SoupBuilder(size_t verticesCount, size_t indicesCount, size_t facesCount)
    : vertices_count_(verticesCount), indices_count_(indicesCount), faces_count_(facesCount) {
    if (verticesCount < 3 || indicesCount < 3 || facesCount < 1) {
        throw std::invalid_argument("arguments error");
    }

    vertices_buffer_     = std::make_unique_for_overwrite<Span::Vec3F32[]>(verticesCount);
    indices_             = std::make_unique_for_overwrite<uint32_t[]>(indicesCount);
    faces_indices_count_ = std::make_unique_for_overwrite<uint32_t[]>(facesCount);
}

/**
 * @brief Retrieves the create of the soup builder.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> SoupBuilder::Create() {
    if (!vertices_buffer_ || !indices_ || !faces_indices_count_) {
        return nullptr;
    }

    auto soup = std::make_shared<Soup>();
    soup->SetVertices(vertices_buffer_.release(), sizeof(Span::Vec3F32) * vertices_count_);
    soup->SetFacesIndices(indices_.release(), sizeof(uint32_t) * indices_count_);
    soup->SetFacesVerticesCount(faces_indices_count_.release(), sizeof(uint32_t) * faces_count_);
    return soup;
}

/**
 * @brief Provides the vertices in storage or incident order.
 * @return Borrowed pointer to the vertices, valid while its owner retains the storage.
 */
float* SoupBuilder::Vertices() const {
    return vertices_buffer_ ? glm::value_ptr(vertices_buffer_[0]) : nullptr;
}

/**
 * @brief Retrieves the faces indices of the soup builder.
 * @return Borrowed pointer to the faces indices, valid while its owner retains the storage.
 */
uint32_t* SoupBuilder::FacesIndices() const {
    return indices_.get();
}

/**
 * @brief Reports the number of faces indices.
 * @return Borrowed pointer to the faces indices count, valid while its owner retains the storage.
 */
uint32_t* SoupBuilder::FacesIndicesCount() const {
    return faces_indices_count_.get();
}

}
