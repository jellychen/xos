/**
 * @file soup-face-iterator.cc
 * @brief Soup face iterator for polygon soup.
 */

#include "soup-face-iterator.h"

#include "soup.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup face iterator from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::runtime_error Soup is invalidata.
 */
SoupFaceIterator::SoupFaceIterator(const Soup* soup) : soup_(soup) {
    if (nullptr == soup) {
        throw std::runtime_error("soup is invalidata");
    }
}

/**
 * @brief Checks whether the soup face iterator contains no elements.
 * @return True when the active range is empty.
 */
bool SoupFaceIterator::Empty() const {
    return !soup_ || soup_->Empty();
}

/**
 * @brief Reports the number of stored elements.
 * @return Number of stored elements.
 */
size_t SoupFaceIterator::Count() const {
    if (soup_) {
        return soup_->FacesCount();
    }

    return 0;
}

/**
 * @brief Completes pending work and updates the shared completion state.
 * @return True if the requested operation succeeds.
 */
bool SoupFaceIterator::Finish() const {
    if (!soup_) {
        return true;
    }
    const auto count = soup_->FacesCount();
    return face_index_ >= count || count - face_index_ <= 1;
}

/**
 * @brief Advances the traversal to its next element.
 * @return True if another element is available.
 */
bool SoupFaceIterator::Next() {
    if (Finish()) {
        return false;
    }
    offset_ += soup_->faces_vertices_count_[face_index_];
    face_index_++;
    return true;
}

/**
 * @brief Resets the cur.
 */
void SoupFaceIterator::ResetCur() {
    offset_     = 0;
    face_index_ = 0;
}

/**
 * @brief Restores the initial state.
 */
void SoupFaceIterator::Reset() {
    offset_     = 0;
    face_index_ = 0;
    soup_       = nullptr;
}

/**
 * @brief Retrieves the index of the soup face iterator.
 * @return Zero-based index in the owning container.
 */
size_t SoupFaceIterator::Index() const {
    return face_index_;
}

/**
 * @brief Retrieves the vertices indices buffer offset.
 * @return Vertices indices buffer offset.
 */
uint32_t SoupFaceIterator::GetVerticesIndicesBufferOffset() const {
    if (!soup_ || face_index_ >= soup_->FacesCount()) {
        return 0;
    }

    auto offset = offset_;
    if (!soup_->faces_vertices_start_.Empty()) {
        offset = soup_->faces_vertices_start_[face_index_];
    }

    return offset;
}

/**
 * @brief Retrieves the vertices indices buffer.
 * @return Borrowed pointer to the vertices indices buffer, valid while its owner retains the
 *     storage.
 */
const uint32_t* SoupFaceIterator::GetVerticesIndicesBuffer() const {
    if (!soup_ || face_index_ >= soup_->FacesCount()) {
        return nullptr;
    }

    auto offset = offset_;
    if (!soup_->faces_vertices_start_.Empty()) {
        offset = soup_->faces_vertices_start_[face_index_];
    }
    const auto count = soup_->faces_vertices_count_[face_index_];
    if (count == 0 || offset > soup_->faces_indices_.Count() ||
        count > soup_->faces_indices_.Count() - offset) {
        return nullptr;
    }

    return soup_->faces_indices_.Data() + offset;
}

/**
 * @brief Retrieves the vertices count.
 * @return Number of get vertices in the active range.
 */
uint32_t SoupFaceIterator::GetVerticesCount() const {
    if (!soup_ || face_index_ >= soup_->FacesCount()) {
        return 0;
    }

    return soup_->faces_vertices_count_[face_index_];
}

/**
 * @brief Measures the area of the supplied geometry.
 * @return Computed float.
 */
float SoupFaceIterator::Area() const {
    auto indices = GetVerticesIndicesBuffer();
    auto count   = GetVerticesCount();
    if (!indices || count < 3) {
        return 0;
    }

    glm::vec3 area = {0, 0, 0};
    for (decltype(count) i = 0; i < count; ++i) {
        decltype(count) j = (i + 1) % count;
        const auto&     a = soup_->GetPosition(indices[i]);
        const auto&     b = soup_->GetPosition(indices[j]);
        area += glm::cross(a, b);
    }

    return 0.5f * glm::length(area);
}

/**
 * @brief Calculates the AABB.
 * @return Computed box.
 */
XOS::TS::Math3D::AABB::Box SoupFaceIterator::CalcAABB() const {
    auto indices = GetVerticesIndicesBuffer();
    auto count   = GetVerticesCount();
    if (!indices) {
        return {};
    }

    XOS::TS::Math3D::AABB::Box box;
    for (decltype(count) i = 0; i < count; ++i) {
        box.Grow(soup_->GetPosition(indices[i]));
    }

    return box;
}

}
