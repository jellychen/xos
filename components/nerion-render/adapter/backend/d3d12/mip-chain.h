/**
 * @file mip-chain.h
 * @brief Reconstruct missing levels from immutable RGBA8 texture data before first upload.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_MIP_CHAIN_H
#define NXR_RENDER_ADAPTER_D3D12_MIP_CHAIN_H

#include "../../../scene/texture.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Build the missing RGBA8 mip chain in linear light for RGB and linear alpha.
 * @param source Immutable base-level texture.
 * @return Generated levels beginning at level one, or empty for authored or base-only data.
 */
[[nodiscard]] std::vector<Image> GenerateMipChain(const Texture& source);

}  // namespace XOS::Nerion::Detail::D3D
#endif
