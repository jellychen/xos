/**
 * @file pipelines.cc
 * @brief Material-independent Direct3D 12 pipeline creation and shader bytecode reuse.
 */

#include "shader/closure-occlusion.h"
#include "shader/closure-program.h"
#include "shader/closure-raycast.h"
#include "shader/pbr-shading.h"
#include "shader/postprocess/post-noise-shading.h"
#include "shader/punctual-light-shading.h"
#include "shader/wide-line-cap-shading.h"
#include "pipelines.h"
#include "lit-material.h"
#include "root-bindings.h"
#include "substrate-material.h"
#include "shader/basic-maps.h"
#include "shader/raster.h"
#include "shader/lighting.h"
#include "shader/matcap.h"
#include "shader/material-cube.h"
#include "shader/mesh-depth.h"
#include "shader/instances.h"
#include "shader/normal.h"
#include "shader/points.h"
#include "shader/gaussian.h"
#include "shader/volume.h"
#include "shader/wide-line-controls.h"
#include "shader/wide-line.h"
#include "shader/wide-line-quad.h"
#include "shader/environment.h"
#include "shader/shadows.h"
#include "shader/shadow-instances.h"
#include "shader/sprites.h"
#include "shader/deformation.h"
#include "shader/vertex-height.h"
#include "../../../scene/vertex.h"
#include "shader/postprocess/bokeh.h"
#include "shader/postprocess/color-effects.h"
#include "shader/postprocess/lut.h"
#include "shader/postprocess/occlusion.h"
#include "shader/postprocess/outline.h"
#include "shader/postprocess/smaa.h"
#include "shader/postprocess/fxaa.h"
#include "shader/postprocess/halftone.h"
#include "shader/postprocess/render-pixelated.h"
#include "shader/postprocess/scene-ao.h"
#include "shader/postprocess/scene-gi.h"
#include "shader/postprocess/scene-ssr.h"
#include "shader/postprocess/transition.h"
#include "shader/postprocess/unreal-bloom-composite.h"
#include "shader/scene-raster.h"
#include "shader/screen-output.h"
#include "shader/planar-reflections.h"
#include "shader/substrate.h"
#include "shader/rect-area.h"
#include "shader/transmission.h"
#include "shader/toon.h"

#include <algorithm>
#include <d3dcompiler.h>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Bind column-major transforms and premultiplied color through root constants.
 * @param device Device used for native allocation.
 * @param capacity Maximum number of cached PSOs after recording.
 */
