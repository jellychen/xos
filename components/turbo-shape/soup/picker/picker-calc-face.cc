/**
 * @file picker-calc-face.cc
 * @brief Picker calc face for polygon soup.
 */

#include "picker.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Calculates the face center.
 * @param offset Displacement or starting offset.
 * @param count Number of entries to process.
 * @return Face center.
 */
glm::vec3 SoupPicker::CalcFaceCenter(size_t offset, size_t count) const {
    if (!soup_ || soup_->Empty() || count < 3) {
        return {};
    }

    const auto& vertices     = soup_->Vertices();
    const auto& facesIndices = soup_->FacesIndices();

    if (offset > facesIndices.Count() || count > facesIndices.Count() - offset) {
        return {};
    }

    glm::vec3 center = {0, 0, 0};
    for (size_t i = 0; i < count; ++i) {
        const auto index = facesIndices[offset + i];
        if (index >= vertices.Count()) {
            return {};
        }
        center += vertices[index];
    }
    center = center * (1.0f / count);

    return center;
}

/**
 * @brief Calculates the face normal.
 * @param offset Displacement or starting offset.
 * @param count Number of entries to process.
 * @return Face normal.
 */
glm::vec3 SoupPicker::CalcFaceNormal(size_t offset, size_t count) const {
    if (!soup_ || soup_->Empty() || count < 3) {
        return {};
    }

    const auto& vertices     = soup_->Vertices();
    const auto& facesIndices = soup_->FacesIndices();

    if (offset > facesIndices.Count() || count > facesIndices.Count() - offset) {
        return {};
    }

    glm::vec3 normal = {0, 0, 0};
    for (size_t i = 0; i < count; ++i) {
        const auto a0 = facesIndices[offset + i];
        const auto b0 = facesIndices[offset + (i + 1) % count];
        if (a0 >= vertices.Count() || b0 >= vertices.Count()) {
            return {};
        }
        const auto& a = vertices[a0];
        const auto& b = vertices[b0];
        normal += glm::cross(a, b);
    }

    const auto length = glm::length(normal);
    return XOS::TS::Base::IsZero(length) ? glm::vec3(0) : normal / length;
}

}
