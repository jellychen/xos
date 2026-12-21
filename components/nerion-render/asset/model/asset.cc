/**
 * @file asset.cc
 * @brief Access authored clips, material choices and Morph targets of an imported model.
 */

#include "asset.h"
#include "material-variant-set.h"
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
 * @brief Find the first nonempty clip handle with the requested name.
 * @param name Authored name, matched case-sensitively.
 * @return Handle sharing the clip's lifetime, or empty when there is no match.
 */
std::shared_ptr<const AnimationClip> ModelAsset::FindAnimation(
    std::string_view name) const noexcept {
    // The authored order is stable, including when a file exports duplicate names.
    for (const auto& clip : animations_) {
        if (clip && clip->name_ == name) {
            return clip;
        }
    }
    return {};
}

/**
 * @brief Borrow the variant labels from the loader-owned asset data.
 * @return Authored order of labels, or an empty span for assets without variants.
 */
std::span<const std::string> ModelAsset::MaterialVariantNames() const noexcept {
    return material_variants_ ? material_variants_->Names() : std::span<const std::string>{};
}

/**
 * @brief Apply the indexed choice to the imported scene.
 * @param index Zero-based authored variant index.
 * @return True when it exists and was applied to the bound primitives.
 */
bool ModelAsset::SelectMaterialVariant(std::size_t index) const {
    if (index >= MaterialVariantNames().size()) {
        return false;
    }
    material_variants_->Apply(index);
    return true;
}

/**
 * @brief Find a unique case-sensitive label before changing material state.
 * @param name Authored display label.
 * @return Whether exactly one choice matched and was applied.
 */
bool ModelAsset::SelectMaterialVariant(std::string_view name) const {
    const auto                 names = MaterialVariantNames();
    std::optional<std::size_t> selected;
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (names[index] == name) {
            // Labels can repeat. The caller can still choose either authored index explicitly.
            if (selected) {
                return false;
            }
            selected = index;
        }
    }
    return selected && SelectMaterialVariant(*selected);
}

/**
 * @brief Reapply the original material to each primitive bound to the variant set.
 */
void ModelAsset::ResetMaterialVariant() const {
    if (material_variants_) {
        material_variants_->Apply(std::nullopt);
    }
}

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