Pipelines::Pipelines(ID3D12Device* device, std::size_t capacity)
    : device_(device), capacity_(capacity) {
    D3D12_DESCRIPTOR_RANGE texture{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_DESCRIPTOR_RANGE materialSampler{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, 2, 0, 0};
    D3D12_DESCRIPTOR_RANGE integration{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0};
    D3D12_ROOT_PARAMETER   parameters[kLitHeightSamplerRoot + 1]{};
    parameters[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants                 = {0, 0, kDrawRootWords};
    parameters[1].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[1].DescriptorTable           = {1, &texture};
    parameters[2].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[2].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[2].DescriptorTable           = {1, &materialSampler};
    parameters[3].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[3].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[3].DescriptorTable           = {1, &integration};
    parameters[4].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[4].Descriptor.ShaderRegister = 1;
    parameters[5].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[5].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[5].Descriptor.ShaderRegister = 2;
    /*
     * Root SRVs address the immutable vertex streams and per-frame pose ranges directly.
     * The first stream slot also addresses packed world lights in a fullscreen pass
     * whose vertex shader reads no streams.
     */
    for (unsigned index = 6; index < 10; ++index) {
        parameters[index].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[index].ShaderVisibility          = index == kWorldLightRecordsRoot
                                                          ? D3D12_SHADER_VISIBILITY_ALL
                                                          : D3D12_SHADER_VISIBILITY_VERTEX;
        parameters[index].Descriptor.ShaderRegister = index - 4;
    }
    /*
     * The common and volume inputs share one image table to leave room for optical layers within
     * the 64 DWORD root budget. An image tuple can be reused with any UV or sampler state.
     */
    const auto table = [&](unsigned                      root,
                           const D3D12_DESCRIPTOR_RANGE& range,
                           D3D12_SHADER_VISIBILITY visibility = D3D12_SHADER_VISIBILITY_PIXEL) {
        parameters[root].ParameterType    = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[root].ShaderVisibility = visibility;
        parameters[root].DescriptorTable  = {1, &range};
    };
    constexpr D3D12_DESCRIPTOR_RANGE coreMaps[]{
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,LitMaterial::map_count_,   kSurfaceTextureRegister,0,                           0                                                                                             },
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
         1, kLitHeightTextureRegister,
         0,   LitMaterial::height_slot_                                                                                     },
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,                       1,    kPairedTextureRegister, 0,   LitMaterial::paired_slot_},
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
         1,  kRectAreaTextureRegister,
         0, LitMaterial::binding_count_                                                                                     }
    };
    parameters[kCoreImagesRoot].ParameterType    = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[kCoreImagesRoot].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    parameters[kCoreImagesRoot].DescriptorTable  = {UINT(std::size(coreMaps)), coreMaps};
    const D3D12_DESCRIPTOR_RANGE litHeightSampler{
        D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, kLitHeightSamplerRegister, 0, 0};
    table(kLitHeightSamplerRoot, litHeightSampler, D3D12_SHADER_VISIBILITY_VERTEX);
    D3D12_DESCRIPTOR_RANGE surfaceSamplers[LitMaterial::map_count_]{};
    for (unsigned slot = 0; slot < LitMaterial::map_count_; ++slot) {
        surfaceSamplers[slot] = {
            D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, kSurfaceSamplerRegister + slot, 0, 0};
        table(kSurfaceSamplerRoot + slot, surfaceSamplers[slot]);
    }
    D3D12_DESCRIPTOR_RANGE coatImages[LitMaterial::coat_map_count_]{};
    D3D12_DESCRIPTOR_RANGE coatSamplers[LitMaterial::coat_map_count_]{};
    for (unsigned slot = 0; slot < LitMaterial::coat_map_count_; ++slot) {
        coatImages[slot] = {
            D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, kClearcoatTextureRegister + slot, 0, 0};
        coatSamplers[slot] = {
            D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, kClearcoatSamplerRegister + slot, 0, 0};
        table(kClearcoatImageRoot + slot, coatImages[slot]);
        table(kClearcoatSamplerRoot + slot, coatSamplers[slot]);
    }
    /*
     * Fiber and film maps retain their independent sampling in one image. An unpacked
     * single source can still use its native sampler and hardware filtering. Depth-only shaders
     * borrow the same table in the vertex stage to displace positions from an immutable image.
     */
    const D3D12_DESCRIPTOR_RANGE substrateImage{
        D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, kSubstrateTextureRegister, 0, 0};
    const D3D12_DESCRIPTOR_RANGE substrateSampler{
        D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, kSubstrateSamplerRegister, 0, 0};
    table(kSubstrateImageRoot, substrateImage, D3D12_SHADER_VISIBILITY_ALL);
    table(kSubstrateSamplerRoot, substrateSampler, D3D12_SHADER_VISIBILITY_ALL);
    const D3D12_DESCRIPTOR_RANGE environment{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 10, 0, 0};
    parameters[kEnvironmentRoot].ParameterType    = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[kEnvironmentRoot].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[kEnvironmentRoot].DescriptorTable  = {1, &environment};
    const D3D12_DESCRIPTOR_RANGE shadow{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 11, 0, 0};
    parameters[kShadowTextureRoot].ParameterType    = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[kShadowTextureRoot].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[kShadowTextureRoot].DescriptorTable  = {1, &shadow};
    parameters[kShadowDataRoot].ParameterType       = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[kShadowDataRoot].ShaderVisibility    = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[kShadowDataRoot].Descriptor.ShaderRegister = 3;

    /*
     * Base coordinates and material planes share a small cached block. This leaves space
     * for optical map tables in the root signature.
     */
    parameters[kRasterMaterialRoot].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[kRasterMaterialRoot].Descriptor.ShaderRegister = 4;
    const D3D12_DESCRIPTOR_RANGE backdrop{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 20, 0, 0};
    parameters[kBackdropRoot].ParameterType    = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[kBackdropRoot].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[kBackdropRoot].DescriptorTable  = {1, &backdrop};
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter   = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD                                         = D3D12_FLOAT32_MAX;
    sampler.MaxAnisotropy                                  = 1;
    sampler.ComparisonFunc                                 = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility                               = D3D12_SHADER_VISIBILITY_PIXEL;
    auto point                                             = sampler;
    point.ShaderRegister                                   = 1;
    point.Filter                                           = D3D12_FILTER_MIN_MAG_MIP_POINT;
    auto comparison                                        = sampler;
    comparison.ShaderRegister                              = 7;
    comparison.Filter         = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    comparison.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    const D3D12_STATIC_SAMPLER_DESC samplers[]{sampler, point, comparison};
    D3D12_ROOT_SIGNATURE_DESC       description{
        UINT(std::size(parameters)),
        parameters,
        UINT(std::size(samplers)),
        samplers,
        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    ComPtr<ID3DBlob> encoded;
    Check(
        D3D12SerializeRootSignature(&description, D3D_ROOT_SIGNATURE_VERSION_1, &encoded, nullptr),
        "serialize root signature");
    Check(
        device_->CreateRootSignature(
            0, encoded->GetBufferPointer(), encoded->GetBufferSize(), IID_PPV_ARGS(&root_)),
        "create root signature");
}

/**
 * @brief Build a native descriptor only when the shared state has no matching PSO.
 * @param key Raster state and shader program for this draw.
 * @return Resident pipeline. The encoder retains a reference while the GPU uses it.
 */
ID3D12PipelineState* Pipelines::Get(const PipelineKey& key) {
    if (!key.IsMesh()) {
        /*
         * Keep fullscreen states out of the mesh LRU. A Sobel contour needs
         * source-over while the outline that consumes the same program replaces color.
         */
        const auto format = ColorFormatIndex(key.format_);
        const auto blend  = key.blend_ == BlendKey(MaterialBlendMode::ADDITIVE)
                                ? 2u
                                : unsigned(key.blend_ == BlendKey(MaterialBlendMode::NORMAL));
        auto& entry = utility_[3 * (unsigned(key.program_) * kColorFormatCount + format) + blend];
        if (!entry) {
            entry = Build(key);
        }
        return entry.Get();
    }
    const auto id    = key.Id();
    auto&      cache = key.IsShadow() ? shadow_cache_ : mesh_cache_;
    auto&      entry = cache.Use(id);
    if (!entry) {
        try {
            entry = Build(key);
            mesh_builds_ += !key.IsShadow();
        } catch (...) {
            cache.Erase(id);
            throw;
        }
    }
    return entry.Get();
}

