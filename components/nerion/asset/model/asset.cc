/**
 * @file asset.cc
 * @brief Finds and edits the morph targets of an imported model instance.
 */

#include "asset.h"
#include "../../renderable/line.h"
#include "../../renderable/points.h"
#include "../../scene/mesh.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Visit an imported hierarchy in the same depth-first order as its scene tree.
 * @param root Optional owning root of the imported asset.
 * @param visit Callback borrowing the handle of each node.
 */
template <typename Visitor>
void VisitNodes(const std::shared_ptr<Group>& root, const Visitor& visit) {
    if (!root) {
        return;
    }
    std::vector<std::shared_ptr<Object3D>> pending{root};
    while (!pending.empty()) {
        auto object = std::move(pending.back());
        pending.pop_back();
        visit(object);
        // Push children in reverse so traversal matches the visible scene order while using an
        // explicit stack.
        const auto children = object->Children();
        pending.insert(pending.end(), children.rbegin(), children.rend());
    }
}

/**
 * @brief Collect primitives whose instance has morph influences.
 * @param root Root of the imported scene to traverse.
 * @return Owned handles to the matching primitives in scene order.
 */
template <typename Primitive>
std::vector<std::shared_ptr<Primitive>> FindMorphPrimitives(const std::shared_ptr<Group>& root) {
    std::vector<std::shared_ptr<Primitive>> result;
    VisitNodes(root, [&](const auto& node) {
        if (auto primitive = std::dynamic_pointer_cast<Primitive>(node);
            primitive && primitive->GetMorphWeights()) {
            result.push_back(std::move(primitive));
        }
    });
    return result;
}

}  // namespace

/**
 * @brief Return imported triangle primitives with morph targets.
 * @return Owned handles for inspecting target names or editing influences.
 */
std::vector<std::shared_ptr<Mesh>> ModelAsset::MorphMeshes() const {
    return FindMorphPrimitives<Mesh>(scene_);
}

/**
 * @brief Return imported point clouds with morph targets.
 * @return Owned handles for inspecting target names or editing influences.
 */
std::vector<std::shared_ptr<Points>> ModelAsset::MorphPoints() const {
    return FindMorphPrimitives<Points>(scene_);
}

/**
 * @brief Return imported line primitives with morph targets.
 * @return Owned handles for inspecting target names or editing influences.
 */
std::vector<std::shared_ptr<Line>> ModelAsset::MorphLines() const {
    return FindMorphPrimitives<Line>(scene_);
}

/**
 * @brief Applies an authored morph target name throughout this asset's instance hierarchy.
 * @param name Nonempty target name exported by the model.
 * @param weight Finite relative influence. Values outside [0, 1] extrapolate.
 * @return Number of matching primitives, including those sharing weights.
 */
std::size_t ModelAsset::SetMorphWeight(std::string_view name, float weight) const {
    if (name.empty() || !std::isfinite(weight)) {
        throw std::invalid_argument("A model morph requires a name and finite influence");
    }
    std::size_t matched = 0;
    // Resolve names independently. Different primitives may order the weights differently.
    const auto apply = [&](auto& primitive) {
        if (const auto target = primitive.GetMorphTargetIndex(name)) {
            primitive.SetMorphWeight(*target, weight);
            ++matched;
        }
    };
    VisitNodes(scene_, [&](const auto& node) {
        if (auto* mesh = dynamic_cast<Mesh*>(node.get())) {
            apply(*mesh);
        } else if (auto* points = dynamic_cast<Points*>(node.get())) {
            apply(*points);
        } else if (auto* line = dynamic_cast<Line*>(node.get())) {
            apply(*line);
        }
    });
    return matched;
}

}  // namespace XOS::Nerion
