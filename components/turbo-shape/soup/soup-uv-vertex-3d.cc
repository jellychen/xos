/**
 * @file soup-uv-vertex-3d.cc
 * @brief Soup uv vertex 3d for polygon soup.
 */

#include "soup-uv-vertex-3d.h"

#include "soup-uv-vertex-duplicate-filter.h"
#include "soup-face-iterator.h"

namespace XOS::TS {

/**
 * @brief Constructs the soup UV vertex3D from an existing instance.
 * @param other Instance to copy or compare.
 */
SoupUVVertex3D::SoupUVVertex3D(const SoupUVVertex3D& other) {
    operator=(other);
}

/**
 * @brief Transfers the soup UV vertex3D state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupUVVertex3D::SoupUVVertex3D(SoupUVVertex3D&& other) {
    operator=(std::move(other));
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
SoupUVVertex3D& SoupUVVertex3D::operator=(const SoupUVVertex3D& other) {
    if (this == &other) {
        return *this;
    }
    points_ = other.points_;
    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupUVVertex3D& SoupUVVertex3D::operator=(SoupUVVertex3D&& other) {
    points_ = std::move(other.points_);
    return *this;
}

/**
 * @brief Builds the soup UV vertex3D from the current inputs.
 * @param soup Borrowed polygon soup.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupUVVertex3D::Build(const Soup& soup) {
    Clear();

    SoupUVVertexDuplicateFilter filter;

    if (soup.HasVerticesUV()) {
        SoupFaceIterator faceIterator(&soup);
        if (faceIterator.Empty()) {
            return false;
        }

        while (true) {
            auto indices      = faceIterator.GetVerticesIndicesBuffer();
            auto indicesCount = faceIterator.GetVerticesCount();
            for (int i = 0; i < indicesCount; ++i) {
                const auto& uv = soup.vertices_uv_.At(indices[i]);
                if (std::isnan(uv.x) || std::isnan(uv.y)) {
                    continue;
                }

                if (filter.IsExist(uv)) {
                    continue;
                }
                points_.emplace_back(glm::vec3(uv, 0.0f));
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
                const auto& uv = soup.faces_vertices_uv_.At(offset + i);
                if (std::isnan(uv.x) || std::isnan(uv.y)) {
                    continue;
                }

                if (filter.IsExist(uv)) {
                    continue;
                }
                points_.emplace_back(glm::vec3(uv, 0.0f));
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
 * @brief Provides the ordered control points.
 * @return Borrowed points reference, valid while the underlying storage is unchanged.
 */
const std::vector<glm::vec3>& SoupUVVertex3D::Points() const {
    return points_;
}

/**
 * @brief Discards the current contents.
 */
void SoupUVVertex3D::Clear() {
    points_.clear();
}

/**
 * @brief Checks whether the soup UV vertex3D contains no elements.
 * @return True when the active range is empty.
 */
bool SoupUVVertex3D::Empty() const {
    return points_.empty();
}

}