/**
 * @brief Create a PSO from cached shader entry points and immutable render state.
 * @param key Canonical pipeline descriptor.
 * @return Native pipeline that can be held by the encoder or its device cache.
 */
ComPtr<ID3D12PipelineState> Pipelines::Build(const PipelineKey& key) {
    const bool mesh   = key.IsMesh();
    const bool canvas = key.program_ == Program::CANVAS;
    const bool lit    = key.IsForwardMaterial() || key.program_ == Program::NORMAL ||
                     key.program_ == Program::NORMAL_MAPPED;
    const bool sky         = key.program_ == Program::SKY;
    const bool shadow      = key.IsShadow();
    const bool depthVertex = key.IsDepthMaterial() || (shadow && key.displacement_);
    /*
     * Optical layers reuse the same vertex programs. The optional substrate shader extends
     * only the sixteen combinations of base map, shadows, transmission and coating.
     */
    constexpr unsigned kCoatShaderBase        = 25;
    constexpr unsigned kShadowReceiverBase    = 33;
    constexpr unsigned kSubstrateShaderBase   = 35;
    constexpr unsigned kColorEffectShader     = 51;
    constexpr unsigned kTransitionShaderSlot  = 53;
    constexpr unsigned kUnrealBloomShader     = 52;
    constexpr unsigned kPointVertexBase       = 68;
    constexpr unsigned kGaussianVertex        = 74;
    constexpr unsigned kWideLineVertex        = 76;
    constexpr unsigned kWideLineQuadVertex    = 77;
    constexpr unsigned kShadowAlphaVertex     = 82;
    constexpr unsigned kShadowAlphaFragment   = 84;
    constexpr unsigned kShadowInstanceSlot    = 85;
    constexpr unsigned kShadowAlphaEntry      = 56;
    constexpr unsigned kShadowAlphaPoseEntry  = 57;
    constexpr unsigned kShadowInstanceEntry   = 59;
    constexpr unsigned kShadowInstancePose    = 60;
    constexpr unsigned kSpriteSlot            = 87;
    constexpr unsigned kSpriteAlphaVertexSlot = 90;
    constexpr unsigned kSpriteEntry           = 61;
    constexpr unsigned kSpriteAlphaVertex     = 64;
    constexpr unsigned kMeshDepthSlot         = 91;
    constexpr unsigned kMeshDepthVertexSlot   = 94;
    constexpr unsigned kMeshDepthEntry        = 65;
    constexpr unsigned kMeshDepthVertexEntry  = 68;
    constexpr unsigned kMeshDepthPoseEntry    = 69;
    constexpr unsigned kDisplacedVertexEntry  = 70;
    constexpr unsigned kDisplacedPoseEntry    = 71;
    constexpr unsigned kBasicMapSlot          = 98;
    constexpr unsigned kBasicMapEntry         = 72;
    constexpr unsigned kBasicMapVertex        = 73;
    constexpr unsigned kBasicMapPose          = 74;
    constexpr unsigned kMatcapSlot            = 101;
    constexpr unsigned kMatcapEntry           = 75;
    constexpr unsigned kToonSlot              = 103;
    constexpr unsigned kToonEntry             = 77;
    constexpr unsigned kBasicCubeSlot         = 107;
    constexpr unsigned kBasicCubeEntry        = 81;
    constexpr unsigned kBasicCubeVertex       = 82;
    constexpr unsigned kBasicCubePose         = 83;
    constexpr unsigned kClassicCubeSlot       = 110;
    constexpr unsigned kClassicCubeEntry      = 84;
    constexpr unsigned kSceneAoSlot           = 114;
    constexpr unsigned kSceneAoEntry          = 88;
    constexpr unsigned kSceneGiSlot           = kSceneAoSlot + 3;
    constexpr unsigned kSceneGiEntry          = kSceneAoEntry + 3;
    constexpr unsigned kSceneGiHistoryEntry   = kSceneGiEntry + 3;
    constexpr unsigned kSceneSsrSlot          = kSceneGiSlot + 4;
    constexpr unsigned kSceneSsrEntry         = kSceneGiHistoryEntry + 1;
    constexpr unsigned kMirroredResolveSlot   = kSceneSsrSlot + 2;
    constexpr unsigned kMirroredResolveEntry  = kSceneSsrEntry + 2;
    constexpr unsigned kOutputCopySlot        = kMirroredResolveSlot + 1;
    constexpr unsigned kOutputCopyEntry       = kMirroredResolveEntry + 1;
    constexpr unsigned kVolumeSlot            = kOutputCopySlot + 1;
    constexpr unsigned kVolumeEntry           = kOutputCopyEntry + 1;
    static_assert(kVolumeSlot + 1 < std::tuple_size_v<decltype(shaders_)>);
    constexpr unsigned kLitShaderIndices[]{10, 11, 17, 18, 20, 21, 22, 23};
    const auto         shader = [&](unsigned cacheSlot) -> D3D12_SHADER_BYTECODE {
        const bool substrate = cacheSlot >= kSubstrateShaderBase && cacheSlot < kColorEffectShader;
        const bool receiver = cacheSlot >= kShadowReceiverBase && cacheSlot < kSubstrateShaderBase;
        const unsigned optical = substrate ? cacheSlot - kSubstrateShaderBase : 0;
        const bool     coat    = substrate
                                             ? optical >= 8
                                             : cacheSlot >= kCoatShaderBase && cacheSlot < kShadowReceiverBase;
        const auto index = cacheSlot >= kColorEffectShader ? 25u + cacheSlot - kColorEffectShader
                                   : substrate ? kLitShaderIndices[optical % 8]
                                   : receiver  ? (cacheSlot == kShadowReceiverBase ? 10u : 17u)
                                   : coat      ? kLitShaderIndices[cacheSlot - kCoatShaderBase]
                                               : cacheSlot;
        constexpr const char* kEntries[]{
            "MeshVertex",
            "CanvasVertex",
            "ScreenVertex",
            "SolidFragment",
            "CompositeFragment",
            "OutputFragment",
            "MeshFragment",
            "FxaaFragment",
            "MappedFragment",
            "LitVertex",
            "LitFragment",
            "LitMappedFragment",
            "MeshVertex",
            "LitVertex",
            "ScreenVertex",
            "SkyFragment",
            "ShadowMask",
            "LitFragment",
            "LitMappedFragment",
            "DownsampleFragment",
            "LitFragment",
            "LitMappedFragment",
            "LitFragment",
            "LitMappedFragment",
            "ShadowClip",
            "ColorEffectsFragment",
            "UnrealBloomCompositeFragment",
            "TransitionFragment",
            "LutFragment",
            "BokehFragment",
            "DepthPreviewFragment",
            "OutlineMaskFragment",
            "OutlineFragment",
            "SmaaEdgesFragment",
            "SmaaWeightsFragment",
            "SmaaBlendFragment",
            "HalftoneAtlasFragment",
            "HalftoneFragment",
            "RenderPixelatedFragment",
            "NormalFragment",
            "NormalMappedFragment",
            "OcclusionFragment",
            "PointQuadVertex",
            "PointUnitVertex",
            "PointQuadVertex",
            "PointUnitVertex",
            "PointFragment",
            "PointMappedFragment",
            "GaussianVertex",
            "GaussianFragment",
            "WideLineVertex",
            "WideLineQuadVertex",
            "WideLineFragment",
            "WideLineQuadFragment",
            "PlanarMirrorFragment",
            "DepthMirrorFragment",
            "ShadowAlphaVertex",
            "ShadowAlphaVertex",
            "ShadowAlphaFragment",
            "ShadowInstanceVertex",
            "ShadowInstanceVertex",
            "SpriteFragment",
            "SpriteMappedFragment",
            "SpriteAlphaFragment",
            "SpriteAlphaVertex",
            "MeshDepthFragment",
            "MeshDepthMappedFragment",
            "DisplacedShadowFragment",
            "MeshDepthVertex",
            "MeshDepthVertex",
            "MeshDepthVertex",
            "MeshDepthVertex",
            "BasicMapsFragment",
            "MeshVertex",
            "MeshVertex",
            "MatcapFragment",
            "MatcapMappedFragment",
            "LitFragment",
            "LitMappedFragment",
            "LitFragment",
            "LitMappedFragment",
            "BasicMapsFragment",
            "MeshVertex",
            "MeshVertex",
            "LitFragment",
            "LitMappedFragment",
            "LitFragment",
            "LitMappedFragment",
            "SceneAoGatherFragment",
            "SceneAoFilterFragment",
            "SceneAoResolveFragment",
            "SceneGiGatherFragment",
            "SceneGiFilterFragment",
            "SceneGiResolveFragment",
            "SceneGiHistoryFragment",
            "SceneSsrTraceFragment",
            "SceneSsrResolveFragment",
            "MirroredResolveFragment",
            "OutputCopyFragment",
            "VolumeVertex",
            "VolumeFragment"};
        const bool vertex = index == kVolumeEntry || index < 3 || index == 9 ||
                            (index >= 12 && index <= 14) || (index >= 42 && index <= 45) ||
                            index == 48 || index == 50 || index == 51 ||
                            index == kShadowAlphaEntry || index == kShadowAlphaPoseEntry ||
                            index == kShadowInstanceEntry || index == kShadowInstancePose ||
                            index == kSpriteAlphaVertex ||
                            (index >= kMeshDepthVertexEntry && index < kBasicMapEntry) ||
                            index == kBasicMapVertex || index == kBasicMapPose ||
                            index == kBasicCubeVertex || index == kBasicCubePose;
        const bool basicCube        = index >= kBasicCubeEntry && index < kClassicCubeEntry;
        const bool scaleBlendSource = !vertex && key.scale_blend_source_;
        const bool alphaCoverage    = !vertex && key.alpha_coverage_;
        const bool meshHeight       = vertex && !depthVertex && key.displacement_;
        const bool litHeight        = meshHeight && key.IsForwardMaterial();
        /*
         * Normal and lit vertex shaders can share the entry point, but they address
         * height in different tables and constant ranges.
         */
        const unsigned heightLayout = unsigned(meshHeight) + unsigned(litHeight);
        const unsigned variant = unsigned(key.alpha_hash_) | (unsigned(alphaCoverage) << 1) |
                                 (unsigned(key.instanced_) << 2) |
                                 (unsigned(scaleBlendSource) << 3) | (heightLayout << 4);
        const unsigned guides = vertex ? 0u
                                               : unsigned(key.ambient_guide_) |
                                             (unsigned(key.diffuse_guide_) << 1) |
                                             (unsigned(key.reflection_guide_) << 2);
        const auto     entryKey = cacheSlot * unsigned(shaders_[cacheSlot].size()) + variant;
        auto& blob = guides ? guide_shaders_[entryKey * 8 + guides] : shaders_[cacheSlot][variant];
        if (!blob) {
            ComPtr<ID3DBlob> errors;
            auto source = std::string{kScreenOutputShader} + kSceneRasterShader + kRasterShader;
            if (guides & 1u) {
                source.insert(0, "#define NXR_RENDER_AO_GUIDE 1\n");
            }
            if (guides & 2u) {
                source.insert(0, "#define NXR_RENDER_GI_GUIDE 1\n");
            }
            if (guides & 4u) {
                source.insert(0, "#define NXR_RENDER_SSR_GUIDE 1\n");
            }
            if (basicCube || (index >= kBasicMapEntry && index < kMatcapEntry)) {
                /*
                 * Only mapped Basic meshes interpolate additional coordinates.
                 * Ordinary unlit meshes retain their original bytecode and input footprint.
                 */
                source.insert(0, kBasicMapConstants);
                source.insert(0, "#define NXR_RENDER_BASIC_MAPS 1\n");
                if (basicCube) {
                    PrependMaterialCube(source);
                    source.insert(0, "#define NXR_RENDER_BASIC_CUBE 1\n");
                }
            }
            if (key.instanced_) {
                source.insert(0, kInstanceShader);
            }
            if (coat) {
                source.insert(0, "#define NXR_RENDER_CLEARCOAT 1\n");
            }
            if (receiver) {
                source.insert(0, "#define NXR_RENDER_SHADOW_RECEIVER 1\n");
            }
            if (index == 12 || index == 13 || index == kShadowAlphaPoseEntry ||
                index == kShadowInstancePose || index == kMeshDepthPoseEntry ||
                index == kDisplacedPoseEntry || index == kBasicMapPose || index == kBasicCubePose) {
                source = std::string{"#define NXR_RENDER_DEFORM 1\n"} + kDeformationShader + source;
            }
            if (index == 7) {
                source.append(kFxaaShader);
            } else if (index == 14 || index == 15) {
                source.append(kEnvironmentShader);
            } else if (index == 16 || index == 24) {
                source.append(kShadowMaskShader);
            } else if (index == 25) {
                source.append(kD3D12PostNoiseShading).append(kColorEffectsShader);
            } else if (index == 26) {
                source = kUnrealBloomCompositeShader;
            } else if (index == 27) {
                source.append(kTransitionShader);
            } else if (index == 28) {
                source.append(kLutShader);
            } else if (index == 29 || index == 30) {
                source.append(kDepthEffectsShader);
            } else if (index == 31 || index == 32) {
                source = kOutlineShader;
            } else if (index == 36 || index == 37) {
                source.append(kD3D12PostNoiseShading).append(kHalftoneShader);
            } else if (index == 38) {
                source.append(kRenderPixelatedShader);
            } else if (index == 39 || index == 40) {
                source.append(kD3D12PunctualLightShading)
                    .append(kEnvironmentShader)
                    .append(kLitSurfaceShader)
                    .append(kNormalShader);
            } else if (index == 41) {
                AppendOcclusionShader(source);
            } else if (index == kMirroredResolveEntry) {
                /*
                 * A multisample SRV occupies the standard image slot. Use
                 * its own declaration so no Texture2D alias can be sampled.
                 */
                source = kMirroredResolveShader;
            } else if (index >= kVolumeEntry) {
                source.append(kVolumeShader);
            } else if (index == kOutputCopyEntry) {
                source.append(kOutputCopyShader);
            } else if (index >= kSceneSsrEntry) {
                AppendSceneReflections(source, index != kSceneSsrEntry);
            } else if (index == kSceneGiHistoryEntry) {
                AppendSceneIndirectHistory(source);
            } else if (index >= kSceneGiEntry) {
                AppendSceneIndirect(source, index - kSceneGiEntry);
            } else if (index >= kSceneAoEntry) {
                AppendSceneOcclusion(source);
            } else if (index >= kClassicCubeEntry) {
                /*
                 * Classic vertices reuse the regular forward bytecode. Only the explicit
                 * cube pixel variants replace scene ambient radiance with a material lookup.
                 */
                PrependMaterialCube(source);
                source.insert(0, "#define NXR_RENDER_LIT_CUBE 1\n");
                source.append(kD3D12PunctualLightShading)
                    .append(kEnvironmentShader)
                    .append(kMaterialCubeSampling);
                if (index >= kClassicCubeEntry + 2) {
                    AppendShadowSampling(source);
                }
                source.append(kLitSurfaceShader)
                    .append(kD3D12PbrEnvironmentAlbedo)
                    .append(kLitShader);
            } else if (basicCube) {
                if (index == kBasicCubeEntry) {
                    source.append(kEnvironmentShader)
                        .append(kMaterialCubeSampling)
                        .append(kBasicMapShader);
                }
            } else if (index >= kToonEntry) {
                /*
                 * Toon needs the same punctual and shadow geometry as Lambert but
                 * uses its own ramp and skips the glossy and environment lobes.
                 */
                source.append(kD3D12PunctualLightShading).append(kEnvironmentShader);
                if (index >= kToonEntry + 2) {
                    AppendShadowSampling(source);
                }
                source.append(kLitSurfaceShader);
                AppendToon(source);
                source.append(kD3D12PbrEnvironmentAlbedo).append(kLitShader);
            } else if (index >= kMatcapEntry) {
                source.append(kLitSurfaceShader);
                AppendMatcap(source);
            } else if (index >= kBasicMapEntry) {
                if (index == kBasicMapEntry) {
                    source.append(kBasicMapShader);
                }
            } else if (index >= kMeshDepthEntry) {
                AppendMeshDepthShader(source);
            } else if (index >= kSpriteEntry) {
                source.append(kSpriteShader);
            } else if (index >= kShadowInstanceEntry) {
                source.append(kShadowInstanceShader);
            } else if (index >= kShadowAlphaEntry) {
                source.append(kShadowAlphaShader);
            } else if (index >= 54) {
                source.append(kPlanarReflectionShader);
            } else if (index >= 50) {
                const bool quad = index == 51 || index == 53;
                source.append(kWideLineControlsShader)
                    .append(kD3D12WideLineCapShading)
                    .append(quad ? kWideLineQuadShader : kWideLineShader);
            } else if (index == 48 || index == 49) {
                source.append(kGaussianShader);
            } else if (index >= 42) {
                if (index == 44 || index == 45) {
                    source.insert(0, "#define NXR_RENDER_POINT_MORPH 1\n");
                }
                source.append(kPointShader);
            } else if (index >= 33) {
                source.append(kSmaaShader);
            } else if (index >= 9 && index != 19) {
                source.append(kD3D12PunctualLightShading).append(kEnvironmentShader);
                if (index == 17 || index == 18 || index >= 22) {
                    AppendShadowSampling(source);
                }
                if (index >= 20) {
                    AppendTransmission(source);
                }
                if (substrate) {
                    AppendSubstrate(source);
                }
                source.append(kLitSurfaceShader);
                if (!vertex) {
                    /*
                     * Rectangles are View data. Their presence can change without
                     * recompiling the shader or selecting a different pipeline.
                     */
                    AppendRectArea(source);
                    source.append(kClosureBindings)
                        .append(kClosureOcclusion)
                        .append(kClosureRaycast)
                        .append(kClosureProgram);
                }
                source.append(kD3D12PbrEnvironmentAlbedo).append(kLitShader);
            }
            /*
             * Ordinary meshes carry no hash varying and skip the fractional
             * texture footprint path. Opacity and cutoff remain draw data.
             */
            if (key.alpha_hash_) {
                source.insert(0, "#define NXR_RENDER_ALPHA_HASH 1\n");
            }
            /*
             * Coverage changes fragment evaluation and the output merger. The vertex
             * bytecode still uses the same position and interpolation layout.
             */
            if (alphaCoverage) {
                source.insert(0, "#define NXR_RENDER_ALPHA_COVERAGE 1\n");
            }
            if (key.instanced_) {
                source.insert(0, "#define NXR_RENDER_INSTANCED 1\n");
            }
            if (scaleBlendSource) {
                source.insert(0, "#define NXR_RENDER_SCALE_BLEND_SOURCE 1\n");
            }
            if (meshHeight || (index >= kDisplacedVertexEntry && index < kBasicMapEntry)) {
                source.insert(0, kVertexHeightShader);
                source.insert(0, "#define NXR_RENDER_MESH_DISPLACEMENT 1\n");
                if (litHeight) {
                    /*
                     * Lit stages can use the full layered fragment constants. Keep the
                     * vertex suffix independent of the pixel shader chosen for the same PSO.
                     */
                    constexpr auto padding =
                        (kLitHeightOffset - kLitRasterBytes) / sizeof(glm::vec4);
                    source.insert(
                        0,
                        "#define NXR_RENDER_LIT_HEIGHT_PADDING " + std::to_string(padding) + "\n");
                }
            }
            const auto result = D3DCompile(
                source.data(),
                source.size(),
                "nerion-raster",
                nullptr,
                nullptr,
                kEntries[index],
                vertex ? "vs_5_0" : "ps_5_0",
                D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS,
                0,
                &blob,
                &errors);
            if (FAILED(result) && errors) {
                throw std::runtime_error(
                    std::string{kEntries[index]} + ": " +
                    static_cast<const char*>(errors->GetBufferPointer()));
            }
            Check(result, "compile native shader");
        }
        return {blob->GetBufferPointer(), blob->GetBufferSize()};
    };
    constexpr D3D12_INPUT_ELEMENT_DESC meshInputs[]{
        {"POSITION",
         0, DXGI_FORMAT_R32G32B32_FLOAT,
         0, 0,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",
         0, DXGI_FORMAT_R32G32B32A32_FLOAT,
         1, 0,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD",
         0, DXGI_FORMAT_R32G32_FLOAT,
         0, UINT(offsetof(Vertex, uv_)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD",
         1, DXGI_FORMAT_R32G32_FLOAT,
         2, 0,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD",
         2, DXGI_FORMAT_R32G32_FLOAT,
         2, 8,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD",
         3, DXGI_FORMAT_R32G32_FLOAT,
         2, 16,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",
         0, DXGI_FORMAT_R32G32B32_FLOAT,
         0, UINT(offsetof(Vertex, normal_)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",
         0, DXGI_FORMAT_R32G32B32A32_FLOAT,
         0, UINT(offsetof(Vertex, tangent_)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };

    const D3D12_INPUT_ELEMENT_DESC rectangles[]{
        {"POSITION",
         0, DXGI_FORMAT_R32G32B32A32_FLOAT,
         0,  0,
         D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {   "COLOR",
         0, DXGI_FORMAT_R32G32B32A32_FLOAT,
         0, 16,
         D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1}
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root_.Get();
    pso.VS             = shader(
        key.IsPoint() ? kPointVertexBase + 2 * unsigned(key.deformed_) +
                            unsigned(key.topology_ == D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT)
        : key.program_ == Program::VOLUME         ? kVolumeSlot
        : key.program_ == Program::GAUSSIAN       ? kGaussianVertex
        : key.program_ == Program::WIDE_LINE      ? kWideLineVertex
        : key.program_ == Program::WIDE_LINE_QUAD ? kWideLineQuadVertex
        : shadow && key.instanced_ ? kShadowInstanceSlot + unsigned(key.deformed_)
        : key.program_ == Program::SPRITE_ALPHA ? kSpriteAlphaVertexSlot
        : key.program_ == Program::BASIC_MAPS ? kBasicMapSlot + 1 + unsigned(key.deformed_)
        : key.program_ == Program::BASIC_CUBE ? kBasicCubeSlot + 1 + unsigned(key.deformed_)
        : depthVertex
            ? kMeshDepthVertexSlot + 2 * unsigned(key.displacement_) + unsigned(key.deformed_)
        : key.program_ == Program::SHADOW_ALPHA_MAP ? kShadowAlphaVertex + unsigned(key.deformed_)
        : sky           ? 2
        : key.deformed_ ? (lit ? 13 : 12)
        : lit           ? 9
        : mesh          ? 0
        : canvas        ? 1
                        : 2);
    constexpr unsigned kFragmentEntry[]{
        6,
        3,
        4,
        5,
        7,
        8,
        10,
        11,
        15,
        0,
        16,
        19,
        24,
        kColorEffectShader,
        kUnrealBloomShader,
        kTransitionShaderSlot,
        54,
        55,
        56,
        57,
        58,
        59,
        60,
        61,
        62,
        63,
        64,
        67,
        65,
        66,
        72,
        73,
        75,
        78,
        79,
        80,
        81,
        kShadowAlphaFragment,
        kSpriteSlot,
        kSpriteSlot + 1,
        kSpriteSlot + 2,
        kMeshDepthSlot,
        kMeshDepthSlot + 1,
        kMeshDepthSlot + 2,
        kBasicMapSlot,
        kMatcapSlot,
        kMatcapSlot + 1,
        kToonSlot,
        kToonSlot + 1,
        kBasicCubeSlot,
        kClassicCubeSlot,
        kClassicCubeSlot + 1,
        kSceneAoSlot,
        kSceneAoSlot + 1,
        kSceneAoSlot + 2,
        kSceneGiSlot,
        kSceneGiSlot + 1,
        kSceneGiSlot + 3,
        kSceneGiSlot + 2,
        kSceneSsrSlot,
        kSceneSsrSlot + 1,
        kMirroredResolveSlot,
        kOutputCopySlot,
        kVolumeSlot + 1};
    static_assert(std::size(kFragmentEntry) == unsigned(Program::VOLUME) + 1);
    if (key.program_ != Program::SHADOW) {
        const unsigned mapped = unsigned(key.program_ == Program::LIT_MAPPED);
        const unsigned litVariant =
            4 * unsigned(key.transmission_) + 2 * unsigned(key.shadows_) + mapped;
        const bool toon = key.program_ == Program::TOON || key.program_ == Program::TOON_MAPPED;
        const bool classicCube =
            key.program_ == Program::LIT_CUBE || key.program_ == Program::LIT_CUBE_MAPPED;
        pso.PS = shader(
            toon ? kToonSlot + 2 * unsigned(key.shadows_) +
                       unsigned(key.program_ == Program::TOON_MAPPED)
            : classicCube ? kClassicCubeSlot + 2 * unsigned(key.shadows_) +
                                unsigned(key.program_ == Program::LIT_CUBE_MAPPED)
            : key.shadow_receiver_ ? kShadowReceiverBase + unsigned(key.shadows_)
            : key.substrate_    ? kSubstrateShaderBase + 8 * unsigned(key.clearcoat_) + litVariant
            : key.clearcoat_    ? kCoatShaderBase + litVariant
            : key.transmission_ ? 20 + 2 * unsigned(key.shadows_) + mapped
            : key.shadows_      ? 17 + mapped
                                : kFragmentEntry[unsigned(key.program_)]);
    }
    if ((mesh && !sky && !key.IsPoint() && !key.IsWideLine() && key.program_ != Program::GAUSSIAN &&
         key.program_ != Program::VOLUME) ||
        canvas) {
        pso.InputLayout = {
            mesh ? meshInputs : rectangles,
            lit                                                  ? 8u
            : depthVertex || key.program_ == Program::BASIC_CUBE ? 7u
            : mesh                                               ? 6u
                                                                 : 2u};
    }
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = key.side_ == MaterialSide::DOUBLE  ? D3D12_CULL_MODE_NONE
                                   : key.side_ == MaterialSide::FRONT ? D3D12_CULL_MODE_BACK
                                                                      : D3D12_CULL_MODE_FRONT;
    pso.RasterizerState.FrontCounterClockwise = !key.mirrored_;
    pso.RasterizerState.DepthBias             = key.depth_bias_;
    pso.RasterizerState.SlopeScaledDepthBias  = key.slope_depth_bias_;
    pso.RasterizerState.DepthClipEnable       = TRUE;
#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
    if (key.dynamic_depth_bias_) {
        pso.Flags = D3D12_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS;
    }
#endif
    pso.RasterizerState.MultisampleEnable = key.samples_ > 1;
    pso.BlendState.AlphaToCoverageEnable  = key.alpha_coverage_ && key.samples_ > 1;
    pso.BlendState.RenderTarget[0]        = NativeBlend(key.blend_, key.color_write_);
    pso.DepthStencilState.DepthEnable     = key.depth_test_;
    pso.DepthStencilState.DepthWriteMask =
        key.depth_write_ ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc =
        static_cast<D3D12_COMPARISON_FUNC>(unsigned(key.compare_) + 1);
    pso.DSVFormat             = mesh ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_UNKNOWN;
    pso.SampleMask            = UINT_MAX;
    pso.PrimitiveTopologyType = key.topology_;
    pso.NumRenderTargets      = shadow ? 0 : 1;
    pso.RTVFormats[0]         = key.format_;
    pso.SampleDesc.Count      = key.samples_;
    if (key.ambient_guide_ || key.diffuse_guide_ || key.reflection_guide_) {
        /*
         * Each visible opaque fragment replaces its guides independently of the
         * color target's blend equation. Color masks still preserve every output.
         */
        const auto guideBlend = NativeBlend(BlendKey(MaterialBlendMode::NONE), key.color_write_);
        pso.BlendState.IndependentBlendEnable = TRUE;
        const auto attach                     = [&](DXGI_FORMAT format) {
            const auto slot                   = pso.NumRenderTargets++;
            pso.RTVFormats[slot]              = format;
            pso.BlendState.RenderTarget[slot] = guideBlend;
        };
        attach(DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (key.reflection_guide_) {
            attach(DXGI_FORMAT_R16G16B16A16_FLOAT);
        }
        if (key.diffuse_guide_) {
            attach(DXGI_FORMAT_R8G8B8A8_UNORM);
        }
        if (key.ambient_guide_) {
            attach(DXGI_FORMAT_R16G16B16A16_FLOAT);
        }
    }
    if (key.program_ == Program::SCENE_AO_RESOLVE || key.program_ == Program::SCENE_GI_RESOLVE) {
        /*
         * Screen irradiance adds or subtracts RGB while keeping destination
         * alpha available for later transparent draws and View composition.
         */
        auto& blend       = pso.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend    = D3D12_BLEND_ONE;
        blend.DestBlend   = D3D12_BLEND_ONE;
        blend.BlendOp     = key.program_ == Program::SCENE_AO_RESOLVE ? D3D12_BLEND_OP_REV_SUBTRACT
                                                                      : D3D12_BLEND_OP_ADD;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED |
                                      D3D12_COLOR_WRITE_ENABLE_GREEN |
                                      D3D12_COLOR_WRITE_ENABLE_BLUE;
    }
    ComPtr<ID3D12PipelineState> pipeline;
    Check(
        device_->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline)), "create graphics PSO");
    return pipeline;
}

/**
 * @brief Bound cache residency independently of how many material objects were created.
 */
void Pipelines::Trim() {
    TrimMesh(capacity_);
    shadow_cache_.Trim(24, [](auto&) noexcept {});
}

/**
 * @brief Count bytecode blobs retained across fixed-state pipeline variants.
 * @return Number of populated shader entries, including the scene lighting guides.
 */
std::size_t Pipelines::CachedShaderCount() const noexcept {
    const auto  compiled = [](const auto& blob) { return blob.Get() != nullptr; };
    std::size_t count    = 0;

    /*
     * Missing entries are either dormant variants or failed compilations.
     */
    for (const auto& variants : shaders_) {
        count += static_cast<std::size_t>(std::ranges::count_if(variants, compiled));
    }
    const auto guides = std::ranges::count_if(
        guide_shaders_, [&](const auto& entry) { return compiled(entry.second); });
    return count + static_cast<std::size_t>(guides);
}

}  // namespace XOS::Nerion::Detail::D3D
