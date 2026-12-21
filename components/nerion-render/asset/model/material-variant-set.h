/**
 * @file material-variant-set.h
 * @brief Bind imported material tables to the primitives of a model instance.
 */

#ifndef NXR_RENDER_ASSET_MODEL_MATERIAL_VARIANT_SET_H
#define NXR_RENDER_ASSET_MODEL_MATERIAL_VARIANT_SET_H

#include "primitive-material-variants.h"

#include <memory>
#include <optional>
#include <span>
#include <string>

namespace XOS::Nerion {

class Object3D;

namespace Detail {

/**
 * @brief Keeps ordered variant names and applies one variant consistently across the asset.
 * @details Populate during import. After publication through ModelAsset, select between
 * rendering submissions. Bindings borrow the objects and own their material tables.
 */
class MaterialVariantSet final {
public:

    /**
     * @brief Take the variant names in authored index order.
     * @param names Owned names copied from the source file.
     */
    explicit MaterialVariantSet(std::vector<std::string>&& names);

    /**
     * @brief Attach an immutable table to its corresponding imported primitive.
     * @param object Primitive whose topology agrees with the table's material type.
     * @param materials Shared original and alternative values for this primitive.
     */
    void Bind(
        const std::shared_ptr<Object3D>&                        object,
        const std::shared_ptr<const PrimitiveMaterialVariants>& materials);

    /**
     * @brief Borrow the public display names without changing their authored order.
     * @return Names valid for the lifetime of this set.
     */
    [[nodiscard]] std::span<const std::string> Names() const noexcept;

    /**
     * @brief Apply a variant or restore the authored base materials on bound primitives.
     * @param index Checked index into Names, or no index to restore all original materials.
     */
    void Apply(std::optional<std::size_t> index) const;

private:

    /**
     * @brief Names displayed by the application in the source asset's ordering.
     */
    std::vector<std::string> names_;

    /**
     * @brief Each live object and the material table shared by its glTF primitive occurrences.
     */
    std::vector<
        std::pair<std::weak_ptr<Object3D>, std::shared_ptr<const PrimitiveMaterialVariants>>>
        bindings_;
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
