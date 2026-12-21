/**
 * @file encoder.cc
 * @brief Translate ordered compositor commands to native barriers, draws, resolves and copies.
 */

#include "encoder.h"
#include "../../../scene/ibl/rotation.h"
#include "skia-context.h"
#include "../../material-cube-uniforms.h"
#include "../../raster-instance.h"
#include "../../shadow-instance.h"
#include "lit-material.h"
#include "root-bindings.h"
#include "substrate-material.h"
#include "../../../postprocess/pass/color-controls.h"
#include "../../../postprocess/pass/smaa-lookup.h"
#include "../../../scene/ibl/specular-integration.h"
#include "../../clip-shift.h"
#include "../../../scene/morph-deltas.h"
#include "../../point-uniforms.h"
#include "../../shadow-draw.h"
#include "../../shadow-indices.h"
#include "../../texture-uv.h"
#include "../../vertex-bytes.h"
#include "../../msaa-sample-locations.h"
#include "../../wireframe-indices.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <glm/gtc/matrix_inverse.hpp>
#include <set>
#include <unordered_set>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Express the shared mirrored grid in D3D12's signed sixteenths from the pixel center.
 */
constexpr auto kMirroredSamplePositions = [] {
    std::array<D3D12_SAMPLE_POSITION, kMirroredMsaa4xLocations.size()> positions{};

    /*
     * The shared values are exact multiples of one sixteenth in top-down coordinates.
     */
    for (std::size_t index = 0; index < positions.size(); ++index) {
        const auto& point = kMirroredMsaa4xLocations[index];
        positions[index]  = {
            static_cast<INT8>(point[0] * 16.0f - 8.0f), static_cast<INT8>(point[1] * 16.0f - 8.0f)};
    }
    return positions;
}();

/**
 * @brief Identify forward passes that can keep the whole depth buffer bottom-up.
 * @param frame Frame owning the draw packets and target descriptions.
 * @param pass Scene pass about to begin on a fixed four-sample grid.
 * @return True when every packet uses the ordinary local-to-clip transform.
 */
bool CanReflectRaster(const Frame& frame, const DrawPass& pass) {
    const auto& target = frame.targets_[pass.target_];
    /*
     * A depth consumer must see top-down coordinates. A color-only backdrop
     * can use the same row reversal as the final color resolve.
     */
    if (target.sample_depth_ || pass.screen_lighting_ ||
        pass.clip_ != PixelRect{0, 0, target.size_.width_, target.size_.height_} || !pass.count_) {
        return false;
    }
    /*
     * Edge lists and camera-facing sprite quads use the mesh projection, including
     * the alpha-map variant. Points reflect their expanded footprint separately.
     * Splats, wide lines and mirrors still require a top-down pass.
     */
    const auto draws = std::span{frame.draws_}.subspan(pass.first_, pass.count_);
    return std::ranges::all_of(draws, [](const Draw& draw) {
        return draw.geometry_ && !draw.reflection_ &&
               (!draw.geometry_->Vertices().empty() || !draw.geometry_->PointVertices().empty());
    });
}

/**
 * @brief Match the effect selectors implemented by the fullscreen shaders.
 * @param kind Effect already lowered into a generic image pass by the stack.
 * @return True when all inputs and the shader for this selector are available.
 */
bool SupportsImageEffect(PostEffect::Kind kind) noexcept {
    switch (kind) {
    case PostEffect::FXAA:
    case PostEffect::SMAA:
    case PostEffect::SMAA_EDGES:
    case PostEffect::VIGNETTE:
    case PostEffect::SEPIA:
    case PostEffect::RGB_SHIFT:
    case PostEffect::LUMINOSITY:
    case PostEffect::BRIGHTNESS_CONTRAST:
    case PostEffect::HUE_SATURATION:
    case PostEffect::DOT_SCREEN:
    case PostEffect::PIXELATE:
    case PostEffect::SOBEL:
    case PostEffect::COLORIFY:
    case PostEffect::GAUSSIAN_BLUR:
    case PostEffect::BLOOM:
    case PostEffect::BLOOM_CONVOLUTION:
    case PostEffect::FILM:
    case PostEffect::AFTERIMAGE:
    case PostEffect::UNREAL_BLOOM:
    case PostEffect::UNREAL_BLOOM_EXTRACT:
    case PostEffect::UNREAL_BLOOM_BLUR:
    case PostEffect::TEXTURE_OVERLAY:
    case PostEffect::GLITCH:
    case PostEffect::CUBE_TEXTURE:
    case PostEffect::SSAO_RESOLVE:
    case PostEffect::SAO_RESOLVE:
    case PostEffect::SSR_FILTER:
    case PostEffect::SSR_RESOLVE:
    case PostEffect::CAPTURE_OVERLAY:      return true;
    default:                               return false;
    }
}

/**
 * @brief Keep intermediate copies, including individual cube faces, on the graphics path.
 * @param frame Ordered attachment plan for this submission.
 * @param copy Validated transfer between two distinct attachments.
 * @return True when the destination stays in graphics use instead of leaving the graph.
 */
[[nodiscard]] bool BlitWithinFrame(const Frame& frame, const CopyColorPass& copy) noexcept {
    return copy.target_ != frame.output_target_;
}

/**
 * @brief Root tables shared by fullscreen stages and later scene draws, in input order.
 */
constexpr UINT kImageInputRoots[]{
    1,
    3,
    kEnvironmentRoot,
    kShadowTextureRoot,
    kBackdropRoot,
    kClearcoatImageRoot};
static_assert(std::size(kImageInputRoots) >= UnrealBloomOptions::level_count_);

/**
 * @brief Recover the input and output states before subsequent passes reuse them.
 * @param commands List that issued the forward transitions and draw.
 * @param barriers Exact transitions applied before the fullscreen draw.
 */
void RestoreFullscreen(
    ID3D12GraphicsCommandList*        commands,
    std::span<D3D12_RESOURCE_BARRIER> barriers) noexcept {
    for (auto& barrier : barriers) {
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    }
    commands->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
}

}  // namespace

/**
 * @brief Reject unsupported operations before touching retained images or opening a command list.
 * @param frame Frame plan supplied by the compositor.
 * @param outputFormat Override for the terminal transient target, or UNKNOWN for its planned
 * format.
 * @param exportColor Whether the device will read the resolved image for a native format transfer.
 * @return Number of sampled-image descriptors needed by the list.
 */
UINT Encoder::CheckPlan(const Frame& frame, DXGI_FORMAT outputFormat, bool exportColor) {
    try {
        custom_passes_.clear();
#if defined(NXR_RENDER_HAS_D3D12_SKIA)
        /*
         * Skia submits before the compositor list. Its return barriers and CPU wrappers
         * apply only to dedicated retained, single-sample color images.
         */
        for (const auto& pass : frame.skia_) {
            if (pass.target_ >= frame.targets_.size() || !pass.painter_ || !*pass.painter_) {
                throw std::logic_error("D3D12 Skia View has an invalid paint pass");
            }
            const auto& target = frame.targets_[pass.target_];
            if (!target.image_ || !target.skia_ || target.samples_ != 1 ||
                target.transmission_backdrop_) {
                throw std::logic_error(
                    "D3D12 Skia View needs a retained single-sample color target");
            }
        }
#else
        if (!frame.skia_.empty()) {
            throw std::runtime_error("D3D12 SkiaView requires a Ganesh Direct3D build");
        }
#endif
        UINT                                images        = unsigned(exportColor);
        bool                                usesLighting  = false;
        bool                                usesEmptyCube = false;
        std::unordered_set<const Texture*>  materialImages;
        std::set<CoreImageKey>              coreImages;
        std::unordered_set<const ColorLut*> lookups;
        std::unordered_set<unsigned>        mirrorImages;
        std::unordered_set<unsigned>        captureImages;
        bool                                usesSmaaLookup = false;
        /*
         * A unique material contributes at most one descriptor for its packed or native
         * data image. Identical underlying images can still share that slot during encoding.
         */
        std::unordered_set<const MeshMaterial*> substrateImages;
        /*
         * Scene environments, skies and material cubes use the same descriptor heap.
         * Count each readable capture once and reject destination feedback during admission.
         */
        const auto admitCapture = [&](unsigned source, unsigned target) {
            const auto& destination = frame.targets_[target];
            if (source >= frame.targets_.size() || source == target ||
                (destination.image_ && destination.image_ == frame.targets_[source].image_)) {
                throw std::logic_error("D3D12 environment capture aliases its destination");
            }
            captureImages.insert(source);
        };
        for (const auto& pass : frame.passes_) {
            if (const auto* scene = std::get_if<DrawPass>(&pass)) {
                /*
                 * The fixed-grid resolve reads the multisampled attachment through
                 * one SRV. Reserve its slot before command recording can begin.
                 */
                const auto& raster = frame.targets_[scene->target_];
                images += raster.samples_ >= kMirroredSamplePositions.size() &&
                          raster.UsesMirroredSampleLocations();
                if (const auto& screen = scene->screen_lighting_) {
                    const auto& attachment = frame.targets_[scene->target_];
                    if ((!screen->occlusion_ && !screen->indirect_ && !screen->reflections_) ||
                        !attachment.sample_depth_ || attachment.samples_ != 1) {
                        throw std::logic_error(
                            "D3D12 opaque lighting needs single-sample scene depth");
                    }
                    const auto validGrid = [](unsigned stride) {
                        return stride == 2 || stride == 4;
                    };
                    if (screen->occlusion_) {
                        if (!validGrid(screen->occlusion_->downsample_)) {
                            throw std::logic_error("D3D12 scene AO has an invalid grid size");
                        }
                        images += 5;
                    }
                    if (screen->reflections_) {
                        /*
                         * The full opaque pyramid, material guides, and history each
                         * have sampleable views in the frame's descriptor heap.
                         */
                        images += Target::MipCount(attachment.size_) + 4;
                        if (const auto& history = screen->reflection_history_) {
                            images += 1u + unsigned(history->previous_.has_value());
                        }
                    }
                    if (screen->indirect_) {
                        if (!validGrid(screen->indirect_->downsample_)) {
                            throw std::logic_error("D3D12 scene GI has an invalid grid size");
                        }
                        /*
                         * Opaque color, depth, normal, response and the two scratch images are
                         * sampled through the heap. Each history atlas adds one descriptor.
                         */
                        images += 6;
                        if (const auto& history = screen->history_) {
                            images += 1u + unsigned(history->previous_.has_value());
                        }
                    }
                }
                if (scene->environment_target_) {
                    admitCapture(*scene->environment_target_, scene->target_);
                }
                if (scene->transmission_start_) {
                    /*
                     * One descriptor addresses the whole filtered image. Each GPU reduction
                     * also needs a descriptor that hides every mip except its input.
                     */
                    images += scene->HasUniformTransmissionBackdrop()
                                  ? 1u
                                  : Target::MipCount(scene->clip_.Size());
                }
                if (scene->shadows_) {
                    ++images;
                    for (std::size_t i = 0; i < scene->shadows_->casters_.size(); ++i) {
                        const auto&      caster = frame.draws_[scene->shadows_->casters_[i]];
                        const ShadowDraw depth(caster);
                        if (caster.geometry_->Topology() != PrimitiveTopology::TRIANGLES &&
                            !caster.geometry_->IsLine()) {
                            throw std::runtime_error(
                                "D3D12 shadow caster requests an unsupported depth path");
                        }
                        if (depth.alpha_mask_) {
                            const auto& map = caster.Material().map_;
                            materialImages.insert(
                                Texture::ImageSource(map ? map : SpecularIntegration()).get());
                            if (depth.alpha_map_) {
                                materialImages.insert(Texture::ImageSource(depth.alpha_map_).get());
                            }
                        }
                        if (depth.displacement_map_) {
                            materialImages.insert(
                                Texture::ImageSource(depth.displacement_map_).get());
                        }
                    }
                }
                if (scene->environment_) {
                    materialImages.insert(Texture::ImageSource(scene->environment_).get());
                }
                for (std::size_t i = scene->first_; i < scene->first_ + scene->count_; ++i) {
                    const auto& draw     = frame.draws_[i];
                    const auto& material = draw.Material();
                    if (draw.PointSettings().volume_) {
                        /*
                         * Reserve one 3D grid and one transfer texture for this view.
                         */
                        images += 2;
                        continue;
                    }
                    if (draw.environment_background_) {
                        const auto& sky = material.EnvironmentAtlas();
                        if (draw.cube_target_) {
                            admitCapture(*draw.cube_target_, scene->target_);
                        } else if (!sky) {
                            throw std::runtime_error("D3D12 sky has no visible environment atlas");
                        } else {
                            materialImages.insert(Texture::ImageSource(sky).get());
                        }
                        continue;
                    }

                    /*
                     * Uploaded cube textures use the normal immutable image cache. A zero
                     * strength classic cube still overrides scene irradiance and binds a null SRV.
                     */
                    const auto* cube  = material.EnvironmentParameters();
                    const auto& atlas = material.EnvironmentAtlas();
                    const bool  hasCube =
                        draw.cube_target_ || (cube && cube->env_map_ && cube->env_map_->Atlas());
                    const bool activeCube = hasCube && cube && cube->reflectivity_ != 0;
                    if (draw.cube_target_) {
                        admitCapture(*draw.cube_target_, scene->target_);
                        if (!material.Lit()) {
                            /*
                             * A GPU-backed Basic cube can have no authored 2D images. Its
                             * unused tables all share the one typed null descriptor.
                             */
                            usesEmptyCube = true;
                        }
                    }
                    if (atlas) {
                        materialImages.insert(Texture::ImageSource(atlas).get());
                    } else if (hasCube && !activeCube && material.Lit()) {
                        usesEmptyCube = true;
                    }
                    if (const auto* normal = material.Normal()) {
                        if (normal->displacement_map_) {
                            materialImages.insert(
                                Texture::ImageSource(normal->displacement_map_).get());
                        }
                        if (const auto& detail = SurfaceDetail(material)) {
                            materialImages.insert(Texture::ImageSource(detail).get());
                        }
                    } else if (const auto* depth = material.Depth()) {
                        if (depth->alpha_map_ && depth->alpha_test_ > 0) {
                            materialImages.insert(Texture::ImageSource(depth->alpha_map_).get());
                        }
                        if (depth->displacement_map_) {
                            materialImages.insert(
                                Texture::ImageSource(depth->displacement_map_).get());
                        }
                    } else if (const auto* sprite = material.SpriteSettings()) {
                        if (sprite->alpha_map_) {
                            materialImages.insert(Texture::ImageSource(sprite->alpha_map_).get());
                        }
                    } else if (material.MappedUnlit()) {
                        /*
                         * Basic maps share the shadow-safe image cache and require no light block.
                         * A separate red-channel image can weight its cube.
                         */
                        const auto& basic = material.unlit_;
                        if (activeCube && basic.specular_map_) {
                            materialImages.insert(Texture::ImageSource(basic.specular_map_).get());
                        }
                        const auto& alpha = material.AlphaMap();
                        if (alpha) {
                            materialImages.insert(Texture::ImageSource(alpha).get());
                        }
                        if (basic.light_map_) {
                            materialImages.insert(Texture::ImageSource(basic.light_map_).get());
                        }
                        if (basic.ao_map_ && basic.ao_map_intensity_ != 0) {
                            materialImages.insert(Texture::ImageSource(basic.ao_map_).get());
                        }
                    } else if (UsesForwardSurface(material) && !material.Shadow()) {
                        usesLighting |= !material.Matcap() && !material.Toon() && !hasCube;
                        auto maps = SurfaceMaps(material, activeCube);
                        if (HasSubstrateMaps(material.Standard())) {
                            /*
                             * Match the encoder's complete SRV tuple so materials with
                             * distinct paired owners cannot under-reserve the frame heap.
                             */
                            const MaterialDataLayout layout{material.Standard()};
                            maps[LitMaterial::paired_slot_] = NativeSubstratePair(layout)[1];
                            substrateImages.insert(&material);
                        }
                        coreImages.insert(CoreImages(maps));
                        if (const auto* coat = ActiveClearcoat(material)) {
                            for (const auto* map : ClearcoatMaps(*coat)) {
                                if (*map) {
                                    materialImages.insert(Texture::ImageSource(*map).get());
                                }
                            }
                        }
                    }
                    if (material.map_ && !material.Shadow()) {
                        const auto& source = Texture::ImageSource(material.map_);
                        materialImages.insert(source.get());
                    }
                    const auto& pointAlpha = draw.PointSettings().alpha_map_;
                    if (pointAlpha) {
                        materialImages.insert(Texture::ImageSource(pointAlpha).get());
                    }
                    if (draw.reflection_) {
                        const auto index = *draw.reflection_;
                        if (index >= frame.targets_.size() || index == scene->target_ ||
                            (draw.reflection_depth_ &&
                             (*draw.reflection_depth_ >= frame.planar_depth_.size() ||
                              !frame.targets_[index].sample_depth_))) {
                            throw std::logic_error(
                                "D3D12 mirror has an invalid capture dependency");
                        }
                        /*
                         * Coplanar receivers and sequential Views share the same
                         * capture allocations and shader-visible descriptors.
                         */
                        if (mirrorImages.insert(index).second) {
                            images += 1 + unsigned(frame.targets_[index].sample_depth_);
                        }
                    }
                    const bool wide = !draw.geometry_->WideLineSegments().empty();
                    if (!wide && draw.geometry_->Topology() != PrimitiveTopology::TRIANGLES &&
                        !draw.geometry_->IsLine() && draw.geometry_->PointVertices().empty() &&
                        draw.geometry_->GaussianInstances().empty()) {
                        throw std::runtime_error(
                            "D3D12 draw requests a primitive path that is not implemented");
                    }
                }
            } else if (const auto* lut = std::get_if<LutPass>(&pass)) {
                ++images;
                lookups.insert(lut->lookup_.get());
            } else if (std::holds_alternative<BokehPass>(pass)) {
                images += 2;
            } else if (std::holds_alternative<DepthPreviewPass>(pass)) {
                ++images;
            } else if (const auto* occlusion = std::get_if<OcclusionPass>(&pass)) {
                /*
                 * Geometry depth has its own native resource. Color, normals and the receiver
                 * mask share descriptors when the planner points them at the same attachment.
                 */
                const auto normals   = occlusion->normals_.value_or(occlusion->depth_);
                const auto selection = occlusion->selection_.value_or(normals);
                if (occlusion->external_depth_) {
                    ++images;
                    materialImages.insert(Texture::ImageSource(occlusion->external_depth_).get());
                    materialImages.insert(Texture::ImageSource(occlusion->external_normals_).get());
                } else {
                    images += 2u + unsigned(normals != occlusion->source_) +
                              unsigned(selection != normals && selection != occlusion->source_);
                }
            } else if (const auto* pixel = std::get_if<RenderPixelatedPass>(&pass)) {
                /* Depth is a distinct image. A disabled normal guide reuses the color binding. */
                images += 2u + unsigned(pixel->normals_ != pixel->source_);
            } else if (const auto* outline = std::get_if<OutlinePass>(&pass)) {
                /*
                 * The mask shader uses two depth views plus the selected coverage;
                 * the color shader uses the frame graph's five ordered bindings.
                 */
                images += outline->stage_ == OutlinePass::Stage::MASK ? 3u : 5u;
                if (outline->pattern_) {
                    --images;
                    materialImages.insert(Texture::ImageSource(outline->pattern_).get());
                }
            } else if (const auto* transition = std::get_if<TransitionPass>(&pass)) {
                /*
                 * Both color layers use frame targets. A geometry mask or authored wipe
                 * introduces one more input while an unmasked blend reuses source.
                 */
                images += 2 + unsigned(transition->coverage_.has_value());
                if (!transition->coverage_ && transition->mask_) {
                    materialImages.insert(Texture::ImageSource(transition->mask_).get());
                }
            } else if (const auto* custom = std::get_if<ShaderPass>(&pass)) {
                /*
                 * Compile before touching retained targets. A bad authored program can then be
                 * replaced and retried without invalidating the View or its history.
                 */
                const auto format =
                    custom->target_ == frame.output_target_ && outputFormat != DXGI_FORMAT_UNKNOWN
                        ? outputFormat
                        : (frame.targets_[custom->target_].hdr_ ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                                                : DXGI_FORMAT_R8G8B8A8_UNORM);
                custom_passes_.push_back(custom_pipelines_.Get(custom->options_->program_, format));
                ++images;
                for (const auto& texture : custom->options_->textures_) {
                    if (texture) {
                        materialImages.insert(Texture::ImageSource(texture).get());
                    }
                }
            } else if (const auto* effect = std::get_if<PostProcessPass>(&pass)) {
                /*
                 * Reject an unavailable shader before opening the command list. Authored
                 * overlay images share the same descriptor accounting as material textures.
                 */
                if (!SupportsImageEffect(effect->effect_.kind_)) {
                    throw std::runtime_error("D3D12 image effect is not implemented");
                }
                ++images;
                if (const auto& texture = effect->EffectTexture()) {
                    materialImages.insert(Texture::ImageSource(texture).get());
                } else if (effect->overlay_) {
                    ++images;
                }
            } else if (std::holds_alternative<HalftoneAtlasPass>(pass)) {
                ++images;
            } else if (const auto* halftone = std::get_if<HalftonePass>(&pass)) {
                images += 1u + unsigned(halftone->atlas_.has_value());
            } else if (std::holds_alternative<SmaaWeightsPass>(pass)) {
                ++images;
                usesSmaaLookup = true;
            } else if (const auto* bloom = std::get_if<UnrealBloomCompositePass>(&pass)) {
                images += UINT(bloom->levels_.size());
            } else if (
                std::holds_alternative<CompositePass>(pass) ||
                std::holds_alternative<OutputPass>(pass)) {
                ++images;
            } else if (const auto* copy = std::get_if<CopyColorPass>(&pass)) {
                /*
                 * Reserve one SRV only for transfers implemented by a texel load.
                 */
                images += unsigned(BlitWithinFrame(frame, *copy));
            } else if (
                !std::holds_alternative<ClearPass>(pass) &&
                !std::holds_alternative<CanvasPass>(pass)) {
                throw std::runtime_error(
                    "D3D12 frame requests a post-processing pass that is not implemented");
            }
        }
        const auto coreDescriptors = coreImages.size() * LitMaterial::descriptor_count_;
        const auto required        = materialImages.size() + lookups.size() + images +
                              unsigned(usesLighting) + coreDescriptors + substrateImages.size() +
                              unsigned(usesSmaaLookup) + unsigned(usesEmptyCube) +
                              captureImages.size();
        if (required > D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1) {
            throw std::length_error("D3D12 frame exceeded the shader-visible descriptor budget");
        }
        return static_cast<UINT>(required);
    } catch (...) {
        custom_passes_.clear();
        custom_pipelines_.Trim();
        throw;
    }
}

