/**
 * @file trace-storage-layout.h
 * @brief Keep initial uploads and sparse updates on one packed scene layout.
 */

#ifndef NXR_RENDER_TRACER_TRACE_STORAGE_LAYOUT_H
#define NXR_RENDER_TRACER_TRACE_STORAGE_LAYOUT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Nerion::Detail {
struct TraceDeviceScene;

/**
 * @brief Directory and borrowed input views for a single packed device buffer.
 * @details The originating frame must remain alive until all transfers have been recorded.
 */
struct TraceStorageLayout {
    /**
     * @brief Eight 32-bit word offsets followed by both radiance atlas extents.
     */
    std::array<std::uint32_t, 12> header_{};

    /**
     * @brief Camera, attributes, faces, materials, lights, CDF and two optional atlases.
     */
    std::array<std::span<const std::byte>, 8> parts_{};

    /**
     * @brief Film bank before the view and immutable GGX table following it.
     */
    std::span<const std::byte> film_, energy_;

    /**
     * @brief Full byte count excluding any backend-specific image address table.
     */
    std::size_t bytes_{};

    /**
     * @brief Calculate checked section offsets and preserve aliased sky and environment storage.
     * @param scene Borrowed packed frame.
     * @throws std::length_error When offsets cannot be represented on the device.
     */
    explicit TraceStorageLayout(const TraceDeviceScene& scene);
};

}

#endif
