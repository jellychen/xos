/**
 * @file morph-influences.h
 * @brief Own the active records of one native Morph pose.
 */

#ifndef NXR_ADAPTER_MORPH_INFLUENCES_H
#define NXR_ADAPTER_MORPH_INFLUENCES_H

#include "../../../common/container/inlined-vector.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep a two-key interpolation inline, with owned storage for denser poses.
 * @details Each record uses the exact 16-byte layout consumed by all three backends.
 */
using MorphInfluences = XOS::Common::SmallVector<glm::uvec4, 2>;

}  // namespace XOS::Nerion::Detail
#endif