namespace {

/**
 * @brief Bind a positive viewport and a scissor intersected with the destination extent.
 * @param list Command list receiving dynamic state.
 * @param viewport Full placement, which may extend outside the attachment.
 * @param clip Visible portion of the placement.
 * @param size Native destination dimensions.
 */
void SetRegion(
    ID3D12GraphicsCommandList* list,
    const PixelRect&           viewport,
    const PixelRect&           clip,
    PixelSize                  size) {
    const D3D12_VIEWPORT native{
        float(viewport.x_),
        float(viewport.y_),
        float(viewport.width_),
        float(viewport.height_),
        0,
        1};
    const D3D12_RECT region{
        std::clamp(clip.x_, 0, size.width_),
        std::clamp(clip.y_, 0, size.height_),
        std::clamp(clip.x_ + clip.width_, 0, size.width_),
        std::clamp(clip.y_ + clip.height_, 0, size.height_)};
    list->RSSetViewports(1, &native);
    list->RSSetScissorRects(1, &region);
}

/**
 * @brief Premultiply a straight-alpha clear in the attachment's color space.
 * @param list Command list recording the target initialization.
 * @param handle Render target descriptor.
 * @param color Straight linear or display color supplied by the compositor.
 */
void Clear(
    ID3D12GraphicsCommandList*  list,
    D3D12_CPU_DESCRIPTOR_HANDLE handle,
    const Color&                color) {
    const float premultiplied[]{
        color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_};
    list->ClearRenderTargetView(handle, premultiplied, 0, nullptr);
}

/**
 * @brief Supply an RGBA root parameter following the column-major transform.
 * @param list Command list with the renderer's root signature.
 * @param rgba Four floats read by b0 at its last 16 bytes.
 */
void SetColor(ID3D12GraphicsCommandList* list, const void* rgba) {
    list->SetGraphicsRoot32BitConstants(0, 4, rgba, 16);
}

/**
 * @brief Build the top-down viewport of a complete attachment.
 * @param size Attachment dimensions.
 * @return Rectangle covering every destination pixel.
 */
PixelRect Full(PixelSize size) {
    return {0, 0, size.width_, size.height_};
}

/**
 * @brief Select the native connectivity for a mesh or ordinary line packet.
 * @param draw Packet selecting ordinary geometry or the derived edge list.
 * @return Topology understood by the input assembler.
 */
D3D_PRIMITIVE_TOPOLOGY MeshTopology(const Draw& draw) noexcept {
    return draw.geometry_->UsesLineStrip()                   ? D3D_PRIMITIVE_TOPOLOGY_LINESTRIP
           : draw.Topology() == PrimitiveTopology::TRIANGLES ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST
                                                             : D3D_PRIMITIVE_TOPOLOGY_LINELIST;
}

}  // namespace

/**
 * @brief Share one native pipeline library and cache descriptor increment sizes.
 * @param device Owner of uploaded resources.
 * @param capacity Configured maximum resident PSOs.
 */
Encoder::Encoder(ID3D12Device* device, std::size_t capacity)
    : pipelines_(device, capacity),
      device_(device),
      descriptor_step_(
          device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)),
      textures_(device),
      custom_pipelines_(device, capacity) {
    /*
     * Tier 1 is sufficient because every pixel uses the same grid. Older devices
     * continue to use their native pattern.
     */
    D3D12_FEATURE_DATA_D3D12_OPTIONS2 sampleOptions{};
    supports_programmable_samples_ =
        SUCCEEDED(device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS2, &sampleOptions, sizeof(sampleOptions))) &&
        sampleOptions.ProgrammableSamplePositionsTier >= D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_1;
#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
    D3D12_FEATURE_DATA_D3D12_OPTIONS16 options{};
    supports_dynamic_depth_bias_ = SUCCEEDED(device->CheckFeatureSupport(
                                       D3D12_FEATURE_D3D12_OPTIONS16, &options, sizeof(options))) &&
                                   options.DynamicDepthBiasSupported;
#endif
}

/**
 * @brief Find or allocate an attachment when the physical format or extent changes.
 * @param descriptor Requested attachment shape and optional View identity.
 * @param index Physical transient slot.
 * @return Allocated target preserving earlier contents for a retained View.
 */
Target& Encoder::ResolveTarget(const FrameTarget& descriptor, unsigned index) {
    auto&      result = descriptor.image_ ? retained_[descriptor.image_] : transient_[index];
    const auto format =
        descriptor.hdr_ ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
    const auto levels = descriptor.transmission_backdrop_ ? Target::MipCount(descriptor.size_) : 1u;
    if (!result || result->size_ != descriptor.size_ || result->format_ != format ||
        result->requested_samples_ != descriptor.samples_ || result->levels_ != levels ||
        (descriptor.sample_depth_ && !result->sample_depth_)) {
        result = std::make_unique<Target>(
            device_,
            descriptor.size_,
            format,
            descriptor.samples_,
            levels,
            descriptor.sample_depth_);
    }
    slot_->references_.emplace_back(result->color_);
    slot_->references_.emplace_back(result->colors_);
    return *result;
}

/**
 * @brief Keep descriptor tables and resources live in the frame slot while recording graph order.
 * @param frame Plan, with dependencies preceding their consumers.
 * @param slot Fence-protected native recording storage.
 * @param images Maximum number of required sampling descriptors.
 * @param resolve Whether the caller consumes the composed output image.
 * @param output Optional externally owned color for the final compositor target.
 * @return Frame output image when requested, otherwise nullptr.
 */
