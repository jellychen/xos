/**
 * @file draw-material.h
 * @brief Immutable material state shared by the recorded placements of a surface.
 */

#ifndef NXR_ADAPTER_DRAW_MATERIAL_H
#define NXR_ADAPTER_DRAW_MATERIAL_H

#include "../scene/material/surface.h"
#include "primitive-draw.h"

#include <concepts>
#include <memory>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Own one frame snapshot while letting multiple draw packets share it cheaply.
 * @details Construct from authored values before encoding. Replace the snapshot when a pass
 * needs a modified material. A packet never borrows mutable state from a scene object.
 */
class DrawMaterial final {
public:

    /**
     * @brief Use the default white surface without allocating storage.
     */
    DrawMaterial() = default;

    /**
     * @brief Freeze a material or one of its public shading models for the frame.
     * @param material Authored values to copy or transfer into immutable storage.
     */
    template <typename Material>
        requires std::constructible_from<MeshMaterial, Material&&>
    DrawMaterial(Material&& material)
        : material_(std::make_shared<const MeshMaterial>(std::forward<Material>(material))) {
    }

    /**
     * @brief Freeze a stroke or point cloud with its covered source subsets.
     * @param material Common material state moved into the new snapshot.
     * @param settings The primitive-specific coverage and raster controls.
     * @param visible Clipped instance ranges, or empty for the full authored interval.
     */
    DrawMaterial(
        MeshMaterial&&            material,
        PrimitiveDraw::Settings&& settings,
        std::vector<DrawRange>&&  visible) {
        auto owner = std::make_shared<const PrimitiveDraw>(
            std::move(material), std::move(settings), std::move(visible));
        primitive_ = owner.get();
        material_  = {std::move(owner), &primitive_->material_};
    }

    /**
     * @brief Borrow the unchanged material payload for this packet.
     * @return Snapshot valid for the lifetime of its owning packet or copies.
     */
    [[nodiscard]] const MeshMaterial& Get() const noexcept {
        if (material_) {
            return *material_;
        }
        static const MeshMaterial kDefault;
        return kDefault;
    }

    /**
     * @brief Borrow optional stroke or point data from the same owning snapshot.
     * @return Primitive state until this snapshot is released, or null for a regular material.
     */
    [[nodiscard]] const PrimitiveDraw* Primitive() const noexcept {
        // A moved-from snapshot no longer owns the allocation behind its pointer.
        return material_ ? primitive_ : nullptr;
    }

    /**
     * @brief Compare snapshots by storage identity without reading their texture bindings.
     * @param other Snapshot from another packet in the same frame.
     * @return True when both packets share all material settings.
     */
    [[nodiscard]] bool Shares(const DrawMaterial& other) const noexcept {
        return material_ == other.material_;
    }

private:

    friend class DrawMaterialPool;

    /**
     * @brief Retain an immutable payload stored inside a shared allocation.
     * @param material Aliasing owner supplied by the scene's recording pool.
     */
    explicit DrawMaterial(std::shared_ptr<const MeshMaterial> material) noexcept
        : material_(std::move(material)) {
    }

    /**
     * @brief Immutable payload shared by draw, shadow and auxiliary pass records.
     */
    std::shared_ptr<const MeshMaterial> material_;

    /**
     * @brief Optional enclosing payload kept alive by the aliasing material owner.
     */
    const PrimitiveDraw* primitive_{};
};

}  // namespace XOS::Nerion::Detail
#endif
