/**
 * @file smaa-lookup.cc
 * @brief Decode the built-in SMAA lookup only when the effect is first used.
 */

#include "smaa-lookup.h"
#include "smaa-lookup-png.h"
#include "../../scene/texture.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Cache one immutable source so every backend reuses its normal texture upload path.
 * @return Borrowed texture owner shared by all SMAA stages and views.
 */
const std::shared_ptr<const Texture>& SmaaLookupTexture() {
    static const auto kAtlas = Texture::FromEncoded(kSmaaLookupPng, TextureColorSpace::LINEAR);
    return kAtlas;
}

}  // namespace XOS::Nerion::Detail