Target*
Encoder::Record(const Frame& frame, FrameSlot& slot, UINT images, bool resolve, Target* output) {
    slot_ = &slot;
#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
    depth_bias_commands_.Reset();
    if (supports_dynamic_depth_bias_) {
        /*
         * A host may provide a device whose runtime lacks the newer command-list interface.
         * The list must expose it as well before a PSO can select the dynamic path.
         */
        static_cast<void>(slot.list_.As(&depth_bias_commands_));
    }
    bound_depth_bias_ = {};
#endif
    bound_topology_          = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
    bound_index_buffer_      = 0;
    resident_shadow_         = nullptr;
    next_image_              = 0;
    ambient_guide_active_    = false;
    diffuse_guide_active_    = false;
    reflection_guide_active_ = false;
    PrepareRectArea(frame);
    image_slots_.clear();
    core_images_.clear();
    raster_blocks_.clear();
    bound_blend_constant_.reset();
    palette_uploads_.Reset();
    morph_uploads_.Reset();
    instances_.BeginFrame();
    material_data_.Collect();
    textures_.Collect();
    std::erase_if(retained_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(geometries_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(wide_line_endpoints_, [](const auto& entry) { return entry.first.expired(); });
    active_targets_.assign(frame.targets_.size(), nullptr);
    transient_.resize(frame.targets_.size());

    /*
     * The graph may end at the compositor or at a standalone scene's display resolve.
     * Bind the imported image at that index without taking ownership in the target pool.
     */
    if (output) {
        active_targets_[frame.output_target_] = output;
    }

    /*
     * Slot-local descriptor heaps only grow when a larger frame actually samples more images.
     */
    auto* list = slot.list_.Get();
    if (slot.image_capacity_ < images) {
        const auto capacity = std::min(
            std::bit_ceil(images), UINT(D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1));
        slot.images_ =
            DescriptorHeap(device_, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, capacity, true);
        slot.image_cpu_      = slot.images_->GetCPUDescriptorHandleForHeapStart();
        slot.image_gpu_      = slot.images_->GetGPUDescriptorHandleForHeapStart();
        slot.image_capacity_ = capacity;
    }
    if (images) {
        ID3D12DescriptorHeap* heaps[]{slot.images_.Get(), textures_.samplers_.Get()};
        list->SetDescriptorHeaps(2, heaps);
    }
    BindStandardRoot();
    const auto get = [&](unsigned index) -> Target& {
        auto*& target = active_targets_[index];
        if (!target) {
            target = &ResolveTarget(frame.targets_[index], index);
        }
        return *target;
    };
    /*
     * An explicit Update can paint Skia targets without any compositor draws.
     * Prepare and lease those same images before handing them to Ganesh.
     */
    for (const auto& pass : frame.skia_) {
        static_cast<void>(get(pass.target_));
    }
    /*
     * Sample only the original single-sample scene depth. Retained views can be
     * consumed across frames without issuing a second raster draw.
     */
    const auto depthInput = [&](unsigned index) {
        auto& attachment = get(index);
        if (!attachment.depth_ || !attachment.sample_depth_ || attachment.samples_ != 1) {
            throw std::logic_error("D3D12 effect requires stored single-sample scene depth");
        }
        slot.references_.emplace_back(attachment.depth_);
        return ImageInput{
            attachment.depth_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, DXGI_FORMAT_R32_FLOAT};
    };
    std::size_t          customIndex = 0;
    ID3D12PipelineState* lastCustom  = nullptr;
    const auto           end         = frame.passes_.end();
    for (auto current = frame.passes_.begin(); current != end; ++current) {
        const auto& entry = *current;
        if (const auto* custom = std::get_if<ShaderPass>(&entry)) {
            /*
             * Only switch layouts at the boundaries of consecutive authored passes.
             * Keep the prepared PSO alive in the recording slot past cache eviction.
             */
            auto* native = custom_passes_[customIndex++];
            if (!lastCustom) {
                list->SetGraphicsRootSignature(custom_pipelines_.Root());
                /*
                 * Authored programs use different register tables at overlapping root indices.
                 */
                bound_descriptor_tables_.fill(0);
            }
            if (native != lastCustom) {
                slot.references_.emplace_back(native);
                list->SetPipelineState(native);
                lastCustom = native;
            }
            DrawCustom(get(custom->source_), get(custom->target_), *custom);
            continue;
        }
        if (lastCustom) {
            BindStandardRoot();
            lastCustom = nullptr;
        }
        if (const auto* clear = std::get_if<ClearPass>(&entry)) {
            auto& target = get(clear->target_);
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            Clear(list, target.colors_->GetCPUDescriptorHandleForHeapStart(), clear->color_);
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_COMMON);
        } else if (const auto* draw = std::get_if<DrawPass>(&entry)) {
            get(draw->target_);
            DrawScene(frame, *draw);
        } else if (const auto* canvas = std::get_if<CanvasPass>(&entry)) {
            get(canvas->target_);
            DrawCanvas(frame, *canvas);
        } else if (const auto* copy = std::get_if<CopyColorPass>(&entry)) {
            auto& source = get(copy->source_);
            auto& target = get(copy->target_);

            /*
             * Copying from the same color subresource or past the destination is
             * invalid. A smaller source can populate one tile of a larger atlas.
             */
            if (source.color_.Get() == target.color_.Get() || source.format_ != target.format_ ||
                copy->destination_x_ < 0 || copy->destination_y_ < 0 ||
                copy->destination_x_ > target.size_.width_ - source.size_.width_ ||
                copy->destination_y_ > target.size_.height_ - source.size_.height_) {
                throw std::logic_error("D3D12 color copy has incompatible attachments or bounds");
            }
            /*
             * Cube cameras reuse the same face attachment six times, then sample the
             * complete atlas immediately. Keep the face read, tile write and prefilter
             * in graphics order. Restrict both viewport and scissor to the current
             * tile so the other five faces survive without a clear or a staging image.
             */
            if (BlitWithinFrame(frame, *copy)) {
                const PixelRect region{
                    copy->destination_x_,
                    copy->destination_y_,
                    source.size_.width_,
                    source.size_.height_};
                DrawImage(source, target, region, region, Program::OUTPUT_COPY, 0, {});
                continue;
            }
            Transition(
                list,
                source.color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_COPY_DEST);
            const auto from = TextureMip(source.color_.Get(), 0);
            const auto to   = TextureMip(target.color_.Get(), 0);
            list->CopyTextureRegion(
                &to, UINT(copy->destination_x_), UINT(copy->destination_y_), 0, &from, nullptr);
            Transition(
                list,
                source.color_.Get(),
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_COMMON);
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_RESOURCE_STATE_COMMON);
        } else if (const auto* composite = std::get_if<CompositePass>(&entry)) {
            auto& target = get(composite->target_);
            auto  last   = current;

            /*
             * Only consecutive layers that write the same attachment can share its
             * render-target state. Leave filtered or nested draws in graph order.
             */
            auto* layer = composite;
            for (;;) {
                static_cast<void>(get(layer->source_));
                const auto next = last + 1;
                layer           = next == end ? nullptr : std::get_if<CompositePass>(&*next);
                if (!layer || layer->target_ != composite->target_) {
                    break;
                }
                last = next;
            }
            DrawComposites(target, {&entry, static_cast<std::size_t>(last - current + 1)});
            current = last;
        } else if (const auto* output = std::get_if<OutputPass>(&entry)) {
            auto&       target = get(output->target_);
            const float controls[]{
                output->transform_.exposure_,
                float(output->transform_.tone_mapping_),
                float(output->transform_.srgb_),
                float(output->decode_srgb_)};
            DrawImage(
                get(output->source_),
                target,
                Full(target.size_),
                Full(target.size_),
                Program::OUTPUT,
                0,
                controls);
        } else if (const auto* lut = std::get_if<LutPass>(&entry)) {
            auto&            target   = get(lut->target_);
            const auto       viewport = Full(target.size_);
            const std::array inputs{
                ImageInput{get(lut->source_).color_.Get()},
                ImageInput{
                           textures_.GetLookup(lut->lookup_, slot),
                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE}
            };
            DrawFullscreen(target, viewport, viewport, Program::LUT, 0, lut->Controls(), inputs);
        } else if (const auto* bokeh = std::get_if<BokehPass>(&entry)) {
            auto&            source   = get(bokeh->source_);
            auto&            target   = get(bokeh->target_);
            const auto       viewport = Full(target.size_);
            const std::array inputs{ImageInput{source.color_.Get()}, depthInput(bokeh->depth_)};
            DrawFullscreen(
                target,
                viewport,
                viewport,
                Program::BOKEH,
                0,
                bokeh->Controls(source.size_),
                inputs);
        } else if (const auto* depth = std::get_if<DepthPreviewPass>(&entry)) {
            /*
             * Preview writes the color plane and reads depth of the same attachment,
             * which are distinct native resources.
             */
            auto&       target   = get(depth->target_);
            const auto  viewport = Full(target.size_);
            const float controls[]{
                depth->orthographic_ ? -1.0f : depth->near_plane_, depth->far_plane_};
            const std::array inputs{depthInput(depth->target_)};
            DrawFullscreen(target, viewport, viewport, Program::DEPTH_PREVIEW, 0, controls, inputs);
        } else if (const auto* occlusion = std::get_if<OcclusionPass>(&entry)) {
            auto&      target    = get(occlusion->target_);
            const auto viewport  = Full(target.size_);
            const auto normals   = occlusion->normals_.value_or(occlusion->depth_);
            const auto selection = occlusion->selection_.value_or(normals);
            /*
             * Reuse the planner's stored geometry and reflection targets. Depth and color
             * can belong to the same target but require separate transition states.
             */
            const bool external = bool(occlusion->external_depth_);
            const auto depthMap =
                external
                    ? ImageInput{textures_.Get(occlusion->external_depth_, slot), kMaterialImageState}
                    : depthInput(occlusion->depth_);
            const auto normalMap =
                external
                    ? ImageInput{textures_.Get(occlusion->external_normals_, slot), kMaterialImageState}
                    : ImageInput{get(normals).color_.Get()};
            const std::array inputs{
                ImageInput{get(occlusion->source_).color_.Get()},
                depthMap,
                normalMap,
                external ? normalMap : ImageInput{get(selection).color_.Get()}};
            /*
             * The attachment already exposes its physical extent on the CPU. Provide it
             * in the padded uniform block to avoid querying it at every fragment.
             */
            constexpr auto kProjectionWords = std::tuple_size_v<decltype(occlusion->controls_)>;
            const auto     size             = get(occlusion->depth_).size_;
            std::array<float, kProjectionWords + 4> controls{};
            std::ranges::copy(occlusion->controls_, controls.begin());
            controls[kProjectionWords]     = static_cast<float>(size.width_);
            controls[kProjectionWords + 1] = static_cast<float>(size.height_);
            DrawFullscreen(target, viewport, viewport, Program::OCCLUSION, 0, controls, inputs);
        } else if (const auto* pixel = std::get_if<RenderPixelatedPass>(&entry)) {
            auto&            target   = get(pixel->target_);
            const auto       viewport = Full(target.size_);
            const std::array inputs{
                ImageInput{get(pixel->source_).color_.Get()},
                depthInput(pixel->source_),
                ImageInput{get(pixel->normals_).color_.Get()}};
            DrawFullscreen(
                target, viewport, viewport, Program::RENDER_PIXELATED, 0, pixel->controls_, inputs);
        } else if (const auto* outline = std::get_if<OutlinePass>(&entry)) {
            auto&      target   = get(outline->target_);
            const auto viewport = Full(target.size_);
            if (outline->stage_ == OutlinePass::Stage::MASK) {
                const std::array inputs{
                    depthInput(outline->inputs_[0]),
                    depthInput(outline->inputs_[1]),
                    ImageInput{get(outline->inputs_[2]).color_.Get()}};
                DrawFullscreen(
                    target,
                    viewport,
                    viewport,
                    Program::OUTLINE_MASK,
                    0,
                    outline->controls_,
                    inputs);
            } else {
                /*
                 * The pass planner orders filtering and composition. Sobel blends
                 * directly over the retained contour layer shared by style groups.
                 */
                std::array<ImageInput, std::tuple_size_v<decltype(OutlinePass::inputs_)>> inputs{};
                for (std::size_t binding = 0; binding < inputs.size(); ++binding) {
                    inputs[binding] = {get(outline->inputs_[binding]).color_.Get()};
                }
                if (outline->pattern_) {
                    inputs.back() = {textures_.Get(outline->pattern_, slot), kMaterialImageState};
                }
                const auto blend = unsigned(outline->stage_ == OutlinePass::Stage::SOBEL);
                DrawFullscreen(
                    target,
                    viewport,
                    viewport,
                    Program::OUTLINE,
                    blend,
                    outline->controls_,
                    inputs,
                    nullptr,
                    outline->pattern_ ? outline->pattern_->Sampling() : TextureSampling{});
            }
        } else if (const auto* transition = std::get_if<TransitionPass>(&entry)) {
            auto&      source   = get(transition->source_);
            auto&      target   = get(transition->target_);
            const auto viewport = Full(target.size_);
            /*
             * Prefer geometry coverage from the frame over a wipe texture. Bind
             * the original image when neither path samples a separate mask.
             */
            const auto       texture = transition->coverage_ ? nullptr : transition->mask_;
            const std::array inputs{
                &get(transition->to_),
                transition->coverage_ ? &get(*transition->coverage_)
                : texture             ? nullptr
                                      : &source};
            DrawImage(
                source,
                target,
                viewport,
                viewport,
                Program::TRANSITION,
                0,
                transition->controls_,
                nullptr,
                inputs,
                texture);
        } else if (const auto* atlas = std::get_if<HalftoneAtlasPass>(&entry)) {
            auto&      source   = get(atlas->source_);
            auto&      target   = get(atlas->target_);
            const auto viewport = Full(target.size_);
            /*
             * Pack mark sizes at the planner's reduced extent, sharing each measurement
             * among later pixels instead of running the full source kernel at each pixel.
             */
            DrawImage(
                source, target, viewport, viewport, Program::HALFTONE_ATLAS, 0, atlas->controls_);
        } else if (const auto* halftone = std::get_if<HalftonePass>(&entry)) {
            auto&      source   = get(halftone->source_);
            auto&      target   = get(halftone->target_);
            const auto viewport = Full(target.size_);
            /*
             * A scattered or very small screen samples the source directly. Its shader
             * still declares the atlas slot, so bind the original image as a fallback.
             */
            const std::array atlas{halftone->atlas_ ? &get(*halftone->atlas_) : &source};
            DrawImage(
                source,
                target,
                viewport,
                viewport,
                Program::HALFTONE_RESOLVE,
                0,
                halftone->controls_,
                nullptr,
                atlas);
        } else if (const auto* weights = std::get_if<SmaaWeightsPass>(&entry)) {
            auto&       source   = get(weights->source_);
            auto&       target   = get(weights->target_);
            const auto  viewport = Full(target.size_);
            const float texel[]{1.0f / source.size_.width_, 1.0f / source.size_.height_};
            /*
             * Reuse one immutable atlas across both View and final-frame stacks.
             * Only the edge texture and the directional weights are scratch attachments.
             */
            const std::array<Target*, 1> lookup{nullptr};
            DrawImage(
                source,
                target,
                viewport,
                viewport,
                Program::SMAA_WEIGHTS,
                0,
                texel,
                nullptr,
                lookup,
                SmaaLookupTexture());
        } else if (const auto* effect = std::get_if<PostProcessPass>(&entry)) {
            auto&      source   = get(effect->source_);
            auto&      target   = get(effect->target_);
            const auto viewport = Full(target.size_);
            const auto kind     = effect->effect_.kind_;
            if (kind == PostEffect::FXAA || kind == PostEffect::SMAA_EDGES) {
                /*
                 * Both stages need only the source and its physical texel size.
                 */
                const float texel[]{1.0f / source.size_.width_, 1.0f / source.size_.height_};
                const auto program = kind == PostEffect::FXAA ? Program::FXAA : Program::SMAA_EDGES;
                DrawImage(source, target, viewport, viewport, program, 0, texel);
            } else if (kind == PostEffect::SMAA) {
                /*
                 * Read the unfiltered source alongside its completed directional weights.
                 */
                const float      texel[]{1.0f / source.size_.width_, 1.0f / source.size_.height_};
                const std::array inputs{&get(effect->overlay_.value())};
                DrawImage(
                    source,
                    target,
                    viewport,
                    viewport,
                    Program::SMAA_BLEND,
                    0,
                    texel,
                    nullptr,
                    inputs);
            } else {
                const auto  controls = ColorEffectControls(*effect, source.size_);
                const auto& texture  = effect->EffectTexture();
                /*
                 * A saved image or previous frame stays on the GPU. The pass can
                 * instead supply an immutable image with its own sampler.
                 */
                const std::array<Target*, 1> overlay{
                    texture            ? nullptr
                    : effect->overlay_ ? &get(*effect->overlay_)
                                       : &source};
                DrawImage(
                    source,
                    target,
                    viewport,
                    viewport,
                    Program::COLOR_EFFECT,
                    0,
                    controls,
                    nullptr,
                    overlay,
                    texture);
            }
        } else if (const auto* bloom = std::get_if<UnrealBloomCompositePass>(&entry)) {
            /*
             * The planner keeps all blurred levels live until the weighted resolve.
             * Bind those frame targets directly and reuse its designated halo attachment.
             */
            std::array<Target*, UnrealBloomOptions::level_count_ - 1> levels{};
            for (std::size_t index = 0; index < levels.size(); ++index) {
                levels[index] = &get(bloom->levels_[index + 1]);
            }
            auto&      source   = get(bloom->levels_.front());
            auto&      target   = get(bloom->target_);
            const auto viewport = Full(target.size_);
            DrawImage(
                source,
                target,
                viewport,
                viewport,
                Program::UNREAL_BLOOM_COMPOSITE,
                0,
                bloom->gains_,
                nullptr,
                levels);
        }
    }
    custom_passes_.clear();
    custom_pipelines_.Trim();
    pipelines_.Trim();
    return resolve ? &get(frame.output_target_) : nullptr;
}

/**
 * @brief Transfer premultiplied display values through a typed RTV without another color
 * conversion.
 * @param source Completed graph output whose native color is readable in the current slot.
 * @param destination Host attachment or copy-compatible staging color, in COMMON state.
 */
void Encoder::TransferOutput(Target& source, Target& destination) {
    /*
     * The last graph pass may have installed the root layout of an authored shader.
     * Read the resolved texels by integer coordinate through the built-in layout.
     */
    BindStandardRoot();
    const auto extent = Full(destination.size_);
    DrawImage(source, destination, extent, extent, Program::OUTPUT_COPY, 0, {});
}

#if defined(NXR_RENDER_HAS_D3D12_SKIA)
/**
 * @brief Submit Skia draws for the prepared attachments before scheduling their consumers.
 * @param frame Frame whose compositor commands have already been recorded.
 * @param context Ganesh context using this renderer's direct queue.
 */
void Encoder::PaintSkiaLayers(const Frame& frame, SkiaContext& context) {
    context.Paint(frame.skia_, active_targets_);
}
#endif

/**
 * @brief Discard cache entries whose transfer list may never reach the native queue.
 */
void Encoder::Cancel() noexcept {
    geometries_.clear();
    wide_line_endpoints_.clear();
    rect_area_texture_.Reset();
    world_light_uploads_.Reset();
    textures_.Collect(true);
    shadow_atlas_.cache_.Invalidate();
    custom_passes_.clear();
    custom_pipelines_.Trim();
    pipelines_.Trim();
}

/**
 * @brief Restore scene root data after an authored pass changes the current layout.
 */
void Encoder::BindStandardRoot() {
    auto* list = slot_->list_.Get();
    list->SetGraphicsRootSignature(pipelines_.root_.Get());

    /*
     * The next draw may write only part of b0. A layout switch also invalidates
     * any previously bound material block and native PSO assumption.
     */
    constexpr std::array<UINT, kDrawRootWords> zero{};
    list->SetGraphicsRoot32BitConstants(0, UINT(zero.size()), zero.data(), 0);
    bound_descriptor_tables_.fill(0);
    bound_raster_block_ = 0;
    bound_pipeline_.reset();
}

/**
 * @brief Reuse the current native PSO through all compatible packets.
 * @param key Material-independent shader and raster choices.
 * @param bias Camera polygon offset, absent for utility or shadow passes.
 */
void Encoder::BindPipeline(const PipelineKey& key, std::optional<RasterDepthBias> bias) {
    auto       canonical = key.Canonical();
    const bool screenMesh =
        (ambient_guide_active_ || diffuse_guide_active_ || reflection_guide_active_) &&
        canonical.IsMesh() && !canonical.IsShadow();
    canonical.ambient_guide_    = ambient_guide_active_ && screenMesh;
    canonical.diffuse_guide_    = diffuse_guide_active_ && screenMesh;
    canonical.reflection_guide_ = reflection_guide_active_ && screenMesh;
    if (bias && canonical.depth_test_ &&
        canonical.topology_ == D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE) {
#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
        canonical.dynamic_depth_bias_ = depth_bias_commands_ != nullptr;
#endif
        if (!canonical.dynamic_depth_bias_ && bias->Enabled()) {
            /*
             * The original PSO descriptor accepts only signed integer constant units.
             * Clamp before conversion, and give both spellings of zero the same LRU key.
             */
            constexpr auto kMin   = static_cast<double>(std::numeric_limits<INT>::min());
            constexpr auto kMax   = static_cast<double>(std::numeric_limits<INT>::max());
            canonical.depth_bias_ = static_cast<INT>(std::clamp(double(bias->units_), kMin, kMax));
            canonical.slope_depth_bias_ = bias->factor_ == 0.0f ? 0.0f : bias->factor_;
        }
    }

    const auto id = canonical.Id();
    if (bound_pipeline_ != id) {
        auto* pipeline = pipelines_.Get(canonical);
        slot_->references_.emplace_back(pipeline);
        slot_->list_->SetPipelineState(pipeline);
        bound_pipeline_ = id;
#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
        bound_depth_bias_ = {};
#endif
    }
#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
    if (canonical.dynamic_depth_bias_ && bound_depth_bias_ != *bias) {
        /*
         * Binding a PSO restores its initial zero bias. Consecutive draws using that
         * same PSO only set the native command-list state when the requested bias changes.
         */
        depth_bias_commands_->RSSetDepthBias(bias->units_, 0.0f, bias->factor_);
        bound_depth_bias_ = *bias;
    }
#endif
}

