/**
 * @file picker.cc
 * @brief Picker for polygon soup.
 */

#include "picker.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup picker from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::invalid_argument Soup nullptr.
 */
SoupPicker::SoupPicker(Soup* soup) : soup_(soup) {
    if (nullptr == soup_) {
        throw std::invalid_argument("soup nullptr");
    }
}

/**
 * @brief Restores the initial state.
 */
void SoupPicker::Reset() {
    face_                = -1;
    face_indices_offset_ = 0;
    face_indices_count_  = 0;
    distance_            = std::numeric_limits<float>::max();
    intersect_           = glm::vec3(0, 0, 0);
}

/**
 * @brief Retrieves the face.
 * @return Computed int.
 */
int SoupPicker::GetFace() const {
    return face_;
}

/**
 * @brief Retrieves the face indices offset.
 * @return Face indices offset.
 */
size_t SoupPicker::GetFaceIndicesOffset() const {
    return face_indices_offset_;
}

/**
 * @brief Retrieves the face indices count.
 * @return Number of get face indices in the active range.
 */
size_t SoupPicker::GetFaceIndicesCount() const {
    return face_indices_count_;
}

/**
 * @brief Retrieves the intersect.
 * @return Borrowed intersect reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& SoupPicker::GetIntersect() const {
    return intersect_;
}

/**
 * @brief Measures the distance in model coordinates.
 * @return Distance.
 */
float SoupPicker::GetDistance() const {
    return distance_;
}

}
