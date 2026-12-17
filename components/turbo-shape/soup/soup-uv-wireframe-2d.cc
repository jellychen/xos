/**
 * @file soup-uv-wireframe-2d.cc
 * @brief Soup uv wireframe 2d for polygon soup.
 */

#include "soup-uv-wireframe-2d.h"

#include "soup-uv-wireframe-duplicate-filter.h"
#include "soup-face-iterator.h"

namespace XOS::TS {

/**
 * @brief Constructs the soup UV wireframe2D from an existing instance.
 * @param other Instance to copy or compare.
 */
SoupUVWireframe2D::SoupUVWireframe2D(const SoupUVWireframe2D& other) {
    operator=(other);
}

/**
 * @brief Transfers the soup UV wireframe2D state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupUVWireframe2D::SoupUVWireframe2D(SoupUVWireframe2D&& other) {
    operator=(std::move(other));
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
SoupUVWireframe2D& SoupUVWireframe2D::operator=(const SoupUVWireframe2D& other) {
    if (this != &other) {
        lines_points_ = other.lines_points_;
    }

    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupUVWireframe2D& SoupUVWireframe2D::operator=(SoupUVWireframe2D&& other) {
    lines_points_ = std::move(other.lines_points_);
    return *this;
}

/**
 * @brief Builds the soup UV wireframe2D from the current inputs.
 * @param soup Borrowed polygon soup.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupUVWireframe2D::Build(const Soup& soup) {
    Clear();

    SoupUVWireframeDuplicateFilter filter;

    if (soup.HasVerticesUV()) {
        SoupFaceIterator faceIterator(&soup);
        if (faceIterator.Empty()) {
            return false;
        }

        while (true) {
            auto indices      = faceIterator.GetVerticesIndicesBuffer();
            auto indicesCount = faceIterator.GetVerticesCount();
            for (int i = 0; i < indicesCount; ++i) {
                const auto  j   = (i + 1) % indicesCount;
                const auto  a   = indices[i];
                const auto  b   = indices[j];
                const auto& uv0 = soup.vertices_uv_.At(a);
                const auto& uv1 = soup.vertices_uv_.At(b);
                if (std::isnan(uv0.x) || std::isnan(uv0.y) || std::isnan(uv1.x) ||
                    std::isnan(uv1.y)) {
                    continue;
                }

                if (filter.IsExist(uv0, uv1)) {
                    continue;
                }
                lines_points_.emplace_back(uv0);
                lines_points_.emplace_back(uv1);
            }

            if (!faceIterator.Next()) {
                break;
            }
        }

        return true;
    }

    if (soup.HasFacesVerticesUV()) {
        SoupFaceIterator faceIterator(&soup);
        if (faceIterator.Empty()) {
            return false;
        }

        while (true) {
            auto offset       = faceIterator.GetVerticesIndicesBufferOffset();
            auto indicesCount = faceIterator.GetVerticesCount();
            for (int i = 0; i < indicesCount; ++i) {
                const auto  j   = (i + 1) % indicesCount;
                const auto  a   = offset + i;
                const auto  b   = offset + j;
                const auto& uv0 = soup.faces_vertices_uv_.At(a);
                const auto& uv1 = soup.faces_vertices_uv_.At(b);
                if (std::isnan(uv0.x) || std::isnan(uv0.y) || std::isnan(uv1.x) ||
                    std::isnan(uv1.y)) {
                    continue;
                }

                if (filter.IsExist(uv0, uv1)) {
                    continue;
                }
                lines_points_.emplace_back(uv0);
                lines_points_.emplace_back(uv1);
            }

            if (!faceIterator.Next()) {
                break;
            }
        }

        return true;
    }

    return false;
}

/**
 * @brief Retrieves the lines points of the soup UV wireframe2D.
 * @return Borrowed lines points reference, valid while the underlying storage is unchanged.
 */
const std::vector<glm::vec2>& SoupUVWireframe2D::LinesPoints() const {
    return lines_points_;
}

/**
 * @brief Discards the current contents.
 */
void SoupUVWireframe2D::Clear() {
    lines_points_.clear();
}

/**
 * @brief Checks whether the soup UV wireframe2D contains no elements.
 * @return True when the active range is empty.
 */
bool SoupUVWireframe2D::Empty() const {
    return lines_points_.empty();
}

}
