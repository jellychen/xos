/**
 * @file asset.h
 * @brief An imported scene with animation clips and authored material choices.
 */

#ifndef NXR_ASSET_MODEL_ASSET_H
#define NXR_ASSET_MODEL_ASSET_H

#include "../../animation/clip.h"
#include "../../scene/camera/projection.h"
#include "../../scene/group.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace XOS::TS::Solid { struct Geometry; }

namespace XOS::Nerion {

class Mesh;
class Points;
class Line;

namespace Detail {
class MaterialVariantSet;
}

/**
 * @brief Add the root to a Scene and play any of its clips with AnimationMixer.
 */
struct ModelAsset {
    /**
     * @brief Imported root that owns the mesh, joint and camera mount hierarchy.
     */
    std::shared_ptr<Group> scene_;

    /**
     * @brief Named clips in source order.
     */
    std::vector<std::shared_ptr<const AnimationClip>> animations_;

    /**
     * @brief glTF camera definitions in file order, followed by extra instances in node order.
     * @details Keep scene_ alive for camera mounts. Use a camera directly in SceneView.
     */
    std::vector<std::shared_ptr<Camera>> cameras_{};

    /**
     * @brief Loader-owned material bindings shared by handles to the same scene instance.
     * @details Use MaterialVariantNames, SelectMaterialVariant and ResetMaterialVariant to
     * control them. Empty for assets without authored variants.
     */
    std::shared_ptr<const Detail::MaterialVariantSet> material_variants_{};

    /** @brief Immutable source bodies, placements, patches and curves retained by the CAD loader. */
    std::shared_ptr<const TS::Solid::Geometry> cad_{};

    /**
     * @brief Find an animation clip by its exported name.
     * @param name Case-sensitive name from the asset.
     * @return Owned handle to the first matching clip in source order, or empty if absent.
     * @details Pass a found clip to AnimationMixer::ClipAction to play it on this instance.
     */
    [[nodiscard]] std::shared_ptr<const AnimationClip> FindAnimation(std::string_view name) const noexcept;

    /**
     * @brief Borrow the display names of the available choices in authored index order.
     * @return Names valid until this handle releases or replaces its material variant set.
     */
    [[nodiscard]] std::span<const std::string> MaterialVariantNames() const noexcept;

    /**
     * @brief Apply one authored material choice before the next render.
     * @param index Zero-based position in MaterialVariantNames.
     * @return True on selection. An invalid index leaves all materials untouched.
     * @details Mapped primitives with no entry for this choice use their authored base material.
     */
    [[nodiscard]] bool SelectMaterialVariant(std::size_t index) const;

    /**
     * @brief Apply an authored choice by its case-sensitive display name.
     * @param name Label from MaterialVariantNames. Select by index if a label appears twice.
     * @return True for a unique match. Missing or ambiguous names leave materials untouched.
     */
    [[nodiscard]] bool SelectMaterialVariant(std::string_view name) const;

    /**
     * @brief Restore the loader's original material on every primitive with authored alternatives.
     */
    void ResetMaterialVariant() const;

    /**
     * @brief Returns all imported mesh primitives with morph targets, in traversal order.
     * @return Owned mesh handles for inspecting target names or editing influences by index.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Mesh>> MorphMeshes() const;

    /**
     * @brief Find all imported point primitives with morph targets in scene traversal order.
     * @return Owned handles for reading weight state or changing an individual point cloud.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Points>> MorphPoints() const;

    /**
     * @brief Find imported lines with morph influences in scene traversal order.
     * @return Owned handles for inspecting target names or editing a line instance.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Line>> MorphLines() const;

    /**
     * @brief Applies an authored morph target name throughout this asset's instance hierarchy.
     * @param name Nonempty target name exported by the model.
     * @param weight Finite relative influence. Values outside [0, 1] extrapolate.
     * @return Number of matching primitives, including those sharing weights.
     */
    std::size_t SetMorphWeight(std::string_view name, float weight) const;
};

}  // namespace XOS::Nerion
#endif
