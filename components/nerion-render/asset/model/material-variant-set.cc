/**
 * @file material-variant-set.cc
 * @brief Change primitive materials without rebuilding imported scene objects.
 */

#include "material-variant-set.h"
#include "../../renderable/line.h"
#include "../../renderable/points.h"
#include "../../scene/mesh.h"

#include <algorithm>
#include <type_traits>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain the names exactly as exported, including duplicate display labels.
 * @param names Ordered strings transferred from the loader.
 */
MaterialVariantSet::MaterialVariantSet(std::vector<std::string>&& names)
    : names_(std::move(names)) {
}

/**
 * @brief Record a primitive without extending the lifetime of its scene node.
 * @param object Matching imported Mesh, Line or Points object.
 * @param materials Immutable table already adapted to the object's topology.
 */
void MaterialVariantSet::Bind(
    const std::shared_ptr<Object3D>&                        object,
    const std::shared_ptr<const PrimitiveMaterialVariants>& materials) {
    bindings_.emplace_back(object, materials);
}

/**
 * @brief Return the names in the authored variant-index order.
 * @return Borrowed span owned by this set.
 */
std::span<const std::string> MaterialVariantSet::Names() const noexcept {
    return names_;
}

/**
 * @brief Replace the material on each surviving primitive while preserving its pose and geometry.
 * @param index Checked selection, or no index to restore the asset's authored material.
 */
void MaterialVariantSet::Apply(std::optional<std::size_t> index) const {
    for (const auto& [object, table] : bindings_) {
        const auto live = object.lock();
        if (!live) {
            // Removing a primitive from its scene must not keep that object alive.
            continue;
        }
        const auto* material = &table->original_;
        if (index) {
            const auto mapping = std::ranges::lower_bound(
                table->alternatives_,
                *index,
                {},
                &std::pair<std::size_t, PrimitiveMaterialVariants::Material>::first);
            if (mapping != table->alternatives_.end() && mapping->first == *index) {
                material = &mapping->second;
            }
        }
        // The loader constructs each table with the same topology as its bound objects.
        std::visit(
            [&](const auto& surface) {
                using Surface = std::decay_t<decltype(surface)>;
                if constexpr (std::is_same_v<Surface, MeshMaterial>) {
                    static_cast<Mesh&>(*live).material_ = surface;
                } else if constexpr (std::is_same_v<Surface, PointsMaterial>) {
                    static_cast<Points&>(*live).material_ = surface;
                } else {
                    auto& line        = static_cast<Line&>(*live);
                    line.material_    = surface;
                    line.depth_write_ = !surface.transparent_;
                }
            },
            *material);
    }
}

}  // namespace XOS::Nerion::Detail
