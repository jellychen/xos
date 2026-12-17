/**
 * @file picker.cc
 * @brief Picker for polygon soup.
 */

#include "picker.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup indexer picker from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::invalid_argument Soup is invalid.
 */
SoupIndexerPicker::SoupIndexerPicker(Soup* soup) : soup_picker_(soup) {
    if (!soup) {
        throw std::invalid_argument("soup is invalid");
    }
    soup_ = soup;
}

/**
 * @brief Builds the soup indexer picker from the current inputs.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupIndexerPicker::Build() {
    tree_ = nullptr;

    if (!soup_ || soup_->Empty()) {
        return false;
    }

    tree_ = std::make_unique<XOS::TS::Math3D::AABB::Tree>();

    soup_->CalcFacesVerticesStartIfNeed();

    auto facesCount = soup_->FacesCount();
    for (size_t i = 0; i < facesCount; ++i) {
        auto box = FaceBox(i);
        if (box.Empty()) {
            continue;
        }

        tree_->Add(box, (long)i);
    }

    return true;
}

/**
 * @brief Retrieves the face.
 * @return Computed int.
 */
int SoupIndexerPicker::GetFace() const {
    return soup_picker_.GetFace();
}

/**
 * @brief Retrieves the face indices offset.
 * @return Face indices offset.
 */
size_t SoupIndexerPicker::GetFaceIndicesOffset() const {
    return soup_picker_.GetFaceIndicesOffset();
}

/**
 * @brief Retrieves the face indices count.
 * @return Number of get face indices in the active range.
 */
size_t SoupIndexerPicker::GetFaceIndicesCount() const {
    return soup_picker_.GetFaceIndicesCount();
}

/**
 * @brief Retrieves the intersect.
 * @return Borrowed intersect reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& SoupIndexerPicker::GetIntersect() const {
    return soup_picker_.GetIntersect();
}

/**
 * @brief Measures the distance in model coordinates.
 * @return Distance.
 */
float SoupIndexerPicker::GetDistance() const {
    return soup_picker_.GetDistance();
}

/**
 * @brief Computes a bounding box for the indexed face.
 * @param faceIndex Zero-based polygon index.
 * @return Face box.
 */
XOS::TS::Math3D::AABB::Box SoupIndexerPicker::FaceBox(uint32_t faceIndex) const {
    if (!soup_ || soup_->Empty()) {
        return {};
    }

    const auto& vertices           = soup_->Vertices();
    const auto& facesVerticesStart = soup_->FacesVerticesStart();
    const auto& facesVerticesCount = soup_->FacesVerticesCount();
    const auto& facesIndices       = soup_->FacesIndices();
    const auto  facesCount         = facesVerticesCount.Count();
    if (faceIndex >= facesCount) {
        return {};
    }

    XOS::TS::Math3D::AABB::Box box;
    auto                       start = facesVerticesStart[faceIndex];
    auto                       count = facesVerticesCount[faceIndex];
    for (size_t i = 0; i < count; ++i) {
        box.UpdateMinMax(vertices[facesIndices[start + i]]);
    }

    return box;
}

}
