/**
 * @file volume-layout.h
 * @brief Share a packed dense field layout between host construction and device nodes.
 */

#ifndef PARALLIX_CORE_VOLUME_LAYOUT_H
#define PARALLIX_CORE_VOLUME_LAYOUT_H

#include <cstdint>

namespace XOS::Parallix::Detail::VolumeLayout {

/**
 * @brief Dense f32 format tag stored at word zero.
 */
inline constexpr std::uint32_t kFloat = 0x50564631u;

/**
 * @brief Dense signed i32 format tag.
 */
inline constexpr std::uint32_t kInt = 0x50564931u;

/**
 * @brief Dense interleaved vec3f format tag.
 */
inline constexpr std::uint32_t kVector = 0x50564633u;

/**
 * @brief Three positive integer extents in xyz order.
 */
inline constexpr std::uint32_t kShape = 1;

/**
 * @brief Three background words. Scalar grids use only the first.
 */
inline constexpr std::uint32_t kBackground = 4;

/**
 * @brief World position of the origin of index space.
 */
inline constexpr std::uint32_t kTranslation = 7;

/**
 * @brief Row-major linear part of the index-to-world transform.
 */
inline constexpr std::uint32_t kForward = 10;

/**
 * @brief Row-major inverse linear transform.
 */
inline constexpr std::uint32_t kInverse = 19;

/**
 * @brief Number of addressable voxels.
 */
inline constexpr std::uint32_t kCount = 28;

/**
 * @brief First voxel, with z advancing fastest.
 */
inline constexpr std::uint32_t kData = 29;

}  // namespace XOS::Parallix::Detail::VolumeLayout

#endif