/**
 * @brief Resolve built-in or authored material blending with a reusable dynamic constant.
 * @param material Material already selected by the compositor for this packet.
 * @param format Color format on which the draw writes.
 * @return Immutable factors plus the optional per-draw source term.
 */
BlendBinding Encoder::BindMaterialBlend(const MeshMaterial& material, DXGI_FORMAT format) {
    const auto mode = material.RasterBlendMode();
    if (mode != MaterialBlendMode::CUSTOM || !material.color_write_) {
        return {.key_ = BlendKey(mode)};
    }
    auto result = ResolveCustomBlend(material.custom_blend_, format);
    if (result.constant_ && bound_blend_constant_ != result.constant_) {
        /*
         * Set the constant independently of the PSO. Draws sharing identical equations can
         * change the constant without recompilation or redundant state bindings.
         */
        slot_->list_->OMSetBlendFactor(result.constant_->data());
        bound_blend_constant_ = result.constant_;
    }
    return result;
}

/**
 * @brief Avoid redundant input-assembler state changes across draws of the same topology.
 * @param topology Primitive assembly for the next draw.
 */
void Encoder::BindTopology(D3D_PRIMITIVE_TOPOLOGY topology) {
    if (bound_topology_ != topology) {
        slot_->list_->IASetPrimitiveTopology(topology);
        bound_topology_ = topology;
    }
}

/**
 * @brief Store vertices and indices in one GPU buffer retained by the live geometry snapshot.
 * @param geometry Packet's immutable topology and vertex data.
 * @return Native buffer owned by the cache and the active slot.
 */
