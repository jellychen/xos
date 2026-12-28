/**
 * @file trace-storage-layout.cc
 * @brief Calculate the section directory shared by packed path-tracing uploads.
 */

#include "trace-storage-layout.h"
#include "trace-device-scene.h"
#include "trace-ggx.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve the word-addressed ABI for the camera, shading records and radiance fields.
 * @param scene Borrowed packed frame whose storage backs all returned spans.
 * @throws std::length_error If the packed scene would exceed four gigabytes.
 */
TraceStorageLayout::TraceStorageLayout(const TraceDeviceScene& scene)
    : film_(std::as_bytes(scene.film_.Data())), energy_(std::as_bytes(TraceGgxEnergy())) {
    static_assert(sizeof(glm::vec4) == 16 && sizeof(glm::uvec4) == 16 && sizeof(glm::vec2) == 8);

    /*
     * When both radiance fields reference one immutable texture, reserve its
     * texels only once and make both offsets point to that same section.
     */
    const std::array<const Texture*, 2> atlases{scene.environment_.get(), scene.sky_.get()};
    const bool                          shared = atlases[0] && atlases[0] == atlases[1];
    parts_                                     = {
        std::as_bytes(std::span{scene.view_}),
        std::as_bytes(std::span{scene.vertices_}),
        std::as_bytes(std::span{scene.faces_}),
        std::as_bytes(std::span{scene.materials_}),
        std::as_bytes(std::span{scene.lighting_}),
        std::as_bytes(scene.EnvironmentCdf()),
        atlases[0] ? atlases[0]->PixelBytes() : std::span<const std::byte>{},
        atlases[1] && !shared ? atlases[1]->PixelBytes() : std::span<const std::byte>{}};

    /*
     * Check each addition before narrowing on both 32-bit and 64-bit hosts.
     * The view and its immutable energy data share one shader-visible base.
     */
    const auto append = [&](std::size_t size) {
        if (size > UINT32_MAX - bytes_) {
            throw std::length_error("Trace input exceeds four gigabytes of GPU storage");
        }
        bytes_ += size;
    };
    bytes_ = sizeof(header_);
    append(film_.size());
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        header_[i] = static_cast<std::uint32_t>(bytes_ / sizeof(std::uint32_t));
        append(parts_[i].size());
        if (i == 0) {
            append(energy_.size());
        }
    }
    if (shared) {
        header_[7] = header_[6];
    }
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        if (atlases[i]) {
            const auto size    = atlases[i]->GetImage().size_;
            header_[8 + i * 2] = size.width_;
            header_[9 + i * 2] = size.height_;
        }
    }
}

}
