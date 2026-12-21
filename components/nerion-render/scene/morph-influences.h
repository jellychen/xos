/**
 * @file morph-influences.h
 * @brief Own the active records of one native Morph pose.
 */

#ifndef NXR_RENDER_SCENE_MORPH_INFLUENCES_H
#define NXR_RENDER_SCENE_MORPH_INFLUENCES_H

#if defined(COMMON_PORTABLE)
#include <vector>
#else
#include "../../../common/container/inlined-vector.h"
#endif

#include <glm/vec4.hpp>
#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Store sparse morph streams inline on native hosts and in standard Wasm storage
 * on portable builds, which do not link Abseil.
 * @tparam T Packed record or borrowed stream.
 * @tparam Capacity Inline capacity on native platforms.
 */
template <typename T, std::size_t Capacity>
#if defined(COMMON_PORTABLE)
using MorphBuffer = std::vector<T>;
#else
using MorphBuffer = XOS::Common::SmallVector<T, Capacity>;
#endif

/**
 * @brief Own two-key interpolation records and denser poses.
 * @details Each record uses the exact 16-byte layout consumed by all three backends.
 */
using MorphInfluences = MorphBuffer<glm::uvec4, 2>;

}  // namespace XOS::Nerion::Detail
#endif
