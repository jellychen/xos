/**
 * @file text-spec.h
 * @brief Editable single-line type in document units. Never deserialize a font path.
 */
#ifndef APP_SR3D_MODEL_TEXT_SPEC_H
#define APP_SR3D_MODEL_TEXT_SPEC_H

#include <string>
#include <memory>

namespace XOS::Sr3d::Detail {
struct MeshVersion;

struct TextSpec {
    std::string content_ = "Text";
    std::string face_;
    float       size_      = 80;
    float       tolerance_ = .1f;
    int         segments_  = 16;
    bool        extrude_   = true;
    float       depth_     = 8;
    int         rim_       = 0;
    float       radius_    = 1;
    int         rounds_    = 4;

    bool operator==(const TextSpec&) const = default;

    [[nodiscard]] bool Valid() const {
        return !content_.empty() && content_.size() <= 512 && face_.size() <= 1024 &&
               size_ >= .01f && size_ <= 100000 && tolerance_ >= 0 && tolerance_ <= 10000 &&
               segments_ >= 1 && segments_ <= 16 && depth_ >= .001f && depth_ <= 100000 &&
               rim_ >= 0 && rim_ <= 2 && radius_ > 0 && radius_ <= 50000 && rounds_ >= 2 &&
               rounds_ <= 256;
    }
};

/** @brief Resolve by catalog identity on a worker and center the ink bounds at the origin. */
[[nodiscard]] std::shared_ptr<const MeshVersion> MakeTextMesh(TextSpec spec);
}
#endif
