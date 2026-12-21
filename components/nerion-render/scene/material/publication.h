/**
 * @file publication.h
 * @brief Immutable published surface state used by a versioned material.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_PUBLICATION_H
#define NXR_RENDER_SCENE_MATERIAL_PUBLICATION_H

#include <cstdint>
#include <memory>

namespace XOS::Nerion {

class MeshMaterial;

namespace Detail {

/**
 * @brief Own the last published material while letting ordinary material copies edit independently.
 */
struct MaterialPublication {
    /**
     * @brief Begin as an unversioned material that follows ordinary field edits.
     */
    MaterialPublication() noexcept = default;

    /**
     * @brief Copying a material starts a new editable material identity.
     * @param other Publication state deliberately not shared by the independent copy.
     */
    MaterialPublication(const MaterialPublication& other) noexcept {
        static_cast<void>(other);
    }

    /**
     * @brief Assigning material values discards the destination's prior publication.
     * @param other Publication state belonging to the source material.
     * @return Publication state for the assigned material.
     */
    MaterialPublication& operator=(const MaterialPublication& other) noexcept {
        if (this != &other) {
            version_ = 0;
            snapshot_.reset();
        }
        return *this;
    }

    /**
     * @brief Transfer the prior publication together with its material values.
     * @param other Source publication.
     */
    MaterialPublication(MaterialPublication&& other) noexcept = default;

    /**
     * @brief Transfer the source's publication with its new authored values.
     * @param other Source publication.
     * @return This publication after transfer.
     */
    MaterialPublication& operator=(MaterialPublication&& other) noexcept = default;

    /**
     * @brief Local monotonically increasing revision while editing one material instance.
     */
    std::uint64_t version_{};

    /**
     * @brief Last committed immutable material, retained by frame recordings that use it.
     */
    std::shared_ptr<const MeshMaterial> snapshot_;
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
