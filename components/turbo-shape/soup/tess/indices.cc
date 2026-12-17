/**
 * @file indices.cc
 * @brief Indices for polygon soup.
 */

#include "indices.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup triangles indices container with its default state.
 */
SoupTrianglesIndicesContainer::SoupTrianglesIndicesContainer() {
}

/**
 * @brief Transfers the soup triangles indices container state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupTrianglesIndicesContainer::SoupTrianglesIndicesContainer(
    SoupTrianglesIndicesContainer&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupTrianglesIndicesContainer& SoupTrianglesIndicesContainer::operator=(
    SoupTrianglesIndicesContainer&& other) {
    indices_            = std::move(other.indices_);
    triangle_uv_        = std::move(other.triangle_uv_);
    face_indices_start_ = std::move(other.face_indices_start_);
    face_indices_count_ = std::move(other.face_indices_count_);
    return *this;
}

/**
 * @brief Returns the scratch buffer for this thread.
 * @param clear Whether to discard the previous entries before returning the buffer.
 * @return Borrowed storage valid until the calling thread exits.
 */
SoupTrianglesIndicesContainer* SoupTrianglesIndicesContainer::Singleton(bool clear) {
    /*
     * Per-thread ownership prevents concurrent triangulators from clearing
     * each other's scratch storage. Capacity grows with actual demand.
     */
    thread_local SoupTrianglesIndicesContainer scratch;
    if (clear) {
        scratch.Clear();
    }

    return &scratch;
}

/**
 * @brief Clears the scratch buffer owned by the calling thread.
 */
void SoupTrianglesIndicesContainer::SingletonClear() {
    Singleton(true);
}

/**
 * @brief Checks whether the soup triangles indices container contains no elements.
 * @return True when the active range is empty.
 */
bool SoupTrianglesIndicesContainer::Empty() const {
    return indices_.Empty();
}

/**
 * @brief Discards the current contents.
 */
void SoupTrianglesIndicesContainer::Clear() {
    indices_.ClearWithoutFreeMem();
    triangle_uv_.ClearWithoutFreeMem();
    face_indices_start_.ClearWithoutFreeMem();
    face_indices_count_.ClearWithoutFreeMem();
}

/**
 * @brief Counts the stored polygons.
 * @return Number of active polygons.
 */
size_t SoupTrianglesIndicesContainer::FacesCount() const {
    return indices_.Count() / 3;
}

}
