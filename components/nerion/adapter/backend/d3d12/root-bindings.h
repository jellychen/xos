/**
 * @file root-bindings.h
 * @brief Stable root slots for the native lit material shader bindings.
 */

#ifndef NXR_ADAPTER_D3D12_ROOT_BINDINGS_H
#define NXR_ADAPTER_D3D12_ROOT_BINDINGS_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Size of the draw constants and offset of the coverage block.
 */
inline constexpr unsigned kDrawRootWords = 24;
inline constexpr unsigned kCoverageWord  = 20;

/**
 * @brief Root table for the View's prefiltered radiance atlas.
 */
inline constexpr unsigned kEnvironmentRoot = 10;

/**
 * @brief Depth-comparison atlas and light-face constants for receiving shadows.
 */
inline constexpr unsigned kShadowTextureRoot = 11;
inline constexpr unsigned kShadowDataRoot    = 12;

/**
 * @brief Raster material constants and the resolved premultiplied refraction image.
 */
inline constexpr unsigned kRasterMaterialRoot = 13;
inline constexpr unsigned kBackdropRoot       = 14;

/**
 * @brief Shared core image range followed by independent material sampler tables.
 */
inline constexpr unsigned kCoreImagesRoot     = 15;
inline constexpr unsigned kSurfaceSamplerRoot = 16;

/**
 * @brief Register the first surface map after the prefiltered environment and shadow images.
 */
inline constexpr unsigned kSurfaceTextureRegister = 12;
inline constexpr unsigned kSurfaceSamplerRegister = 8;

/**
 * @brief Independent clearcoat bindings and one sampled image for packed extension maps.
 */
inline constexpr unsigned kClearcoatImageRoot   = 24;
inline constexpr unsigned kClearcoatSamplerRoot = 27;
inline constexpr unsigned kSubstrateImageRoot   = 30;
inline constexpr unsigned kSubstrateSamplerRoot = 31;

/**
 * @brief First clearcoat texture and sampler registers. These ranges avoid shadow comparison.
 */
inline constexpr unsigned kClearcoatTextureRegister = 21;
inline constexpr unsigned kClearcoatSamplerRegister = 3;

/**
 * @brief Native texture and sampler registers for the shared substrate image.
 */
inline constexpr unsigned kSubstrateTextureRegister = 24;
inline constexpr unsigned kSubstrateSamplerRegister = 6;

}  // namespace XOS::Nerion::Detail::D3D
#endif
