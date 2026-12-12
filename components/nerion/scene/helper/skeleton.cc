/**
 * @file skeleton.cc
 * @brief Discover animated joints from the same skin bindings used for rendering.
 */

#include "skeleton.h"
#include "segments.h"
#include "../mesh.h"
#include "../skin.h"

#include <unordered_set>

namespace XOS::Nerion {

/**
 * @brief Create an overlay visible through the skinned surface.
 * @param object Model or mesh whose skin bindings define the bones.
 */
SkeletonHelper::SkeletonHelper(const std::shared_ptr<const Object3D>& object)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()), object_(object) {
    material_.depth_test_  = false;
    material_.transparent_ = true;
    depth_write_           = false;
    Update();
}

/**
 * @brief Refresh the child-to-parent gradient on the current pose.
 * @param joint Child endpoint tint.
 * @param parent Parent endpoint tint.
 * @return This helper.
 */
SkeletonHelper& SkeletonHelper::SetColors(Color joint, Color parent) {
    joint_  = joint;
    parent_ = parent;
    Update();
    return *this;
}

/**
 * @brief Discover unique joints before connecting them in stable skin order.
 */
void SkeletonHelper::Update() {
    const auto       root = object_.lock();
    Detail::Segments bones;
    if (root) {
        /*
         * Multiple primitives can share the same skin. Retain each live joint
         * exactly once until all parent pointers have been resolved.
         */
        std::vector<const Object3D*>                 pending{root.get()};
        std::vector<std::shared_ptr<const Object3D>> joints;
        std::unordered_set<const Object3D*>          seen;
        while (!pending.empty()) {
            const auto* node = pending.back();
            pending.pop_back();
            for (const auto& child : node->Children()) {
                pending.push_back(child.get());
            }
            const auto* mesh = dynamic_cast<const Mesh*>(node);
            if (!mesh || !mesh->skin_) {
                continue;
            }
            for (const auto& binding : mesh->skin_->joints_) {
                if (auto joint = binding.lock(); joint && seen.insert(joint.get()).second) {
                    joints.push_back(std::move(joint));
                }
            }
        }
        /*
         * Roots attached to a model container have no parent bone. Do not draw
         * a spurious segment from those joints back to the model's origin.
         */
        for (const auto& joint : joints) {
            if (seen.contains(joint->Parent())) {
                bones.Add(
                    Detail::HelperVector(joint->WorldPosition()),
                    Detail::HelperVector(joint->Parent()->WorldPosition()),
                    joint_,
                    parent_);
            }
        }
    }
    SetGeometry(bones.Build(Parent()));
}

}  // namespace XOS::Nerion
