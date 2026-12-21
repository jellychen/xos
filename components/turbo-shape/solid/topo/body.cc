/**
 * @file body.cc
 * @brief Queries immutable solid snapshots and rebuilds edited solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body.h"
#include "body-data.h"

namespace XOS::TS::Solid {

/**
 * @brief Borrows the full boundary for the lifetime of its snapshot.
 * @return The verified shell or an empty singleton.
 */
const Boundary& Body::Shell() const noexcept {
    static const Boundary kEmpty;
    return data_ ? data_->shell_ : kEmpty;
}

/**
 * @brief Tests the presence of a validated sweep section.
 * @return True if height edits are available.
 */
bool Body::IsExtrusion() const noexcept {
    return data_ && data_->section_;
}

/**
 * @brief Returns the face defining the stationary sketch plane.
 * @return No index when height editing is unavailable.
 */
std::optional<std::uint32_t> Body::SketchFace() const noexcept {
    return IsExtrusion() ? std::optional(data_->sketch_face_) : std::nullopt;
}

/**
 * @brief Returns the signed sweep displacement.
 * @return Height or zero on failure.
 */
double Body::Height() const noexcept {
    return data_ ? data_->height_ : 0.;
}

/**
 * @brief Reads the signed-area integral times positive depth.
 * @return Volume or zero on failure.
 */
double Body::Volume() const noexcept {
    return data_ ? data_->volume_ : 0.;
}

/**
 * @brief Reads the combined area of the trimmed faces.
 * @return Area or zero on failure.
 */
double Body::Area() const noexcept {
    return data_ ? data_->area_ : 0.;
}

/**
 * @brief Reads the uniform-density center of mass.
 * @return World position or zero on failure.
 */
glm::dvec3 Body::Centroid() const noexcept {
    return data_ ? data_->centroid_ : glm::dvec3{};
}

/**
 * @brief Exports the normalized loops for unconstrained sketch edits.
 * @return Independent profile or an empty sketch on failure.
 */
Region Body::Profile() const {
    Region result;
    if (IsExtrusion()) {
        const auto& s = *data_->section_;
        result.frame_ = s.frame_;
        result.outer_.assign(s.points_.begin(), s.points_.begin() + s.offsets_[1]);
        result.holes_.reserve(s.offsets_.size() - 2);
        for (std::size_t i = 1; i + 1 < s.offsets_.size(); ++i) {
            result.holes_.emplace_back(
                s.points_.begin() + s.offsets_[i], s.points_.begin() + s.offsets_[i + 1]);
        }
    }
    return result;
}

/**
 * @brief Shares the expensive planar work and rebuilds the spatial embedding and measurements.
 * @param height New signed displacement.
 * @return New snapshot, current snapshot for a no-op, or a diagnostic.
 */
Body Body::WithHeight(double height) const {
    if (data_ && !data_->section_) {
        return Body(BodyStatus::NOT_EXTRUSION);
    }
    if (!data_ || height == data_->height_) {
        return *this;
    }
    auto body         = std::make_shared<Detail::BodyData>();
    body->section_    = data_->section_;
    const auto result = Detail::SweepSection(*body, height);
    return result == BodyStatus::SUCCESS ? Body(std::move(body)) : Body(result);
}

/**
 * @brief Borrows triangle indices associated with the exact shell vertices.
 * @return Oriented connectivity or an empty span.
 */
std::span<const glm::uvec3> Body::Triangles() const noexcept {
    return data_ ? std::span(data_->triangles_) : std::span<const glm::uvec3>{};
}

/**
 * @brief Borrows source face indices in render order.
 * @return Triangle labels or an empty span.
 */
std::span<const std::uint32_t> Body::TriangleFaces() const noexcept {
    return data_ ? std::span(data_->labels_) : std::span<const std::uint32_t>{};
}

}