MeshBuffer& Encoder::UploadGeometry(const std::shared_ptr<const Geometry>& geometry) {
    auto [entry, added] = geometries_.try_emplace(geometry);
    auto& gpu           = entry->second;
    if (added) {
        const auto vertices = VertexBytes(*geometry);
        const auto indices  = std::as_bytes(geometry->Indices());
        const auto colors   = std::as_bytes(geometry->Colors());
        /*
         * An IA index view cannot describe more than UINT_MAX bytes.
         */
        if (indices.size() > UINT_MAX) {
            throw std::length_error("D3D12 mesh exceeds the index buffer view limit");
        }
        const bool points = !geometry->PointVertices().empty();
        const bool packed = points || !geometry->GaussianInstances().empty() ||
                            !geometry->WideLineSegments().empty();
        const auto colorBytes  = packed ? 0u : std::max(colors.size(), sizeof(Color));
        const auto skin        = std::as_bytes(geometry->SkinVertices());
        const auto morphTexels = MorphTexelCount(*geometry);
        if (skin.size() > UINT_MAX || morphTexels > UINT_MAX / sizeof(glm::vec4)) {
            throw std::length_error("D3D12 deformation stream exceeds native byte addressing");
        }
        const auto uvs =
            points ? std::as_bytes(geometry->PointUvs()) : std::as_bytes(geometry->SecondaryUvs());
        /*
         * Point UVs use a raw root SRV. Align its start independently of the
         * compact 28-byte point records. Mesh UVs use ordinary vertex assembly.
         */
        const auto uvStart = vertices.size() + indices.size() + colorBytes;
        gpu.uv_offset_     = points ? (uvStart + 15) & ~UINT64{15} : uvStart;
        const auto uvBytes =
            std::max(uvs.size(), points ? sizeof(Vec2) : sizeof(Geometry::SecondaryUv));
        gpu.skin_offset_  = (gpu.uv_offset_ + uvBytes + 15) & ~UINT64{15};
        gpu.morph_offset_ = gpu.skin_offset_ + skin.size();
        const auto desc   = BufferDescription(gpu.morph_offset_ + morphTexels * sizeof(glm::vec4));
        const auto upload = slot_->Upload(device_, desc.Width, 16);
        std::memcpy(upload.data_, vertices.data(), vertices.size());
        if (!indices.empty()) {
            std::memcpy(upload.data_ + vertices.size(), indices.data(), indices.size());
        }
        /*
         * Mesh input assembly needs one valid dummy element when the mesh is uncolored.
         * Expanded graphics primitives store their needed attributes in the packed primary stream.
         */
        if (!packed) {
            auto* colorStart = upload.data_ + vertices.size() + indices.size();
            if (colors.empty()) {
                constexpr Color kWhite{1, 1, 1, 1};
                std::memcpy(colorStart, &kWhite, sizeof(kWhite));
            } else {
                std::memcpy(colorStart, colors.data(), colors.size());
            }
        }
        if (uvs.empty()) {
            std::memset(upload.data_ + gpu.uv_offset_, 0, uvBytes);
        } else {
            std::memcpy(upload.data_ + gpu.uv_offset_, uvs.data(), uvs.size());
        }
        if (!skin.empty()) {
            std::memcpy(upload.data_ + gpu.skin_offset_, skin.data(), skin.size());
        }
        if (morphTexels) {
            PackMorphDeltas(
                *geometry,
                {reinterpret_cast<glm::vec4*>(upload.data_ + gpu.morph_offset_), morphTexels});
        }
        gpu.resource_ =
            Allocate(device_, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
        auto* const list = slot_->AssetUploads(device_);
        list->CopyBufferRegion(
            gpu.resource_.Get(), 0, upload.resource_, upload.offset_, desc.Width);
        Transition(
            list,
            gpu.resource_.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER |
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if (!indices.empty()) {
            /*
             * Cache the native view when uploading. Indexed instances and other
             * repeated draws need no GPU address query on the submission path.
             */
            gpu.index_view_ = {
                gpu.resource_->GetGPUVirtualAddress() + vertices.size(),
                static_cast<UINT>(indices.size()),
                DXGI_FORMAT_R32_UINT};
        }
    }
    slot_->references_.emplace_back(gpu.resource_);
    return gpu;
}

/**
 * @brief Bind a full geometry snapshot for beauty or depth-only rasterization.
 * @param snapshot Geometry whose content stays live through encoding.
 * @return Loaded native allocation.
 */
MeshBuffer& Encoder::BindGeometry(const std::shared_ptr<const Geometry>& snapshot) {
    const auto& geometry = *snapshot;
    auto&       native   = UploadGeometry(snapshot);
    auto*       list     = slot_->list_.Get();
    const auto  address  = native.resource_->GetGPUVirtualAddress();
    const auto  bytes    = geometry.Vertices().size_bytes();
    if (bytes > UINT_MAX) {
        throw std::length_error("D3D12 mesh exceeds input assembler buffer limits");
    }
    const auto colors           = geometry.Colors().size_bytes();
    const auto secondaryUvBytes = geometry.SecondaryUvs().size_bytes();
    if (colors > UINT_MAX || secondaryUvBytes > UINT_MAX) {
        throw std::length_error("D3D12 vertex colors exceed the vertex view limit");
    }
    const D3D12_VERTEX_BUFFER_VIEW vertex[]{
        {address, UINT(bytes), sizeof(Vertex)},
        {address + bytes + geometry.Indices().size_bytes(),
         UINT(std::max(colors, sizeof(Color))),
         sizeof(Color)},
        {address + native.uv_offset_,
         UINT(std::max(secondaryUvBytes, sizeof(Geometry::SecondaryUv))),
         sizeof(Geometry::SecondaryUv)}
    };

    list->IASetVertexBuffers(0, 3, vertex);
    return native;
}

/**
 * @brief Upload the original triangle edges on first use by a wireframe material.
 * @param geometry Immutable triangle mesh from the draw packet.
 * @param mesh Cache entry that shares the existing vertex and pose streams.
 */
void Encoder::UploadWireframe(const Geometry& geometry, MeshBuffer& mesh) {
    /*
     * Each input index expands to two edge indices. Validate the resulting IA view
     * before allocating the CPU expansion or the native buffer.
     */
    if (geometry.DrawElementCount() > UINT_MAX / (2 * sizeof(std::uint32_t))) {
        throw std::length_error("D3D12 wireframe index view exceeds native byte addressing");
    }
    const auto edges = MakeWireframeIndices(geometry);
    mesh.edges_      = Allocate(
        device_,
        BufferDescription(edges.size() * sizeof(std::uint32_t)),
        D3D12_HEAP_TYPE_DEFAULT,
        D3D12_RESOURCE_STATE_COPY_DEST);
    mesh.edge_view_ = UploadIndices(edges, mesh.edges_.Get());
}

/**
 * @brief Build and keep a position-equivalent index stream for the complete opaque shadow batch.
 * @param draw First packet from a position-only shadow instance run.
 * @param mesh Immutable GPU geometry and its lazily populated alternate buffers.
 * @return True when the batch may submit the alternate index view.
 */
bool Encoder::PrepareShadowIndices(const Draw& draw, MeshBuffer& mesh) {
    /*
     * The shared ordering is valid only over the whole source stream, even when
     * this snapshot already has an optimized buffer for a previous draw.
     */
    if (!CanUseShadowIndices(draw)) {
        return false;
    }
    if (mesh.shadow_indices_checked_) {
        return mesh.shadow_view_.SizeInBytes != 0;
    }
    mesh.shadow_indices_checked_ = true;

    /*
     * The shared builder preserves winding and all positional Morph deltas. It
     * declines geometry that would gain too little from an extra GPU allocation.
     */
    const auto indices = MakeShadowIndices(*draw.geometry_);
    if (indices.empty()) {
        return false;
    }

    /*
     * The replacement is the same size as the already validated source index view.
     * If native memory is exhausted, the original draw remains valid.
     */
    ComPtr<ID3D12Resource> resource;
    const auto             result = TryAllocate(
        device_,
        BufferDescription(mesh.index_view_.SizeInBytes),
        D3D12_HEAP_TYPE_DEFAULT,
        D3D12_RESOURCE_STATE_COPY_DEST,
        resource);
    if (result == E_OUTOFMEMORY) {
        return false;
    }
    Check(result, "allocate shadow index buffer");
    mesh.shadow_view_    = UploadIndices(indices, resource.Get());
    mesh.shadow_indices_ = std::move(resource);
    return true;
}

/**
 * @brief Stage immutable indices and make them available to subsequent indexed draws.
 * @param indices Nonempty index list within the native view's byte limit.
 * @param destination Device-local buffer waiting for the staging copy.
 * @return View of the completed copy in the active command list.
 */
D3D12_INDEX_BUFFER_VIEW Encoder::UploadIndices(
    std::span<const std::uint32_t> indices,
    ID3D12Resource*                destination) {
    const auto bytes  = static_cast<UINT>(indices.size_bytes());
    const auto upload = slot_->Upload(device_, bytes, alignof(std::uint32_t));
    std::memcpy(upload.data_, indices.data(), bytes);
    auto* const list = slot_->AssetUploads(device_);
    list->CopyBufferRegion(destination, 0, upload.resource_, upload.offset_, bytes);
    Transition(
        list, destination, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    return {destination->GetGPUVirtualAddress(), bytes, DXGI_FORMAT_R32_UINT};
}

/**
 * @brief Retain and bind the selected index stream across compatible draws.
 * @param indices Native view into the original or alternate index allocation.
 * @param range Effective interval expressed in indices.
 * @param instances Number of placements consumed by the vertex shader.
 * @param owner Alternate allocation to lease, or null for data the slot already retains.
 */
void Encoder::DrawIndexedRange(
    const D3D12_INDEX_BUFFER_VIEW& indices,
    DrawRange                      range,
    UINT                           instances,
    ID3D12Resource*                owner) {
    auto* const list = slot_->list_.Get();

    /*
     * Position, pose and index bindings are independent. Switching streams can
     * retain the same vertices and only update input assembly.
     */
    if (bound_index_buffer_ != indices.BufferLocation) {
        if (owner) {
            /*
             * The application may release the mesh while its commands are still in flight.
             */
            slot_->references_.emplace_back(owner);
        }
        list->IASetIndexBuffer(&indices);
        bound_index_buffer_ = indices.BufferLocation;
    }
    list->DrawIndexedInstanced(UINT(range.count_), instances, UINT(range.first_), 0, 0);
}

/**
 * @brief Submit native mesh or edge indices and close a sliced loop when needed.
 * @param draw Current packet with its original geometry and range.
 * @param mesh Bound snapshot with the original and optional edge streams.
 * @param range Native vertex or index interval.
 * @param instances Native placements bound to the same mesh and range.
 */
void Encoder::DrawGeometryRange(
    const Draw& draw,
    MeshBuffer& mesh,
    DrawRange   range,
    UINT        instances) {
    auto*       list      = slot_->list_.Get();
    const auto& geometry  = *draw.geometry_;
    const bool  wireframe = draw.Wireframe();
    if (!wireframe && mesh.index_view_.SizeInBytes == 0) {
        list->DrawInstanced(UINT(range.count_), instances, UINT(range.first_), 0);
    } else {
        /*
         * Solid and wireframe materials can alternate without rebinding vertices or poses.
         */
        if (wireframe && !mesh.edges_) {
            UploadWireframe(geometry, mesh);
        }
        DrawIndexedRange(
            wireframe ? mesh.edge_view_ : mesh.index_view_,
            range,
            instances,
            wireframe ? mesh.edges_.Get() : nullptr);
    }

    /*
     * A full loop has a closing element in the cached stream. A sliced loop needs
     * just two new indices, which retain the original IDs used by the Morph shader.
     */
    if (const auto closure = draw.LoopClosure()) {
        const auto upload = slot_->Upload(device_, sizeof(*closure), alignof(std::uint32_t));
        std::memcpy(upload.data_, closure->data(), sizeof(*closure));
        const D3D12_INDEX_BUFFER_VIEW edge{
            upload.Address(), sizeof(*closure), DXGI_FORMAT_R32_UINT};
        list->IASetIndexBuffer(&edge);
        list->DrawIndexedInstanced(2, instances, 0, 0, 0);

        /*
         * Restore the ordinary index stream on demand. A nonindexed draw needs no change.
         */
        bound_index_buffer_ = edge.BufferLocation;
    }
}

/**
 * @brief Expand visible points on the GPU and keep the point attributes reusable across frames.
 * @param frame Per-View lighting, clipping and draw storage.
 * @param pass Current scene pass, including physical scale and clip displacement.
 * @param draw Point geometry, material and optional active Morph.
 * @param target Color and depth extent for the expanded sprite.
 * @param reflectRaster Whether the final MSAA resolve reverses the attachment rows.
 */
void Encoder::DrawPoints(
    const Frame&    frame,
    const DrawPass& pass,
    const Draw&     draw,
    const Target&   target,
    bool            reflectRaster) {
    const auto& geometry = *draw.geometry_;
    if (geometry.PointVertices().size_bytes() > UINT_MAX ||
        geometry.PointUvs().size_bytes() > UINT_MAX) {
        throw std::length_error("D3D12 point streams exceed native byte addressing");
    }
    const auto& mesh     = UploadGeometry(draw.geometry_);
    const auto  address  = mesh.resource_->GetGPUVirtualAddress();
    const auto& light    = frame.lighting_[pass.lighting_];
    const auto& material = draw.Material();
    const auto& alphaMap = draw.PointSettings().alpha_map_;
    const auto& map      = material.map_;
    const auto  blend    = BindMaterialBlend(material, target.format_);
    const bool  morphed  = !draw.Morph().empty();
    const bool  mapped   = map || alphaMap;
    const float diameter = NativePointDiameter(
        draw, pass, target.size_, target.samples_ > 1, light.eye_direction_.w > 0, {});
    const bool native     = diameter > 0;
    auto*      list       = slot_->list_.Get();
    auto       parameters = MakePointUniforms(draw, pass, target.size_, light, diameter);
    if (reflectRaster) {
        /*
         * Carry orientation in the reciprocal height. The vertex shader can use
         * its sign without an extra constant or changing the shared clip center.
         */
        parameters.raster_.y = -parameters.raster_.y;
    }
    const auto data = slot_->Upload(device_, sizeof(parameters), 256);
    std::memcpy(data.data_, &parameters, sizeof(parameters));
    list->SetGraphicsRootConstantBufferView(4, data.Address());
    BindRasterMaterial(
        frame,
        PackTextureUv({}, false),
        draw.raster_material_,
        blend.source_scale_ ? &*blend.source_scale_ : nullptr);

    /*
     * The vertex shader reuses the native Morph table and reads packed positions
     * and optional point UVs from the slots available when no mesh skin is bound.
     */
    if (morphed) {
        BindPose(draw, mesh);
    }
    list->SetGraphicsRootShaderResourceView(6, address);
    list->SetGraphicsRootShaderResourceView(7, address + mesh.uv_offset_);
    if (mapped) {
        /*
         * Both tables must be valid even when only one map is sampled. Reuse the
         * available image for the unused table and select each map's own sampler.
         */
        const auto color = textures_.Get(map ? map : alphaMap, *slot_);
        const auto alpha = textures_.Get(alphaMap ? alphaMap : map, *slot_);
        BindImage(color);
        BindImage(alpha, kClearcoatImageRoot);
        BindDescriptorTable(2, textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
        BindDescriptorTable(
            kClearcoatSamplerRoot,
            textures_.Sampler(alphaMap ? alphaMap->Sampling() : TextureSampling{}));
    }
    BindTopology(native ? D3D_PRIMITIVE_TOPOLOGY_POINTLIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    BindPipeline(
        {.program_     = mapped ? Program::POINT_MAPPED : Program::POINT,
         .format_      = target.format_,
         .samples_     = target.samples_,
         .blend_       = blend.key_,
         .compare_     = material.depth_func_,
         .depth_test_  = material.depth_test_,
         .depth_write_ = draw.DepthWrite(),
         .color_write_ = material.color_write_,
         .deformed_    = morphed,
         .topology_ =
             native ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
         .alpha_coverage_     = draw.AlphaToCoverage(),
         .scale_blend_source_ = bool(blend.source_scale_)});

    /*
     * Each compact run preserves authored order while skipping culled intervals.
     * Use the original source index for point attributes and their Morph deltas.
     */
    draw.ForEachVisibleInstanceRange([&](UINT first, UINT count) {
        const UINT controls[]{
            first, UINT(draw.Morph().size()), unsigned(bool(map)), unsigned(bool(alphaMap))};
        list->SetGraphicsRoot32BitConstants(0, UINT(std::size(controls)), controls, kCoverageWord);
        list->DrawInstanced(native ? count : 4u, native ? 1u : count, 0, 0);
    });
}

/**
 * @brief Blend the shared camera projection in one instanced draw with opaque depth testing.
 * @param pass Active camera sample displacement.
 * @param draw Immutable camera-sorted geometry and node opacity.
 * @param target Physical destination that determines the pipeline format.
 */
void Encoder::DrawGaussians(const DrawPass& pass, const Draw& draw, const Target& target) {
    const auto splats = draw.geometry_->GaussianInstances();
    if (splats.size_bytes() > UINT_MAX) {
        throw std::length_error("D3D12 Gaussian stream exceeds native byte addressing");
    }
    const auto& storage  = UploadGeometry(draw.geometry_);
    const auto& material = draw.Material();
    auto*       list     = slot_->list_.Get();
    const float controls[]{pass.clip_shift_.x, pass.clip_shift_.y, material.Opacity(), 0};
    SetColor(list, controls);
    list->SetGraphicsRootShaderResourceView(6, storage.resource_->GetGPUVirtualAddress());
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    BindPipeline(
        {.program_     = Program::GAUSSIAN,
         .format_      = target.format_,
         .samples_     = target.samples_,
         .blend_       = BlendKey(MaterialBlendMode::NORMAL),
         .compare_     = material.depth_func_,
         .depth_test_  = material.depth_test_,
         .depth_write_ = draw.DepthWrite(),
         .color_write_ = material.color_write_});
    list->DrawInstanced(4, UINT(splats.size()), 0, 0);
}

/**
 * @brief Bind a mesh's pose using palette and influence uploads shared across this submission.
 * @param draw Packet with immutable joint and Morph values.
 * @param mesh GPU-local original geometry streams.
 */
void Encoder::BindPose(const Draw& draw, const MeshBuffer& mesh) {
    const auto palette = draw.Palette();
    const auto morph   = draw.Morph();
    auto*      list    = slot_->list_.Get();
    const auto address = mesh.resource_->GetGPUVirtualAddress();
    /*
     * A Morph override can keep the base pose's joint palette. Key each complete
     * array independently and keep valid dummy SRVs for the unused vertex inputs.
     */
    const auto joints =
        palette.empty() ? address : palette_uploads_.Stage(device_, *slot_, std::as_bytes(palette));
    const auto weights =
        morph.empty() ? address : morph_uploads_.Stage(device_, *slot_, std::as_bytes(morph));
    list->SetGraphicsRootShaderResourceView(6, address + (palette.empty() ? 0 : mesh.skin_offset_));
    list->SetGraphicsRootShaderResourceView(7, joints);
    list->SetGraphicsRootShaderResourceView(8, weights);
    list->SetGraphicsRootShaderResourceView(9, address + (morph.empty() ? 0 : mesh.morph_offset_));
}

/**
 * @brief Reuse an exact coordinate, coverage and clipping block across draws.
 * @param frame Submission that owns the coverage policy and projected local planes.
 * @param coordinates Two float4 rows matching the vertex and fragment constant buffer.
 * @param raster Local clipping record used below the coordinate rows, or zero.
 * @param blendScale Optional RGB multiplier required by the source blend shader.
 * @param worldEmitter Whether a world-space GI record already represents this draw's emission.
 */
void Encoder::BindRasterMaterial(
    const Frame&                frame,
    const TextureUv&            coordinates,
    unsigned                    raster,
    const std::array<float, 4>* blendScale,
    bool                        worldEmitter) {
    /*
     * Compare bits so a user-authored nonfinite UV cannot invalidate the cache ordering.
     */
    std::array<std::uint32_t, 14> key{};
    static_assert(sizeof(TextureUv) == 8 * sizeof(std::uint32_t));
    std::memcpy(key.data(), coordinates.data(), sizeof(coordinates));
    key[8] = raster;
    key[9] = unsigned(bool(blendScale)) | (unsigned(worldEmitter) << 1);
    if (blendScale) {
        std::memcpy(key.data() + 10, blendScale->data(), sizeof(*blendScale));
    }
    const auto [entry, created] = raster_blocks_.try_emplace(key);
    if (created) {
        const auto& state  = frame.RasterState(raster);
        const auto& planes = state.clipping_;
        const auto  offset = sizeof(coordinates) + sizeof(state.coverage_);
        const auto  end    = offset + sizeof(planes);
        const auto  upload =
            slot_->Upload(device_, end + (blendScale ? sizeof(*blendScale) : 0), 256);
        std::memcpy(upload.data_, coordinates.data(), sizeof(coordinates));
        auto coverage = state.coverage_;
        coverage.z    = float(worldEmitter);
        std::memcpy(upload.data_ + sizeof(coordinates), &coverage, sizeof(coverage));
        /*
         * Unclipped draws read only the plane count. Copy the equations and viewport
         * offset only when the current camera or light face uses them.
         */
        const auto clipBytes = planes.viewport_.z != 0 ? sizeof(planes) : sizeof(planes.viewport_);
        std::memcpy(upload.data_ + offset, &planes, clipBytes);
        if (blendScale) {
            std::memcpy(upload.data_ + end, blendScale->data(), sizeof(*blendScale));
        }
        entry->second = upload.Address();
    }
    if (bound_raster_block_ != entry->second) {
        bound_raster_block_ = entry->second;
        slot_->list_->SetGraphicsRootConstantBufferView(kRasterMaterialRoot, entry->second);
    }
}

/**
 * @brief Write each caster into the light faces selected by the shared frustum culler.
 * @param frame Frozen render packets including off-camera casters.
 * @param plan Atlas shape, projections and the caster-to-face mapping.
 */
void Encoder::DrawShadows(const Frame& frame, const ShadowPlan& plan) {
    const auto size = plan.Extent();
    shadow_atlas_.Prepare(device_, *slot_, size);
    if (shadow_atlas_.cache_.MatchOrRemember(frame, plan)) {
        return;
    }

    auto*      list    = slot_->list_.Get();
    auto*      texture = shadow_atlas_.image_.Get();
    const auto depth   = shadow_atlas_.view_->GetCPUDescriptorHandleForHeapStart();
    Transition(
        list,
        texture,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_DEPTH_WRITE);
    list->OMSetRenderTargets(0, nullptr, FALSE, &depth);
    list->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
    const auto defaultUv = PackTextureUv({}, false);
    BindRasterMaterial(frame, defaultUv);
    const Geometry* previous    = nullptr;
    MeshBuffer*     mesh        = nullptr;
    unsigned        currentFace = plan.faces_;
    const auto      selectFace  = [&](unsigned face) {
        if (face != currentFace) {
            const auto tile = plan.Tile(face);
            SetRegion(list, tile, tile, size);
            currentFace = face;
        }
    };
    for (std::size_t caster = 0; caster < plan.casters_.size(); ++caster) {
        const auto& draw     = frame.draws_[plan.casters_[caster]];
        const auto& geometry = *draw.geometry_;
        const auto  range    = draw.NativeRange(draw.Wireframe());
        if (!range.count_ || geometry.Vertices().empty()) {
            continue;
        }
        BindTopology(MeshTopology(draw));
        if (previous != &geometry) {
            mesh     = &BindGeometry(draw.geometry_);
            previous = &geometry;
        }
        const ShadowDraw state{draw};
        const auto       end = ShadowInstanceRunEnd(frame, plan, caster, state);
        if (end > caster + 1) {
            /*
             * This pipeline reads only base positions and positional Morph. The other
             * shadow paths keep authored indices for attributes and partial ranges.
             */
            const bool optimized = PrepareShadowIndices(draw, *mesh);

            /*
             * Each face has a different culled caster list. Use the shared face masks and
             * position-only poses, retaining their order within each disjoint atlas tile.
             */
            VisitShadowInstanceBatches(
                frame,
                plan,
                caster,
                end,
                [&](unsigned                        face,
                    std::span<const ShadowInstance> placements,
                    std::span<const glm::uvec4>     morphs) {
                    selectFace(face);
                    const auto records = slot_->Upload(device_, placements.size_bytes(), 16);
                    std::memcpy(records.data_, placements.data(), placements.size_bytes());
                    list->SetGraphicsRootShaderResourceView(6, records.Address());
                    if (!morphs.empty()) {
                        const auto morph = slot_->Upload(device_, morphs.size_bytes(), 16);
                        std::memcpy(morph.data_, morphs.data(), morphs.size_bytes());
                        list->SetGraphicsRootShaderResourceView(8, morph.Address());
                        list->SetGraphicsRootShaderResourceView(
                            9, mesh->resource_->GetGPUVirtualAddress() + mesh->morph_offset_);
                    }
                    BindPipeline(
                        {.program_     = Program::SHADOW,
                         .format_      = DXGI_FORMAT_UNKNOWN,
                         .side_        = state.side_,
                         .depth_test_  = true,
                         .depth_write_ = true,
                         .color_write_ = false,
                         .mirrored_    = state.mirrored_,
                         .deformed_    = !morphs.empty(),
                         .instanced_   = true});
                    const auto count = static_cast<UINT>(placements.size());
                    if (optimized) {
                        /*
                         * Every atlas face can reuse the identical device-local stream.
                         */
                        DrawIndexedRange(
                            mesh->shadow_view_, range, count, mesh->shadow_indices_.Get());
                    } else {
                        DrawGeometryRange(draw, *mesh, range, count);
                    }
                });
            caster = end - 1;
            continue;
        }
        const auto palette  = draw.Palette();
        const auto morph    = draw.Morph();
        const bool deformed = !palette.empty() || !morph.empty();
        if (deformed) {
            BindPose(draw, *mesh);
        }
        const float coverage[]{
            state.coverage_.y,
            float(!geometry.Colors().empty()),
            float(!palette.empty()),
            float(morph.size())};
        list->SetGraphicsRoot32BitConstants(0, 4, coverage, kCoverageWord);
        const bool clipped   = plan.Clipping(caster) != 0;
        const bool alphaMap  = state.alpha_mask_ && bool(state.alpha_map_);
        const bool displaced = bool(state.displacement_map_);
        auto       uv        = defaultUv;
        if (displaced) {
            uv = PackTextureUv(draw.Material().map_, !geometry.SecondaryUvs().empty());
            BindMeshDepth(
                draw,
                draw.Material().ForwardSurface(),
                state.alpha_map_,
                {float(state.alpha_mask_),
                 state.coverage_.x,
                 state.coverage_.y,
                 float(state.alpha_mask_)});
        } else if (state.alpha_mask_) {
            const auto& map = draw.Material().map_;
            uv              = PackTextureUv(map, !geometry.SecondaryUvs().empty());
            const float tint[]{0, 0, float(bool(map)), state.coverage_.x};
            SetColor(list, tint);
            BindImage(textures_.Get(map ? map : SpecularIntegration(), *slot_));
            BindDescriptorTable(2, textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
            if (alphaMap) {
                /*
                 * The depth pass can borrow the first clearcoat table. The alpha map keeps
                 * its own UV transform and sampler, independent of the base map.
                 */
                const auto alphaUv =
                    PackTextureUv(state.alpha_map_, !geometry.SecondaryUvs().empty());
                const auto upload = slot_->Upload(
                    device_, sizeof(alphaUv), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
                std::memcpy(upload.data_, alphaUv.data(), sizeof(alphaUv));
                list->SetGraphicsRootConstantBufferView(4, upload.Address());
                BindImage(textures_.Get(state.alpha_map_, *slot_), kClearcoatImageRoot);
                BindDescriptorTable(
                    kClearcoatSamplerRoot, textures_.Sampler(state.alpha_map_->Sampling()));
            }
        }
        if (!clipped && state.alpha_mask_) {
            BindRasterMaterial(frame, uv);
        }
        BindPipeline(
            {.program_      = displaced && state.alpha_mask_ ? Program::SHADOW_DISPLACED
                              : alphaMap                     ? Program::SHADOW_ALPHA_MAP
                              : state.alpha_mask_            ? Program::SHADOW_MASK
                              : clipped                      ? Program::SHADOW_CLIP
                                                             : Program::SHADOW,
             .format_       = DXGI_FORMAT_UNKNOWN,
             .side_         = state.side_,
             .depth_test_   = true,
             .depth_write_  = true,
             .color_write_  = false,
             .mirrored_     = state.mirrored_,
             .deformed_     = deformed,
             .topology_     = draw.Topology() == PrimitiveTopology::TRIANGLES
                                  ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE
                                  : D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE,
             .displacement_ = displaced});
        plan.ForEachCasterFace(caster, [&](unsigned face, bool) {
            if (clipped) {
                /*
                 * The shared plan has already projected local planes for this light face.
                 */
                BindRasterMaterial(frame, uv, plan.Clipping(caster, face));
            }
            selectFace(face);
            /*
             * Pack deformation before applying the same per-light model projection as Metal.
             * The face mask avoids submitting geometry outside the light or cascade.
             */
            const auto transform = plan.uniforms_.transforms_[face] * draw.model_;
            list->SetGraphicsRoot32BitConstants(0, 16, &transform, 0);
            DrawGeometryRange(draw, *mesh, range);
        });
    }
    Transition(
        list,
        texture,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

/**
 * @brief Clear color and depth, render ordered geometry, then resolve multisample color.
 * @param frame Owner of the camera-transformed draw packets.
 * @param pass Scene raster parameters and packet range.
 */
void Encoder::DrawScene(const Frame& frame, const DrawPass& pass) {
    if (pass.shadows_ && pass.shadows_ != resident_shadow_) {
        /*
         * An optical capture and its beauty pass use the same pose and light projections.
         * Keep the atlas even for moving casters until another View replaces it.
         */
        DrawShadows(frame, *pass.shadows_);
        resident_shadow_ = pass.shadows_;
    }
    auto& target = *active_targets_[pass.target_];
    auto* list   = slot_->list_.Get();
    target.PrepareScene(device_);
    slot_->references_.emplace_back(target.depth_);
    slot_->references_.emplace_back(target.depths_);
    const bool multisample = target.samples_ > 1;
    auto       rtv         = target.colors_->GetCPUDescriptorHandleForHeapStart();
    if (multisample) {
        slot_->references_.emplace_back(target.msaa_);
        rtv.ptr += device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    }
    const auto  dsv          = target.depths_->GetCPUDescriptorHandleForHeapStart();
    const auto& screen       = pass.screen_lighting_;
    ambient_guide_active_    = screen && screen->occlusion_;
    diffuse_guide_active_    = screen && screen->indirect_;
    reflection_guide_active_ = screen && screen->reflections_;
    const std::array guideFormats{
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        ambient_guide_active_ ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_UNKNOWN,
        diffuse_guide_active_ ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_UNKNOWN,
        reflection_guide_active_ ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_UNKNOWN};
    const auto* screenGuides =
        screen ? &PrepareScreenTargets(screen_guides_, target.size_, guideFormats) : nullptr;

    /*
     * Only four-sample scene draws that request the mirrored grid need this interface.
     * Sample positions are dynamic command-list state, so both grids share one PSO.
     */
    ComPtr<ID3D12GraphicsCommandList1> sampleCommands;
    if (supports_programmable_samples_ && target.samples_ == kMirroredSamplePositions.size() &&
        frame.targets_[pass.target_].UsesMirroredSampleLocations()) {
        static_cast<void>(slot_->list_.As(&sampleCommands));
    }
    const bool reflectRaster =
        !sampleCommands && target.samples_ == kMirroredSamplePositions.size() &&
        frame.targets_[pass.target_].UsesMirroredSampleLocations() && CanReflectRaster(frame, pass);
    bool       customSamples    = false;
    const auto setSamplePattern = [&](bool custom) {
        if (!sampleCommands || customSamples == custom) {
            return;
        }
        if (custom) {
            auto positions = kMirroredSamplePositions;
            sampleCommands->SetSamplePositions(UINT(positions.size()), 1, positions.data());
        } else {
            sampleCommands->SetSamplePositions(0, 0, nullptr);
        }
        customSamples = custom;
    };

    const auto beginRange = [&] {
        /*
         * Clear depth and draw all ranges into it with the same grid, including a
         * resumed range after generating the glass backdrop.
         */
        setSamplePattern(true);
        if (!multisample) {
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                0);
        }
        if (ambient_guide_active_ || diffuse_guide_active_ || reflection_guide_active_) {
            std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 5> attachments{rtv};
            UINT                                       count = 1;
            constexpr float                            kEmptySurface[]{0, 0, 0, 1};
            constexpr float                            kEmptyResponse[]{0, 0, 0, 0};

            /*
             * The guides are written by the opaque scene shaders using the original
             * depth test and their material clipping and deformation paths.
             */
            const auto attach = [&](unsigned index, const float* clear) {
                const auto& guide = (*screenGuides)[index];
                Transition(
                    list,
                    guide->color_.Get(),
                    D3D12_RESOURCE_STATE_COMMON,
                    D3D12_RESOURCE_STATE_RENDER_TARGET);
                const auto view = guide->ColorView(device_, 0);
                list->ClearRenderTargetView(view, clear, 0, nullptr);
                attachments[count++] = view;
            };
            attach(0, kEmptySurface);
            if (reflection_guide_active_) {
                attach(3, kEmptyResponse);
            }
            if (diffuse_guide_active_) {
                attach(2, kEmptyResponse);
            }
            if (ambient_guide_active_) {
                attach(1, kEmptyResponse);
            }
            list->OMSetRenderTargets(count, attachments.data(), FALSE, &dsv);
        } else {
            list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        }
        SetRegion(list, Full(target.size_), pass.clip_, target.size_);
    };
    const auto finishRange = [&] {
        /*
         * Resolving color leaves the multisampled attachment and depth intact for glass
         * and blended draws. The color resolve ignores sample positions, and the next
         * utility draw may use a single-sample pipeline.
         */
        setSamplePattern(false);
        if (reflectRaster) {
            /*
             * Fold the vertical flip into the resolve. Both existing attachments
             * keep their normal end states with no staging image or CPU readback.
             */
            ResolveMirroredMsaa(target, target);
            return;
        }
        if (multisample) {
            Transition(
                list,
                target.msaa_.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_RESOLVE_DEST,
                0);
            list->ResolveSubresource(target.color_.Get(), 0, target.msaa_.Get(), 0, target.format_);
            Transition(
                list,
                target.msaa_.Get(),
                D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        Transition(
            list,
            target.color_.Get(),
            multisample ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COMMON,
            0);
    };
    ID3D12Resource* backdropImage = nullptr;
    const auto      bindBackdrop  = [&](Target& backdrop) {
        backdropImage = backdrop.color_.Get();
        Transition(
            list,
            backdropImage,
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        BindImage(backdropImage, kBackdropRoot);
    };

    /*
     * Clear-only views use one texel. A complete auxiliary color resolve can generate its
     * pyramid in place, so the beauty pass only needs to capture when it owns the source.
     */
    if (pass.HasUniformTransmissionBackdrop()) {
        bindBackdrop(UniformBackdrop(target.format_, pass.clear_color_));
    } else if (pass.transmission_source_ && *pass.transmission_source_ != pass.target_) {
        auto* source = active_targets_[*pass.transmission_source_];
        if (!source) {
            throw std::logic_error("D3D12 transmission source has not been rendered");
        }
        bindBackdrop(CaptureBackdrop(*source, pass.clip_, frame.SamplesResolvedTransmission(pass)));
    }
    beginRange();
    Clear(list, rtv, pass.clear_color_);
    const float clearDepth = frame.targets_[pass.target_].reversed_depth_ ? 0.0f : 1.0f;
    list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, clearDepth, 0, 0, nullptr);
    const auto& viewLighting = frame.lighting_[pass.lighting_];

    /*
     * Only the D3D12 upload carries the raster orientation. Leave the shared
     * scene data unchanged for other views, passes and shadow cameras.
     */
    const auto setRasterOrientation = [&](std::byte* destination) {
        if (reflectRaster) {
            constexpr auto offset = offsetof(SceneRasterUniforms, clipping_) +
                                    offsetof(RasterClipping, viewport_) + 3 * sizeof(float);
            const float height = -static_cast<float>(target.size_.height_);
            std::memcpy(destination + offset, &height, sizeof(height));
        }
    };

    const Geometry*     bound             = nullptr;
    bool                rasterBound       = false;
    bool                lightingBound     = false;
    bool                normalViewBound   = false;
    MeshBuffer*         meshBuffer        = nullptr;
    const MeshMaterial* lastMap           = nullptr;
    const MeshMaterial* lastLitMaterial   = nullptr;
    Target*             planarCapture     = nullptr;
    bool                planarImagesBound = false;
    /*
     * Consecutive packets with the same surface reuse the layout along with the
     * image and sampler bindings. Per-instance UV fallback is resolved separately.
     */
    std::optional<MaterialDataLayout> substrate;
    bool                              lastSecondary    = false;
    bool                              lastWorldEmitter = false;
    unsigned                          lastRaster       = 0;
    ID3D12Resource*                   integration      = nullptr;
    ID3D12Resource*                   sceneEnvironment = nullptr;
    ID3D12Resource*                   boundEnvironment = nullptr;
    bool                              environmentBound = false;
    std::vector<Target*>              sampledCaptures;
    /*
     * Sky, scene lighting and explicit cubes share one SRV root slot. Keep its
     * binding by native image identity when consecutive material draws agree.
     */
    const auto bindEnvironment = [&](ID3D12Resource* image) {
        if (!environmentBound || boundEnvironment != image) {
            BindImage(
                image, kEnvironmentRoot, image ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R8G8B8A8_UNORM);
            boundEnvironment = image;
            environmentBound = true;
        }
    };
    const auto captureImage = [&](unsigned index) {
        auto*& retained = active_targets_[index];
        if (!retained) {
            retained = &ResolveTarget(frame.targets_[index], index);
        }
        if (std::ranges::find(sampledCaptures, retained) == sampledCaptures.end()) {
            /*
             * A sky and many materials can share the same published image.
             * Transition it only at its first use in this pass.
             */
            Transition(
                list,
                retained->color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            sampledCaptures.push_back(retained);
        }
        return retained->color_.Get();
    };
    const auto finishScreen = [&] {
        ambient_guide_active_       = false;
        diffuse_guide_active_       = false;
        reflection_guide_active_    = false;
        ID3D12Resource* environment = nullptr;
        if (screen->reflections_) {
            environment = pass.environment_target_ ? captureImage(*pass.environment_target_)
                          : pass.environment_      ? textures_.Get(pass.environment_, *slot_)
                                                   : nullptr;
        }
        ResolveScreenLighting(frame, pass, viewLighting, target, *screenGuides, environment);

        /*
         * SSR borrows the transmission table while sampling the environment.
         * The next glass packet may already have a rear-layer capture to sample.
         */
        if (screen->reflections_ && backdropImage) {
            BindImage(backdropImage, kBackdropRoot);
        }
    };
    const auto bindMaterialCube = [&](const std::shared_ptr<const Texture>& atlas,
                                      std::optional<unsigned>               capture) {
        bindEnvironment(
            capture ? captureImage(*capture)
            : atlas ? textures_.Get(atlas, *slot_)
                    : nullptr);
        BindDescriptorTable(
            kMaterialCubeSamplerRoot,
            textures_.Sampler(atlas ? atlas->Sampling() : TextureSampling{}));
    };
    const auto bindRaster = [&](bool normalView = false) {
        if (!rasterBound || (normalView && !normalViewBound && !lightingBound)) {
            /*
             * Unlit programs read the raster prefix. Normal and Matcap also read the view
             * matrix at its regular offset, leaving the intervening light arrays unstaged.
             */
            constexpr auto kViewOffset = offsetof(SceneLighting, world_to_view_);
            const auto     bytes =
                normalView ? kViewOffset + sizeof(Matrix) : sizeof(viewLighting.raster_);
            const auto raster = slot_->Upload(device_, bytes, 256);
            std::memcpy(raster.data_, &viewLighting.raster_, sizeof(viewLighting.raster_));
            setRasterOrientation(raster.data_);
            if (normalView) {
                std::memcpy(
                    raster.data_ + kViewOffset, &viewLighting.world_to_view_, sizeof(Matrix));
            }
            list->SetGraphicsRootConstantBufferView(5, raster.Address());
            rasterBound     = true;
            normalViewBound = normalView;
        }
    };
    const auto end       = pass.first_ + pass.count_;
    const auto opaqueEnd = pass.OpaqueEnd();
    for (std::size_t i = pass.first_; i < end; ++i) {
        const bool finishesScreen =
            (ambient_guide_active_ || diffuse_guide_active_ || reflection_guide_active_) &&
            i == opaqueEnd;
        if (finishesScreen) {
            /*
             * Resolve opaque lighting before taking the glass backdrop.
             * Preserve depth for all later blended fragments.
             */
            finishRange();
            finishScreen();

            /*
             * The fullscreen stages share SRV tables with material maps, IBL
             * and shadows. Force their bindings to be restored on the next draw.
             */
            lastMap           = nullptr;
            lastLitMaterial   = nullptr;
            lightingBound     = false;
            environmentBound  = false;
            planarImagesBound = false;
            integration       = nullptr;
        }
        if (pass.transmission_start_ == i && !backdropImage) {
            /*
             * Refraction must read the opaque range, including MSAA coverage, before glass
             * overwrites scene color. Preserve the depth buffer and resume the same target.
             */
            const bool directResolve = multisample && pass.clip_ == Full(target.size_);
            if (!directResolve && !finishesScreen) {
                finishRange();
            }

            /*
             * A direct color resolve bypasses finishRange. Mip generation still draws
             * with single-sample pipelines before the beauty pass restores its grid.
             */
            setSamplePattern(false);
            bindBackdrop(CaptureBackdrop(target, pass.clip_, false, directResolve, reflectRaster));
            beginRange();
            lastMap           = nullptr;
            planarImagesBound = false;
        } else if (finishesScreen) {
            beginRange();
        }
        const auto& draw            = frame.draws_[i];
        const auto& material        = draw.Material();
        const bool  captureBackface = pass.CapturesBackfacesAt(i);
        if (captureBackface && !draw.CapturesTransmissionBackface()) {
            continue;
        }
        auto* const capture = draw.reflection_ ? active_targets_[*draw.reflection_] : nullptr;
        if (draw.reflection_ && (!capture || capture == &target)) {
            throw std::logic_error("D3D12 mirror capture has not been rendered separately");
        }
        if (planarCapture != capture) {
            /*
             * Keep consecutive receivers on one sampled capture state. Restore
             * the attachment before a later View can reuse it for rendering.
             */
            if (planarCapture) {
                SetPlanarCaptureReadable(*planarCapture, false);
            }
            planarCapture     = capture;
            planarImagesBound = false;
            if (planarCapture) {
                SetPlanarCaptureReadable(*planarCapture, true);
            }
        }
        if (planarCapture && !planarImagesBound) {
            /*
             * The opaque resolve and the backdrop filter borrow the image tables.
             * A coplanar mirror can keep its capture readable across either boundary,
             * so restore the descriptors independently of resource transitions.
             */
            BindPlanarCaptureImages(*planarCapture);
            planarImagesBound = true;
            lastMap           = nullptr;
            if (planarCapture->sample_depth_) {
                lastLitMaterial = nullptr;
            }
        }
        const auto& geometry = *draw.geometry_;
        const auto  range    = draw.NativeRange(draw.Wireframe());
        if (!geometry.WideLineSegments().empty()) {
            bindRaster();
            DrawWideLines(frame, pass, draw, target);
            lastMap = nullptr;
            continue;
        }
        if (!geometry.GaussianInstances().empty()) {
            bindRaster();
            DrawGaussians(pass, draw, target);
            continue;
        }
        if (!geometry.PointVertices().empty()) {
            bindRaster();
            if (draw.PointSettings().volume_) {
                DrawVolume(frame, pass, draw, target, reflectRaster);
            } else {
                DrawPoints(frame, pass, draw, target, reflectRaster);
            }
            /*
             * Point maps reuse the ordinary albedo and first coating table. A
             * following mesh must restore its own map and sampler bindings.
             */
            lastMap         = nullptr;
            lastLitMaterial = nullptr;
            continue;
        }
        if (!range.count_ || geometry.Vertices().empty()) {
            continue;
        }
        BindTopology(MeshTopology(draw));
        if (draw.environment_background_) {
            bindRaster();
            /*
             * Reconstruct the same back-projected lookup ray without drawing the six cube
             * faces. The projection already includes the View clip scale and jitter.
             */
            const auto& atlas  = material.EnvironmentAtlas();
            const auto& angles = material.unlit_.environment_.env_map_rotation_;
            const float sky[]{
                material.color_.r_, 1, 0, float(draw.cube_target_ || atlas->IsRgba16f())};
            const auto      projected    = pass.Projection(draw);
            const auto&     light        = frame.lighting_[pass.lighting_];
            const bool      orthographic = light.eye_direction_.w > 0;
            const glm::vec3 forward      = -glm::vec3(light.eye_direction_);
            const auto      axis         = [&](unsigned column) {
                return glm::vec3{
                    projected[column].x,
                    projected[column].y,
                    orthographic ? forward[column] : projected[column].w};
            };
            const auto inverse = glm::inverse(glm::mat3(axis(0), axis(1), axis(2)));
            Matrix     ray{inverse};
            if (orthographic) {
                ray[2] = glm::vec4(inverse * glm::vec3(-projected[3].x, -projected[3].y, 0), 0);
            }
            ray[3] = {forward, float(orthographic)};
            /*
             * Rotate the reconstructed ray and its derivatives together.
             * This fullscreen path has no vertex material block for the sky.
             */
            if (angles.x_ != 0 || angles.y_ != 0 || angles.z_ != 0) {
                ray = glm::mat4_cast(glm::conjugate(EnvironmentToWorld(angles))) * ray;
            }
            /*
             * The fullscreen sky reads a ray rather than a projected vertex.
             * Reflect the coefficient of screen Y in its inverse transform.
             */
            if (reflectRaster) {
                ray[1] = -ray[1];
            }
            /*
             * The inverse projection consumes only xyz. Carry a one-pixel NDC step in
             * the unused row so the sky can filter without reading helper lanes.
             */
            if (draw.background_filter_ < 0) {
                ray[0].w = 2.0f / float(target.size_.width_);
                ray[1].w = -2.0f / float(target.size_.height_);
            }
            list->SetGraphicsRoot32BitConstants(0, 16, &ray, 0);
            SetColor(list, sky);
            const auto  size = draw.cube_target_ ? frame.targets_[*draw.cube_target_].size_
                                                 : atlas->GetImage().size_;
            const float sampling[]{
                draw.background_filter_, float(size.width_), float(size.height_), 0};
            list->SetGraphicsRoot32BitConstants(0, 4, sampling, kCoverageWord);
            bindEnvironment(
                draw.cube_target_ ? captureImage(*draw.cube_target_)
                                  : textures_.Get(atlas, *slot_));
            BindPipeline(
                {.program_ = Program::SKY, .format_ = target.format_, .samples_ = target.samples_});
            list->DrawInstanced(3, 1, 0, 0);
            lastMap         = nullptr;
            lastLitMaterial = nullptr;
            continue;
        }

        if (bound != &geometry) {
            meshBuffer = &BindGeometry(draw.geometry_);
            bound      = &geometry;
        }

        /*
         * Capture receivers shade with the mirror program. Every other draw uses the
         * shader family of its published material, with independent features such as bias.
         */
        const bool  reflected   = planarCapture != nullptr;
        const bool  receiver    = !reflected && material.Shadow() != nullptr;
        const auto* standard    = reflected ? nullptr : material.Standard();
        const bool  matcap      = !reflected && material.Matcap();
        const bool  toon        = !reflected && material.Toon();
        const bool  forward     = !reflected && (material.Lit() || matcap || receiver);
        const bool  mapped      = material.map_ && !receiver;
        const auto* coat        = reflected ? nullptr : ActiveClearcoat(material);
        const auto* normal      = reflected ? nullptr : material.Normal();
        const auto* sprite      = reflected ? nullptr : material.SpriteSettings();
        const bool  spriteAlpha = sprite && bool(sprite->alpha_map_);
        const auto* depth       = reflected ? nullptr : material.Depth();
        const bool  depthMapped = depth && depth->alpha_test_ > 0 && (mapped || depth->alpha_map_);
        const auto* cube        = reflected ? nullptr : material.EnvironmentParameters();
        const bool  hasCube =
            cube && cube->env_map_ && (cube->env_map_->Atlas() || draw.cube_target_);
        const bool  activeCube  = hasCube && cube->reflectivity_ != 0;
        const bool  basicMaps   = !reflected && material.MappedUnlit(hasCube);
        const bool  basicCube   = basicMaps && activeCube;
        const bool  classicCube = forward && hasCube;
        const auto  blend       = BindMaterialBlend(material, target.format_);
        const auto& colorMap    = normal ? SurfaceDetail(material) : material.map_;
        auto        program     = mapped ? Program::MAPPED : Program::MESH;
        if (reflected) {
            program = draw.reflection_depth_ ? Program::DEPTH_MIRROR : Program::PLANAR_MIRROR;
        } else if (depth) {
            program = depthMapped ? Program::MESH_DEPTH_MAPPED : Program::MESH_DEPTH;
        } else if (normal) {
            program = colorMap ? Program::NORMAL_MAPPED : Program::NORMAL;
        } else if (sprite) {
            program = spriteAlpha ? Program::SPRITE_ALPHA
                      : mapped    ? Program::SPRITE_MAPPED
                                  : Program::SPRITE;
        } else if (matcap) {
            program = mapped ? Program::MATCAP_MAPPED : Program::MATCAP;
        } else if (toon) {
            program = mapped ? Program::TOON_MAPPED : Program::TOON;
        } else if (classicCube) {
            program = mapped ? Program::LIT_CUBE_MAPPED : Program::LIT_CUBE;
        } else if (forward) {
            program = mapped ? Program::LIT_MAPPED : Program::LIT;
        } else if (basicMaps) {
            program = basicCube ? Program::BASIC_CUBE : Program::BASIC_MAPS;
        }

        /*
         * Depth, Sprite and Shadow have their own coverage rules. They share a PSO
         * across both values of the inherited stochastic coverage flag.
         */
        const bool hashed = !reflected && !depth && !sprite && !receiver && material.alpha_hash_;

        /*
         * Winding follows the model determinant. Negative scales must still expose the
         * selected material face before the cache canonicalizes equivalent states.
         */
        auto key = PipelineKey{
            .program_     = program,
            .format_      = target.format_,
            .samples_     = target.samples_,
            .blend_       = blend.key_,
            .side_        = draw.RasterSide(),
            .compare_     = draw.DepthComparison(),
            .depth_test_  = material.depth_test_,
            .depth_write_ = draw.DepthWrite(),
            .color_write_ = material.color_write_,
            .mirrored_    = glm::determinant(glm::mat3(draw.model_)) < 0,
            .deformed_    = !draw.Palette().empty() || !draw.Morph().empty(),
            .shadows_ =
                !reflected && pass.shadows_ && draw.receive_shadow_ && material.ReceivesShadows(),
            .transmission_       = !reflected && material.Transmissive(),
            .clearcoat_          = coat != nullptr,
            .shadow_receiver_    = receiver,
            .substrate_          = HasSubstrate(standard),
            .topology_           = draw.Topology() == PrimitiveTopology::TRIANGLES
                                       ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE
                                       : D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE,
            .alpha_coverage_     = draw.AlphaToCoverage(),
            .alpha_hash_         = hashed,
            .scale_blend_source_ = bool(blend.source_scale_),
            .displacement_       = (depth && depth->displacement_map_) ||
                             (normal && normal->displacement_map_) ||
                             (forward && !receiver && material.ForwardSurface().displacement_map_)};
        InstanceBinding instance;
        UINT            placementCount = 1;
        if (draw.instance_group_ && !captureBackface &&
            blend.key_ == BlendKey(MaterialBlendMode::NONE)) {
            /*
             * Bound the batch by the next optical phase so a collapsed command cannot skip
             * the glass backdrop capture. The shared planner also separates winding and poses.
             */
            const auto batchEnd   = i < opaqueEnd ? opaqueEnd
                                    : i < pass.transmission_start_.value_or(end)
                                        ? *pass.transmission_start_
                                        : end;
            const auto candidates = std::span{frame.draws_}.subspan(i, batchEnd - i);
            instance              = instances_.Stage(
                device_,
                *slot_,
                candidates,
                pass.reuse_sample_instances_,
                frame.mesh_instance_stats_);
            placementCount = static_cast<UINT>(instance.count_);
            if (placementCount > 1) {
                key.instanced_ = true;
                key.deformed_  = instance.morph_ != 0;
            }
        }
        auto tint = (forward || sprite || basicMaps) ? draw.MaterialColor() : draw.UnlitTint();
        if (sprite) {
            /*
             * Sprite cutouts and blending consume tint alpha even without a base texture.
             */
            tint.a_ *= material.Opacity();
        }
        if (forward) {
            /*
             * Matcap reads the camera normal projection and fog. Scene-lit surfaces
             * and shadow receivers additionally need the full light and shadow blocks.
             */
            if (matcap) {
                bindRaster(true);
            } else if (!lightingBound) {
                static_assert(sizeof(SceneRasterUniforms) == 13 * 16);
                const auto size = pass.environment_target_
                                      ? frame.targets_[*pass.environment_target_].size_
                                      : (pass.environment_ ? pass.environment_->GetImage().size_
                                                           : PixelSize{1, 1});
                const auto opticalSize =
                    pass.HasUniformTransmissionBackdrop() ? PixelSize{1, 1} : pass.clip_.Size();
                const glm::vec4 extent{
                    float(size.width_),
                    float(size.height_),
                    float(opticalSize.width_),
                    float(opticalSize.height_)};
                const auto view =
                    slot_->Upload(device_, sizeof(viewLighting) + sizeof(extent), 256);
                std::memcpy(view.data_, &viewLighting, sizeof(viewLighting));
                setRasterOrientation(view.data_);
                std::memcpy(view.data_ + sizeof(viewLighting), &extent, sizeof(extent));
                list->SetGraphicsRootConstantBufferView(5, view.Address());
                if (pass.shadows_) {
                    const auto& uniforms = pass.shadows_->uniforms_;
                    const auto  shadow   = slot_->Upload(device_, sizeof(uniforms), 256);
                    std::memcpy(shadow.data_, &uniforms, sizeof(uniforms));
                    list->SetGraphicsRootConstantBufferView(kShadowDataRoot, shadow.Address());
                    BindImage(
                        shadow_atlas_.image_.Get(), kShadowTextureRoot, DXGI_FORMAT_R32_FLOAT);
                }
                lightingBound = rasterBound = true;
            }
            auto maps = SurfaceMaps(material, activeCube);
            if (!receiver && lastLitMaterial != &material) {
                if (classicCube) {
                    bindMaterialCube(
                        material.EnvironmentAtlas(), activeCube ? draw.cube_target_ : std::nullopt);
                } else if (!matcap && !toon) {
                    /*
                     * Restore scene radiance after an intervening explicit cube. The GGX
                     * integration table is independent and binds only once per View.
                     */
                    if (!integration) {
                        integration = textures_.Get(SpecularIntegration(), *slot_);
                        BindImage(integration, 3);
                        sceneEnvironment =
                            pass.environment_target_
                                ? captureImage(*pass.environment_target_)
                                : (pass.environment_ ? textures_.Get(pass.environment_, *slot_)
                                                     : integration);
                    }
                    bindEnvironment(sceneEnvironment);
                }
                lastLitMaterial = &material;
                SubstratePair pair{};
                if (key.substrate_) {
                    substrate.emplace(standard);
                    pair                            = NativeSubstratePair(*substrate);
                    maps[LitMaterial::paired_slot_] = pair[1];
                }
                BindCoreImages(maps);
                const auto mapCount =
                    key.transmission_ ? LitMaterial::map_count_ : LitMaterial::raster_map_count_;
                for (UINT slot = 0; slot < mapCount; ++slot) {
                    const auto* map    = maps[slot];
                    const bool  active = map && *map;
                    BindDescriptorTable(
                        kSurfaceSamplerRoot + slot,
                        textures_.Sampler(active ? (*map)->Sampling() : TextureSampling{}));
                }
                if (key.displacement_) {
                    /*
                     * Height is part of the same native image tuple, but sampling in
                     * the vertex stage stays independent of every optical texture.
                     */
                    const auto& height = *maps[LitMaterial::height_slot_];
                    BindDescriptorTable(
                        kLitHeightSamplerRoot, textures_.Sampler(height->Sampling()));
                }
                if (coat) {
                    const auto coatMaps = ClearcoatMaps(*coat);
                    for (UINT slot = 0; slot < coatMaps.size(); ++slot) {
                        const auto& map = *coatMaps[slot];
                        BindImage(
                            map ? textures_.Get(map, *slot_) : integration,
                            kClearcoatImageRoot + slot);
                        BindDescriptorTable(
                            kClearcoatSamplerRoot + slot,
                            textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
                    }
                }
                if (key.substrate_) {
                    /*
                     * An empty layout still needs valid default descriptors on tier-1
                     * devices. One source uses its sampler, whereas an atlas uses texel loads.
                     */
                    const auto& image = pair[0] ? *pair[0] : material_data_.Get(*substrate);
                    BindImage(
                        image ? textures_.Get(image, *slot_) : integration, kSubstrateImageRoot);
                    BindDescriptorTable(
                        kSubstrateSamplerRoot,
                        textures_.Sampler(image ? image->Sampling() : TextureSampling{}));
                } else {
                    substrate.reset();
                }
            }
            const auto materialData = PackLighting(draw, key.mirrored_, maps, coat);
            /*
             * Match the compiled layout so an ordinary surface keeps its original staging
             * footprint. Volume and coating programs read the extended constant data.
             */
            const auto materialBytes = coat || key.substrate_ ? sizeof(materialData)
                                       : key.transmission_    ? offsetof(LitMaterial, coat_)
                                                              : kLitRasterBytes;
            const auto blockBytes    = key.displacement_
                                           ? kLitHeightOffset + 3 * sizeof(glm::vec4)
                                           : materialBytes +
                                              (key.substrate_ ? sizeof(SubstrateMaterial) : 0) +
                                              (classicCube ? sizeof(MaterialCubeUniforms) : 0);
            const auto block         = slot_->Upload(device_, blockBytes, 256);
            std::memcpy(block.data_, &materialData, materialBytes);
            if (key.substrate_) {
                const auto extra = SubstrateMaterial::Pack(
                    *standard, *substrate, !geometry.SecondaryUvs().empty());
                std::memcpy(block.data_ + materialBytes, &extra, sizeof(extra));
            }
            if (classicCube) {
                const auto mapping = MaterialCubeUniforms::Pack(draw, *cube, false);
                std::memcpy(block.data_ + kLitRasterBytes, &mapping, sizeof(mapping));
            }
            if (key.displacement_) {
                const auto height =
                    PackVertexHeight(material.ForwardSurface(), !geometry.SecondaryUvs().empty());
                std::memcpy(block.data_ + kLitHeightOffset, height.data(), sizeof(height));
            }
            list->SetGraphicsRootConstantBufferView(4, block.Address());
        } else if (normal) {
            bindRaster(true);
            /*
             * Only normal decoding reads the optional first texture coordinate. Guides
             * without an authored map use the smaller prefix and bind no texture.
             */
            const auto data = PackLighting(draw, key.mirrored_, SurfaceMaps(material), nullptr);
            const auto bytes =
                offsetof(LitMaterial, coordinates_) + (colorMap ? sizeof(TextureUv) : 0);
            const auto block = slot_->Upload(
                device_, key.displacement_ ? kLitRasterBytes + 3 * sizeof(glm::vec4) : bytes, 256);
            std::memcpy(block.data_, &data, bytes);
            if (key.displacement_) {
                /*
                 * The normal vertex shader reads its height controls after the common
                 * six UV slots. Only authored surface detail needs the first of those slots.
                 */
                const auto height =
                    PackVertexHeight(normal->Surface(), !geometry.SecondaryUvs().empty());
                std::memcpy(block.data_ + kLitRasterBytes, height.data(), sizeof(height));
                BindHeightMap(normal->displacement_map_);
                lastLitMaterial = nullptr;
            }
            list->SetGraphicsRootConstantBufferView(4, block.Address());
        } else {
            bindRaster();
            if (reflected) {
                BindPlanarParameters(frame, pass, draw, target);
            }
        }
        if (key.instanced_) {
            /*
             * The mesh read slot normally holds the skin stream. Batched draws use it for
             * placements and keep the same immutable Morph deltas and influence registers.
             */
            list->SetGraphicsRootShaderResourceView(6, instance.placements_);
            /*
             * Keep the raster sign beside jitter, outside the cached placement
             * stream. A second view can reuse every instance on another grid.
             */
            const float raster[]{
                pass.clip_shift_.x, pass.clip_shift_.y, reflectRaster ? -1.f : 1.f};
            list->SetGraphicsRoot32BitConstants(0, 3, raster, 0);
            if (key.deformed_) {
                const auto meshAddress = meshBuffer->resource_->GetGPUVirtualAddress();
                list->SetGraphicsRootShaderResourceView(8, instance.morph_);
                list->SetGraphicsRootShaderResourceView(9, meshAddress + meshBuffer->morph_offset_);
            }
        } else {
            auto transform = pass.Projection(draw);
            if (reflectRaster) {
                /*
                 * Reflect clip Y before perspective division, including the
                 * translation column and any subpixel camera shift.
                 */
                for (int column = 0; column < 4; ++column) {
                    transform[column].y = -transform[column].y;
                }
            }
            list->SetGraphicsRoot32BitConstants(0, 16, &transform, 0);
            if (key.deformed_) {
                BindPose(draw, *meshBuffer);
            }
        }
        SetColor(list, &tint);
        const bool secondary       = !geometry.SecondaryUvs().empty();
        const bool worldEmitter    = diffuse_guide_active_ && draw.world_emitter_;
        const bool bindingsChanged = lastMap != &material || lastSecondary != secondary ||
                                     lastRaster != draw.raster_material_ ||
                                     lastWorldEmitter != worldEmitter;
        if (bindingsChanged) {
            lastMap          = &material;
            lastSecondary    = secondary;
            lastWorldEmitter = worldEmitter;
            lastRaster       = draw.raster_material_;
            auto uv          = PackTextureUv(material.map_, secondary);
            /*
             * The affine transform uses XYZ from its second row. Keep the per-material
             * fog opt-out in its remaining component without adding a root binding.
             */
            uv[1].w = float(!material.fog_);
            BindRasterMaterial(
                frame,
                uv,
                lastRaster,
                blend.source_scale_ ? &*blend.source_scale_ : nullptr,
                worldEmitter);
            if (depth) {
                BindMeshDepth(
                    draw,
                    depth->Surface(),
                    depth->alpha_map_,
                    {float(depth->depth_packing_),
                     material.Opacity(),
                     depth->alpha_test_,
                     float(depthMapped)});
                lastLitMaterial = nullptr;
            } else if (basicMaps) {
                if (basicCube) {
                    bindMaterialCube(material.EnvironmentAtlas(), draw.cube_target_);
                } else {
                    BindBasicMaps(draw, nullptr, true);
                }
                lastLitMaterial = nullptr;
            } else if (spriteAlpha) {
                /*
                 * Keep the mask's UV transform and sampler independent of the base map.
                 * A mask-only sprite borrows its image for the unused base table on tier 1.
                 */
                const auto& alpha   = sprite->alpha_map_;
                const auto& baseMap = colorMap ? colorMap : alpha;
                const auto  alphaUv = PackTextureUv(alpha, secondary);
                const auto  upload  = slot_->Upload(
                    device_, sizeof(alphaUv), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
                std::memcpy(upload.data_, alphaUv.data(), sizeof(alphaUv));
                list->SetGraphicsRootConstantBufferView(4, upload.Address());
                BindImage(textures_.Get(baseMap, *slot_));
                BindImage(textures_.Get(alpha, *slot_), kClearcoatImageRoot);
                BindDescriptorTable(2, textures_.Sampler(baseMap->Sampling()));
                BindDescriptorTable(kClearcoatSamplerRoot, textures_.Sampler(alpha->Sampling()));
                lastLitMaterial = nullptr;
            } else if (!reflected && (normal ? bool(colorMap) : mapped)) {
                BindImage(textures_.Get(colorMap, *slot_));
                BindDescriptorTable(2, textures_.Sampler(colorMap->Sampling()));
            }
        }
        if (basicCube) {
            /*
             * Unlike image descriptors, object matrices belong to each cube draw.
             * Update its vertex constants even when the material is shared.
             */
            BindBasicMaps(draw, &viewLighting, bindingsChanged);
        }
        const auto  palette = draw.Palette();
        const auto  morph   = draw.Morph();
        const float coverage[]{
            sprite ? sprite->alpha_test_ : material.UnlitAlphaThreshold(),
            float(!geometry.Colors().empty()),
            float(
                sprite           ? material.Transparent()
                : key.instanced_ ? instance.compact_
                                 : !palette.empty()),
            sprite ? float(mapped) : float(morph.size())};
        list->SetGraphicsRoot32BitConstants(0, 4, coverage, kCoverageWord);
        /*
         * Flip only the raster winding. Tangent handedness in PackLighting
         * still follows the original model transform.
         */
        key.mirrored_ ^= reflectRaster;
        const auto bias  = draw.DepthBias();
        const auto issue = [&](MaterialSide side) {
            key.side_ = side;
            BindPipeline(key, bias);
            DrawGeometryRange(draw, *meshBuffer, range, placementCount);
        };
        const bool splitFaces = !captureBackface && draw.SplitsTransparentFaces();
        if (splitFaces) {
            issue(MaterialSide::BACK);
            issue(MaterialSide::FRONT);
        } else {
            issue(captureBackface ? MaterialSide::BACK : key.side_);
        }
        frame.RecordMeshInstances(draw, placementCount, splitFaces ? 2 : 1);
        i += placementCount - 1;
    }
    if (planarCapture) {
        SetPlanarCaptureReadable(*planarCapture, false);
    }
    finishRange();
    if (ambient_guide_active_ || diffuse_guide_active_ || reflection_guide_active_) {
        finishScreen();
    }
    /*
     * Publish every borrowed attachment in its original state for later passes,
     * including a future cube-camera update that uses a retained atlas as output.
     */
    for (const auto* sampled : sampledCaptures) {
        Transition(
            list,
            sampled->color_.Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COMMON);
    }
    if (backdropImage) {
        Transition(
            list,
            backdropImage,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COMMON);
    }
}

/**
 * @brief Stage all rectangles in this pass as one instanced draw.
 * @param frame Stores normalized rectangle bounds and straight color.
 * @param pass Target, clip and span of consecutive instances.
 */
void Encoder::DrawCanvas(const Frame& frame, const CanvasPass& pass) {
    if (!pass.count_) {
        return;
    }
    auto&      target    = *active_targets_[pass.target_];
    auto*      list      = slot_->list_.Get();
    const auto instances = std::span{frame.canvas_}.subspan(pass.first_, pass.count_);
    if (instances.size_bytes() > UINT_MAX) {
        throw std::length_error("D3D12 rectangle batch exceeds the vertex view limit");
    }
    const auto desc   = BufferDescription(instances.size_bytes());
    const auto upload = slot_->Upload(device_, desc.Width, 16);
    std::memcpy(upload.data_, instances.data(), instances.size_bytes());
    const D3D12_VERTEX_BUFFER_VIEW vertices{
        upload.Address(), UINT(desc.Width), sizeof(CanvasInstance)};
    const auto rtv = target.colors_->GetCPUDescriptorHandleForHeapStart();
    Transition(
        list, target.color_.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    SetRegion(list, Full(target.size_), pass.clip_, target.size_);
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    list->IASetVertexBuffers(0, 1, &vertices);
    BindPipeline(
        {.program_ = Program::CANVAS,
         .format_  = target.format_,
         .blend_   = BlendKey(MaterialBlendMode::NORMAL)});
    list->DrawInstanced(4, UINT(pass.count_), 0, 0);
    Transition(
        list, target.color_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON);
}

/**
 * @brief Stage a full-image descriptor once, or expose one mip to an optical filter.
 * @param image View or material resource whose lifetime is tied to the frame slot.
 * @param root Native shader table to bind.
 * @param format Typed view format for depth or UNKNOWN for ordinary color.
 * @param mip Single mip to expose. The ordinary descriptor exposes all usable levels.
 */
void Encoder::BindImage(
    ID3D12Resource*     image,
    UINT                root,
    DXGI_FORMAT         format,
    std::optional<UINT> mip) {
    const auto [index, created] = [&] {
        if (mip) {
            return std::pair{next_image_, true};
        }
        const auto [entry, inserted] = image_slots_.try_emplace(image, next_image_);
        return std::pair{entry->second, inserted};
    }();
    const auto offset = index * descriptor_step_;
    if (created) {
        if (next_image_ >= slot_->image_capacity_) {
            throw std::length_error("D3D12 frame exceeded its reserved image descriptors");
        }
        auto cpu = slot_->image_cpu_;
        cpu.ptr += offset;
        D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format                    = format;
        desc.ViewDimension             = D3D12_SRV_DIMENSION_TEXTURE2D;
        desc.Shader4ComponentMapping   = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Texture2D.MostDetailedMip = mip.value_or(0);
        desc.Texture2D.MipLevels       = 1;
        device_->CreateShaderResourceView(
            image, format == DXGI_FORMAT_UNKNOWN ? nullptr : &desc, cpu);
        ++next_image_;
    }
    auto gpu = slot_->image_gpu_;
    gpu.ptr += offset;
    BindDescriptorTable(root, gpu);
}

/**
 * @brief Write the core and volume lighting descriptors once per unique image tuple.
 * @param maps Immutable material maps whose shared image owns every sampled resource.
 */
void Encoder::BindCoreImages(const LitMaps& maps) {
    const auto [entry, created] = core_images_.try_emplace(CoreImages(maps), next_image_);
    auto gpu                    = slot_->image_gpu_;
    gpu.ptr += entry->second * descriptor_step_;
    if (created) {
        /*
         * Reserve the complete range before writing it. A typed null SRV initializes
         * an unused slot as required by tier 1, without a fallback image allocation.
         */
        if (slot_->image_capacity_ - next_image_ < LitMaterial::descriptor_count_) {
            throw std::length_error("D3D12 frame exceeded its reserved surface descriptors");
        }
        auto cpu = slot_->image_cpu_;
        cpu.ptr += next_image_ * descriptor_step_;
        next_image_ += LitMaterial::descriptor_count_;
        constexpr D3D12_SHADER_RESOURCE_VIEW_DESC nullImage{
            .Format                  = DXGI_FORMAT_R8G8B8A8_UNORM,
            .ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D,
            .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING,
            .Texture2D               = {.MipLevels = 1}};
        for (unsigned slot = 0; slot < maps.size(); ++slot) {
            const auto* map    = maps[slot];
            auto*       native = map && *map ? textures_.Get(*map, *slot_) : nullptr;
            device_->CreateShaderResourceView(native, native ? nullptr : &nullImage, cpu);
            cpu.ptr += descriptor_step_;
        }
        WriteRectAreaDescriptor(cpu);
    }
    BindDescriptorTable(kCoreImagesRoot, gpu);
}

/**
 * @brief Sample premultiplied source color and preserve untouched pixels outside the clip.
 * @param source Shader-readable input.
 * @param target Renderable destination.
 * @param viewport Full placement, including clipped portions.
 * @param clip Visible region of the destination.
 * @param program Composition or output shader.
 * @param blend Blend with destination color when requested.
 * @param controls Native parameter rows read by the chosen pixel shader.
 * @param clear Optional straight-alpha clear color.
 * @param inputs Additional frame targets in binding order. Null selects the authored image.
 * @param texture Immutable authored image used for an overlay or wipe.
 */
void Encoder::DrawImage(
    Target&                               source,
    Target&                               target,
    const PixelRect&                      viewport,
    const PixelRect&                      clip,
    Program                               program,
    unsigned                              blend,
    std::span<const float>                controls,
    const Color*                          clear,
    std::span<Target* const>              inputs,
    const std::shared_ptr<const Texture>& texture) {
    std::array<ImageInput, std::size(kImageInputRoots)> bindings{};
    bindings.front() = {source.color_.Get()};
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        const auto* input   = inputs[index];
        bindings[index + 1] = input
                                  ? ImageInput{input->color_.Get()}
                                  : ImageInput{textures_.Get(texture, *slot_), kMaterialImageState};
    }
    DrawFullscreen(
        target,
        viewport,
        clip,
        program,
        blend,
        controls,
        std::span{bindings}.first(inputs.size() + 1),
        clear,
        texture ? texture->Sampling() : TextureSampling{});
}

/**
 * @brief Issue one native target binding and one barrier pair for an ordered layer run.
 * @param target Parent attachment produced or updated by every layer.
 * @param passes Consecutive composites with no intervening writes to their sources.
 */
void Encoder::DrawComposites(Target& target, std::span<const FramePass> passes) {
    auto* list        = slot_->list_.Get();
    auto* destination = target.color_.Get();
    auto& barriers    = composite_barriers_;
    barriers.clear();
    barriers.push_back({
        .Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
        .Transition = {
                       destination, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                       D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET}
    });

    /*
     * Every layer only samples its source. Transition all of them together, and
     * reject feedback before recording any command for this destination.
     */
    for (const auto& entry : passes) {
        const auto& layer  = std::get<CompositePass>(entry);
        auto*       source = active_targets_[layer.source_]->color_.Get();
        if (source == destination) {
            throw std::logic_error("D3D12 composite cannot sample its destination color");
        }
        barriers.push_back({
            .Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition = {
                           source, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                           D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE}
        });
    }

    /*
     * Source aliases need one barrier even when several layers sample them.
     * Sorting transitions leaves the actual blending order untouched.
     */
    const auto resource = [](const auto& barrier) { return barrier.Transition.pResource; };
    auto       reads    = std::span{barriers}.subspan(1);
    std::ranges::sort(reads, {}, resource);
    const auto redundant = std::ranges::unique(reads, {}, resource);
    barriers.resize(static_cast<std::size_t>(redundant.begin() - reads.begin()) + 1);

    const auto rtv = target.ColorView(device_, 0);
    list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    /*
     * Keep each layer's clear, crop and blend state. In particular, viewport
     * clipping must not stretch the sampled portion of a partially visible View.
     */
    for (const auto& entry : passes) {
        const auto& layer = std::get<CompositePass>(entry);
        if (layer.clear_) {
            Clear(list, rtv, *layer.clear_);
        }
        BindImage(active_targets_[layer.source_]->color_.Get());
        SetRegion(list, layer.destination_, layer.clip_, target.size_);
        BindPipeline(
            {.program_ = Program::COMPOSITE,
             .format_  = target.format_,
             .blend_   = BlendKey(
                 layer.accumulate_ ? MaterialBlendMode::ADDITIVE : MaterialBlendMode::NORMAL)});
        const float controls[]{
            layer.grayscale_, layer.opacity_, layer.film_offset_[0], layer.film_offset_[1]};
        SetColor(list, controls);
        list->DrawInstanced(3, 1, 0, 0);
    }
    RestoreFullscreen(list, barriers);
}

/**
 * @brief Bind shared fullscreen geometry, attachments and inputs for either root layout.
 * @param target Output attachment.
 * @param viewport Placement of the full image.
 * @param clip Visible part of the fullscreen draw.
 * @param inputs Textures prepared for this frame.
 * @param roots Shader tables in the current root layout.
 * @param barriers Storage for transitions, including the destination.
 * @param clear Optional straight-alpha clear color.
 * @return Applied transitions in caller storage.
 */
std::span<D3D12_RESOURCE_BARRIER> Encoder::BeginFullscreen(
    Target&                           target,
    const PixelRect&                  viewport,
    const PixelRect&                  clip,
    std::span<const ImageInput>       inputs,
    std::span<const UINT>             roots,
    std::span<D3D12_RESOURCE_BARRIER> barriers,
    const Color*                      clear) {
    auto*      list   = slot_->list_.Get();
    const auto append = [&](UINT                  index,
                            ID3D12Resource*       resource,
                            D3D12_RESOURCE_STATES before,
                            D3D12_RESOURCE_STATES after) {
        auto& barrier      = barriers[index];
        barrier.Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    };
    append(0, target.color_.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
    UINT barrierCount = 1;
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        const auto& input = inputs[index];
        if (input.resource_ == target.color_.Get()) {
            throw std::logic_error("D3D12 fullscreen pass cannot sample its destination color");
        }
        BindImage(input.resource_, roots[index], input.format_);

        /*
         * An authored image already has shader-read state. A reused attachment
         * may occupy several bindings, but only its first use needs a barrier.
         */
        if ((input.state_ & D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) == 0 &&
            std::ranges::none_of(inputs.first(index), [&](const ImageInput& previous) {
                return previous.resource_ == input.resource_;
            })) {
            append(
                barrierCount++,
                input.resource_,
                input.state_,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
    }
    const auto rtv = target.colors_->GetCPUDescriptorHandleForHeapStart();
    list->ResourceBarrier(barrierCount, barriers.data());
    if (clear) {
        Clear(list, rtv, *clear);
    }
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    SetRegion(list, viewport, clip, target.size_);
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    return barriers.first(barrierCount);
}

/**
 * @brief Bind GPU images, record a fullscreen triangle, and restore every attachment state.
 * @param target Destination attachment.
 * @param viewport Placement before clipping.
 * @param clip Visible output rectangle.
 * @param program Native fullscreen pipeline selector.
 * @param blend Fixed-function blend mode.
 * @param controls Numeric constants in native register order.
 * @param inputs Color, depth, or authored textures kept alive by the current slot.
 * @param clear Optional straight-alpha initial color.
 * @param sampling Independently configured sampler for authored inputs.
 */
void Encoder::DrawFullscreen(
    Target&                     target,
    const PixelRect&            viewport,
    const PixelRect&            clip,
    Program                     program,
    unsigned                    blend,
    std::span<const float>      controls,
    std::span<const ImageInput> inputs,
    const Color*                clear,
    const TextureSampling&      sampling) {
    auto* list = slot_->list_.Get();
    if (program == Program::COLOR_EFFECT || program == Program::TRANSITION ||
        program == Program::OUTLINE) {
        BindDescriptorTable(2, textures_.Sampler(sampling));
    }
    std::array<D3D12_RESOURCE_BARRIER, std::size(kImageInputRoots) + 1> barriers{};
    const auto                                                          transitions =
        BeginFullscreen(target, viewport, clip, inputs, kImageInputRoots, barriers, clear);
    BindPipeline(
        {.program_ = program,
         .format_  = target.format_,
         .blend_   = BlendKey(static_cast<MaterialBlendMode>(blend))});
    if (controls.size() > kDrawRootWords) {
        /*
         * Halftone and geometry effects have larger blocks for grids or projections.
         * Reuse the draw CBV and preserve the existing root-signature budget.
         */
        const auto upload = slot_->Upload(
            device_, controls.size_bytes(), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
        std::memcpy(upload.data_, controls.data(), controls.size_bytes());
        list->SetGraphicsRootConstantBufferView(4, upload.Address());
    } else if (!controls.empty()) {
        /*
         * Fit small blocks in the two registers after the unused mesh transform.
         * Bloom and outline constants occupy the beginning of b0.
         */
        const UINT constantsOffset = controls.size() > 8 ? 0u : 16u;
        list->SetGraphicsRoot32BitConstants(
            0, UINT(controls.size()), controls.data(), constantsOffset);
    }
    list->DrawInstanced(3, 1, 0, 0);
    RestoreFullscreen(list, transitions);
}

/**
 * @brief Run an application shader with dynamic controls and up to three authored textures.
 * @param source GPU-resident input shared by all omitted auxiliary slots.
 * @param target Distinct pass output from the frame graph.
 * @param pass Authored samplers, parameters and optional tone-mapping exposure.
 */
void Encoder::DrawCustom(Target& source, Target& target, const ShaderPass& pass) {
    using Bindings                                             = CustomPipelines;
    auto*                                                 list = slot_->list_.Get();
    std::array<ImageInput, Bindings::image_roots_.size()> inputs;
    inputs.fill({source.color_.Get()});

    /*
     * Resolve each auxiliary independently. Descriptors can alias across slots while
     * filtering and wrap state are still selected from the corresponding texture view.
     */
    for (std::size_t index = 0; index < Bindings::sampler_roots_.size(); ++index) {
        const auto& texture = pass.options_->textures_[index];
        if (texture) {
            inputs[index + 1] = {textures_.Get(texture, *slot_), kMaterialImageState};
        }
        BindDescriptorTable(
            Bindings::sampler_roots_[index],
            textures_.Sampler(texture ? texture->Sampling() : TextureSampling{}));
    }

    /*
     * Unlike built-in filters, an authored shader may discard pixels. Clear the
     * reused attachment so transparent holes cannot reveal earlier stack contents.
     */
    constexpr Color kTransparent{0, 0, 0, 0};
    const auto      viewport = Full(target.size_);
    std::array<D3D12_RESOURCE_BARRIER, Bindings::image_roots_.size() + 1> barriers{};
    const auto transitions = BeginFullscreen(
        target, viewport, viewport, inputs, Bindings::image_roots_, barriers, &kTransparent);
    const auto controls = pass.Controls(source.size_);
    list->SetGraphicsRoot32BitConstants(
        Bindings::controls_root_, static_cast<UINT>(controls.size()), controls.data(), 0);
    list->DrawInstanced(3, 1, 0, 0);
    RestoreFullscreen(list, transitions);
}

}  // namespace XOS::Nerion::Detail::D3D
