/**
 * @file joint-palette-cache.cc
 * @brief Builds and shares exact mesh-local joint palettes for one scene collection.
 */

#include "joint-palette-cache.h"

#include "object-transform.h"
#include "skin.h"

#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

#include <cstring>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Build local joint matrices so the mesh model transform can be applied on the GPU.
 * @param skin Binding that selects joint nodes and their inverse bind matrices.
 * @param model Model transform defining the coordinate space of the resulting palette.
 * @return Deformation matrices in the binding's original joint order.
 * @throws std::invalid_argument When the binding is invalid or a joint has expired.
 */
[[nodiscard]] std::vector<Matrix> BuildJointPalette(const Skin& skin, const Matrix& model) {
    // Respect both the joint count in the model and the native uniform capacity.
    if (skin.joints_.size() != skin.inverse_bind_.size() || skin.joints_.size() > Skin::capacity_) {
        throw std::invalid_argument("Invalid joint palette");
    }

    const Matrix        inverseModel = glm::inverse(model);
    std::vector<Matrix> palette;
    palette.reserve(skin.joints_.size());
    // Resolve the joint world transforms separately from the visible camera traversal.
    for (std::size_t i = 0; i < skin.joints_.size(); ++i) {
        const auto joint = skin.joints_[i].lock();
        if (!joint) {
            throw std::invalid_argument("A skin refers to a joint outside its retained scene");
        }
        palette.push_back(
            inverseModel * WorldTransform(*joint) * glm::make_mat4(skin.inverse_bind_[i].data()));
    }
    return palette;
}

}  // namespace

/**
 * @brief Reuse a palette only for the same binding and bit-identical mesh transform.
 * @param skin Binding from the scene, or null for an unskinned primitive.
 * @param model Mesh world matrix, compared exactly because inversion depends on every element.
 * @param morph Active influences for this primitive, transferred to the returned snapshot.
 * @return Immutable deformation data, empty for a rigid primitive.
 * @throws std::invalid_argument When the binding does not provide a valid palette.
 */
std::shared_ptr<const DrawPose>
JointPaletteCache::Capture(const Skin* skin, const Matrix& model, std::vector<glm::uvec4>&& morph) {
    if (!skin) {
        // Leave the last skin available across unskinned primitives in the same imported node.
        return DrawPose::Make({}, std::move(morph));
    }
    if (skin == skin_ && std::memcmp(&model, &model_, sizeof(Matrix)) == 0) {
        // Sibling primitives can share the joint matrices while addressing different morph data.
        if (morph.empty() && pose_->morph_.empty()) {
            return pose_;
        }
        return DrawPose::WithMorph(pose_, std::move(morph), false);
    }

    auto palette = BuildJointPalette(*skin, model);
    // Remember only real palettes. An empty skin may still contribute independent morph data.
    if (palette.empty()) {
        return DrawPose::Make({}, std::move(morph));
    }
    pose_  = DrawPose::Make(std::move(palette), std::move(morph));
    model_ = model;
    skin_  = skin;
    return pose_;
}

}  // namespace XOS::Nerion::Detail
