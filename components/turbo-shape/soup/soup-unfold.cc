/**
 * @file soup-unfold.cc
 * @brief Soup unfold for polygon soup.
 */

#include "soup-unfold.h"

namespace XOS::TS {

/**
 * @brief Computes a planar parameterization of the selected faces.
 * @param soup Polygon soup borrowed for the operation.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool SoupUnfold::Unfold(const Soup* soup, Soup* result) {
    if (!soup || soup == result || soup->Empty() || !soup->HasFacesVerticesUV() || !result) {
        return false;
    }

    soup_ = soup;

    result->Clear();

    size_t facesIndicesCount = soup->faces_indices_.Count();
    size_t newVerticesCount  = facesIndicesCount;

    Build(newVerticesCount, facesIndicesCount);

    size_t offset = 0;
    for (size_t i = 0; i < facesIndicesCount; ++i) {
        size_t a = soup->faces_indices_[i];
        CopyVNC(offset, a);
        CopyUV(offset, i);
        faces_indices_[i] = offset;
        offset++;
    }

    result->vertices_             = std::move(vertices_);
    result->vertices_normal_      = std::move(vertices_normal_);
    result->vertices_color_       = std::move(vertices_color_);
    result->vertices_uv_          = std::move(vertices_uv_);
    result->faces_indices_        = std::move(faces_indices_);
    result->faces_normal_         = soup->faces_normal_;
    result->faces_vertices_start_ = soup->faces_vertices_start_;
    result->faces_vertices_count_ = soup->faces_vertices_count_;

    return true;
}

/**
 * @brief Builds the soup unfold from the current inputs.
 * @param verticesCount Number of stored vertices.
 * @param facesIndicesCount Faces indices count.
 */
void SoupUnfold::Build(size_t verticesCount, size_t facesIndicesCount) {
    vertices_.Resize(verticesCount);
    vertices_uv_.Resize(verticesCount);
    faces_indices_.Resize(facesIndicesCount);

    if (!soup_->vertices_normal_.Empty()) {
        vertices_normal_.Resize(verticesCount);
    }

    if (!soup_->vertices_color_.Empty()) {
        vertices_color_.Resize(verticesCount);
    }
}

/**
 * @brief Copies the vnc.
 * @param dst Destination position or buffer.
 * @param src Source position or buffer.
 */
void SoupUnfold::CopyVNC(size_t dst, size_t src) {
    if (!vertices_.Empty()) {
        vertices_[dst] = soup_->vertices_[src];
    }

    if (!vertices_normal_.Empty()) {
        vertices_normal_[dst] = soup_->vertices_normal_[src];
    }

    if (!vertices_color_.Empty()) {
        vertices_color_[dst] = soup_->vertices_color_[src];
    }
}

/**
 * @brief Copies the UV.
 * @param dst Destination position or buffer.
 * @param src Source position or buffer.
 */
void SoupUnfold::CopyUV(size_t dst, size_t src) {
    vertices_uv_[dst] = soup_->faces_vertices_uv_[src];
}

}
