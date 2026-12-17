/**
 * @file nearest.cc
 * @brief Nearest for polygon soup.
 */

#include "nearest.h"

#include "picker.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup nearest from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::invalid_argument Soup == nullptr.
 */
SoupNearest::SoupNearest(const Soup* soup) : soup_(soup) {
    if (nullptr == soup_) {
        throw std::invalid_argument("soup == nullptr");
    }
}

/**
 * @brief Updates the face.
 * @param face Face to process.
 * @param offset Displacement or starting offset.
 * @param count Number of entries to process.
 */
void SoupNearest::SetFace(int face, size_t offset, size_t count) {
    face_                = face;
    face_indices_offset_ = offset;
    face_indices_count_  = count;
}

/**
 * @brief Updates the point.
 * @param point Point in model coordinates.
 */
void SoupNearest::SetPoint(const glm::vec3& point) {
    point_ = point;
}

/**
 * @brief Updates the picker result.
 * @param picker Picker.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupNearest::SetPickerResult(const SoupPicker& picker) {
    face_                = picker.GetFace();
    face_indices_offset_ = picker.GetFaceIndicesOffset();
    face_indices_count_  = picker.GetFaceIndicesCount();
    return face_ >= 0;
}

}
