/**
 * @file draw-material-pool.h
 * @brief Page storage for material values frozen during one scene traversal.
 */

#ifndef NXR_RENDER_ADAPTER_DRAW_MATERIAL_POOL_H
#define NXR_RENDER_ADAPTER_DRAW_MATERIAL_POOL_H

#include "draw-material.h"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Amortize snapshot allocations across both instanced and individual mesh draws.
 * @details Create one pool per scene traversal and use Store() on the recording thread. Draws
 * keep their pages alive after recording ends. Only unused slots can be written.
 */
class DrawMaterialPool final {
public:

    /**
     * @brief Copy a material directly into its final slot and resolve it before publishing.
     * @param material Source material for one geometry group.
     * @param configure Applies traversal state before any draw can observe this slot.
     * @return An immutable draw material sharing ownership of this page.
     */
    template <typename Configure>
    [[nodiscard]] DrawMaterial Store(const MeshMaterial& material, Configure&& configure) {
        // Switch pages before emplacing would relocate any published material.
        if (!page_ || page_->size() == page_->capacity()) {
            constexpr std::size_t kPageSize = 32;
            auto                  page      = std::make_shared<std::vector<MeshMaterial>>();
            page->reserve(kPageSize);
            page_ = std::move(page);
        }
        auto& stored = page_->emplace_back(material.CopyRenderState());
        std::forward<Configure>(configure)(stored);
        return DrawMaterial{
            std::shared_ptr<const MeshMaterial>{page_, &stored}
        };
    }

    /**
     * @brief Retain the published material without copying it into another frame page.
     * @param snapshot Immutable material already owned by its publication.
     * @return Draw material sharing the same identity across views and frames.
     */
    [[nodiscard]] DrawMaterial UsePublished(
        const std::shared_ptr<const MeshMaterial>& snapshot) const noexcept {
        return DrawMaterial{snapshot};
    }

private:

    /**
     * @brief Current reserved page. Each published slot owns the page via an aliasing pointer.
     */
    std::shared_ptr<std::vector<MeshMaterial>> page_;
};

}  // namespace XOS::Nerion::Detail
#endif
