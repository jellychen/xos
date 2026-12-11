/**
 * @file encoder.cc
 * @brief Translate ordered compositor commands to native barriers, draws, resolves and copies.
 */

#include "encoder.h"
#include "lit-material.h"
#include "root-bindings.h"
#include "substrate-material.h"
#include "../../../postprocess/pass/color-controls.h"
#include "../../../postprocess/pass/smaa-lookup.h"
#include "../../../scene/ibl/specular-integration.h"
#include "../../clip-shift.h"
#include "../../morph-deltas.h"
#include "../../point-uniforms.h"
#include "../../shadow-draw.h"
#include "../../texture-uv.h"
#include "../../vertex-bytes.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <glm/gtc/matrix_inverse.hpp>
#include <set>
#include <unordered_set>

namespace XOS::Nerion::Detail::D3D {
namespace {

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
 * @brief Root tables shared by fullscreen stages and later scene draws, in input order.
 */
constexpr UINT kImageInputRoots[]{1, 3, kEnvironmentRoot, kShadowTextureRoot, kBackdropRoot};
static_assert(std::size(kImageInputRoots) == UnrealBloomOptions::level_count_);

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
 * @return Number of sampled-image descriptors needed by the list.
 */
UINT Encoder::CheckPlan(const Frame& frame) try {
    custom_passes_.clear();
    if (!frame.skia_.empty()) {
        throw std::runtime_error("D3D12 does not yet implement SkiaView");
    }
    UINT                                images       = 0;
    bool                                usesLighting = false;
    std::unordered_set<const Texture*>  materialImages;
    std::set<CoreImageKey>              coreImages;
    std::unordered_set<const ColorLut*> lookups;
    bool                                usesSmaaLookup = false;
    /*
     * A unique material contributes at most one descriptor for its packed or native
     * data image. Identical underlying images can still share that slot during encoding.
     */
    std::unordered_set<const MeshMaterial*> substrateImages;
    for (const auto& pass : frame.passes_) {
        if (const auto* scene = std::get_if<DrawPass>(&pass)) {
            const auto& light = frame.lighting_[scene->lighting_];
            if (scene->environment_target_ || scene->screen_lighting_ ||
                (light.environment_.w < 0 ? -light.environment_.w - 1 : light.environment_.w) !=
                    0) {
                throw std::runtime_error(
                    "D3D12 does not yet implement live environment captures, area lights, "
                    "or screen-space lighting");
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
                    if ((caster.geometry_->Topology() != PrimitiveTopology::TRIANGLES &&
                         !caster.geometry_->IsLine()) ||
                        depth.displacement_map_ || depth.alpha_map_) {
                        throw std::runtime_error(
                            "D3D12 shadow caster requests an unsupported depth path");
                    }
                    if (depth.alpha_mask_) {
                        const auto& map = caster.Material().map_;
                        materialImages.insert(
                            Texture::ImageSource(map ? map : SpecularIntegration()).get());
                    }
                }
            }
            if (scene->environment_) {
                materialImages.insert(Texture::ImageSource(scene->environment_).get());
            }
            for (std::size_t i = scene->first_; i < scene->first_ + scene->count_; ++i) {
                const auto& draw     = frame.draws_[i];
                const auto& material = draw.Material();
                if (draw.environment_background_) {
                    const auto& sky = material.EnvironmentAtlas();
                    if (!sky || draw.cube_target_) {
                        throw std::runtime_error(
                            "D3D12 sky requires an uploaded environment atlas");
                    }
                    materialImages.insert(Texture::ImageSource(sky).get());
                    continue;
                }
                const auto blend = material.RasterBlendMode();
                if (const auto* normal = material.Normal()) {
                    if (normal->bump_map_ || normal->displacement_map_) {
                        throw std::runtime_error(
                            "D3D12 does not yet implement normal material height maps");
                    }
                    if (normal->normal_map_) {
                        materialImages.insert(Texture::ImageSource(normal->normal_map_).get());
                    }
                } else if (UsesLighting(material) && !material.Shadow()) {
                    usesLighting    = true;
                    const auto maps = SurfaceMaps(material);
                    coreImages.insert(CoreImages(maps));
                    if (const auto* standard = material.Standard();
                        HasSubstrate(standard) &&
                        ((MaterialDataLayout::UsesFilm(*standard) &&
                          (standard->iridescence_map_ || standard->iridescence_thickness_map_)) ||
                         (MaterialDataLayout::UsesSheen(*standard) &&
                          (standard->sheen_color_map_ || standard->sheen_roughness_map_)))) {
                        substrateImages.insert(&material);
                    }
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
                const bool wide = !draw.geometry_->WideLineSegments().empty();
                if ((!wide && draw.geometry_->Topology() != PrimitiveTopology::TRIANGLES &&
                     !draw.geometry_->IsLine() && draw.geometry_->PointVertices().empty() &&
                     draw.geometry_->GaussianInstances().empty()) ||
                    material.polygon_offset_ || draw.reflection_ ||
                    (material.alpha_hash_ && material.UsesSurfaceShader() &&
                     !material.Standard() && !material.Phong() && !material.Lambert()) ||
                    (blend != MaterialBlendMode::NONE && blend != MaterialBlendMode::NORMAL &&
                     blend != MaterialBlendMode::ADDITIVE)) {
                    throw std::runtime_error(
                        "D3D12 draw requests a material or primitive path that is not implemented");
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
            images += 2u + unsigned(normals != occlusion->source_) +
                      unsigned(selection != normals && selection != occlusion->source_);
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
            const auto format = frame.targets_[custom->target_].hdr_
                                    ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                    : DXGI_FORMAT_R8G8B8A8_UNORM;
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
        } else if (
            !std::holds_alternative<ClearPass>(pass) && !std::holds_alternative<CanvasPass>(pass) &&
            !std::holds_alternative<CopyColorPass>(pass)) {
            throw std::runtime_error(
                "D3D12 frame requests a post-processing pass that is not implemented");
        }
    }
    const auto required = materialImages.size() + lookups.size() + images + unsigned(usesLighting) +
                          coreImages.size() * LitMaterial::map_count_ + substrateImages.size() +
                          unsigned(usesSmaaLookup);
    if (required > D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1) {
        throw std::length_error("D3D12 frame exceeded the shader-visible descriptor budget");
    }
    return static_cast<UINT>(required);
} catch (...) {
    custom_passes_.clear();
    custom_pipelines_.Trim();
    throw;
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
 * @param geometry Immutable indexed or nonindexed native geometry.
 * @return Topology understood by the input assembler.
 */
D3D_PRIMITIVE_TOPOLOGY MeshTopology(const Geometry& geometry) noexcept {
    return geometry.UsesLineStrip() ? D3D_PRIMITIVE_TOPOLOGY_LINESTRIP
           : geometry.IsLine()      ? D3D_PRIMITIVE_TOPOLOGY_LINELIST
                                    : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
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
 * @return Frame output image when requested, otherwise nullptr.
 */
Target* Encoder::Record(const Frame& frame, FrameSlot& slot, UINT images, bool resolve) {
    slot_            = &slot;
    bound_topology_  = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
    palette_source_  = nullptr;
    morph_source_    = nullptr;
    resident_shadow_ = nullptr;
    next_image_      = 0;
    image_slots_.clear();
    core_images_.clear();
    raster_blocks_.clear();
    material_data_.Collect();
    textures_.Collect();
    std::erase_if(retained_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(geometries_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(wide_line_endpoints_, [](const auto& entry) { return entry.first.expired(); });
    active_targets_.assign(frame.targets_.size(), nullptr);
    transient_.resize(frame.targets_.size());

    /*
     * Slot-local descriptor heaps only grow when a larger frame actually samples more images.
     */
    auto* list = slot.list_.Get();
    if (slot.image_capacity_ < images) {
        const auto capacity = std::min(
            std::bit_ceil(images), UINT(D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1));
        slot.images_ =
            DescriptorHeap(device_, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, capacity, true);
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
    for (const auto& entry : frame.passes_) {
        if (const auto* custom = std::get_if<ShaderPass>(&entry)) {
            /*
             * Only switch layouts at the boundaries of consecutive authored passes.
             * Keep the prepared PSO alive in the recording slot past cache eviction.
             */
            auto* native = custom_passes_[customIndex++];
            if (!lastCustom) {
                list->SetGraphicsRootSignature(custom_pipelines_.Root());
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
            if (source.size_ != target.size_ || source.format_ != target.format_) {
                throw std::runtime_error("D3D12 copy requires matching attachment layouts");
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
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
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
            const float controls[]{composite->grayscale_, composite->opacity_, 0, 0};
            DrawImage(
                get(composite->source_),
                get(composite->target_),
                composite->destination_,
                composite->clip_,
                Program::COMPOSITE,
                composite->accumulate_ ? 2u : 1u,
                controls,
                composite->clear_ ? &*composite->clear_ : nullptr);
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
            const std::array inputs{
                ImageInput{get(occlusion->source_).color_.Get()},
                depthInput(occlusion->depth_),
                ImageInput{get(normals).color_.Get()},
                ImageInput{get(selection).color_.Get()}};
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
                std::array<ImageInput, std::size(kImageInputRoots)> inputs{};
                for (std::size_t binding = 0; binding < inputs.size(); ++binding) {
                    inputs[binding] = {get(outline->inputs_[binding]).color_.Get()};
                }
                if (outline->pattern_) {
                    inputs.back() = {
                        textures_.Get(outline->pattern_, slot),
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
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
 * @brief Discard cache entries whose transfer list may never reach the native queue.
 */
void Encoder::Cancel() noexcept {
    geometries_.clear();
    wide_line_endpoints_.clear();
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
    bound_raster_block_ = 0;
    bound_pipeline_.reset();
}

/**
 * @brief Reuse the current native PSO through all compatible packets.
 * @param key Material-independent shader and raster choices.
 */
void Encoder::BindPipeline(const PipelineKey& key) {
    const auto canonical = key.Canonical();
    const auto id        = canonical.Id();
    if (bound_pipeline_ != id) {
        auto* pipeline = pipelines_.Get(canonical);
        slot_->references_.emplace_back(pipeline);
        slot_->list_->SetPipelineState(pipeline);
        bound_pipeline_ = id;
    }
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
const MeshBuffer& Encoder::UploadGeometry(const std::shared_ptr<const Geometry>& geometry) {
    auto [entry, added] = geometries_.try_emplace(geometry);
    auto& gpu           = entry->second;
    if (added) {
        const auto vertices = VertexBytes(*geometry);
        const auto indices  = std::as_bytes(geometry->Indices());
        const auto colors   = std::as_bytes(geometry->Colors());
        const bool points   = !geometry->PointVertices().empty();
        const bool packed   = points || !geometry->GaussianInstances().empty() ||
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
        slot_->list_->CopyBufferRegion(
            gpu.resource_.Get(), 0, upload.resource_, upload.offset_, desc.Width);
        Transition(
            slot_->list_.Get(),
            gpu.resource_.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER |
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    slot_->references_.emplace_back(gpu.resource_);
    return gpu;
}

/**
 * @brief Bind a full geometry snapshot for beauty or depth-only rasterization.
 * @param snapshot Geometry whose content stays live through encoding.
 * @return Loaded native allocation.
 */
const MeshBuffer& Encoder::BindGeometry(const std::shared_ptr<const Geometry>& snapshot) {
    const auto& geometry = *snapshot;
    const auto& native   = UploadGeometry(snapshot);
    auto*       list     = slot_->list_.Get();
    const auto  address  = native.resource_->GetGPUVirtualAddress();
    const auto  bytes    = geometry.Vertices().size_bytes();
    if (bytes > UINT_MAX || geometry.Indices().size_bytes() > UINT_MAX) {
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

    const D3D12_INDEX_BUFFER_VIEW index{
        address + bytes, UINT(geometry.Indices().size_bytes()), DXGI_FORMAT_R32_UINT};
    list->IASetVertexBuffers(0, 3, vertex);
    if (!geometry.Indices().empty()) {
        list->IASetIndexBuffer(&index);
    }
    return native;
}

/**
 * @brief Use the original indices for mesh and line draws and append just a sliced loop's new edge.
 * @param draw Current packet with its original geometry and range.
 * @param mesh Snapshot already bound for this geometry.
 * @param range Native vertex or index interval.
 */
void Encoder::DrawGeometryRange(const Draw& draw, const MeshBuffer& mesh, DrawRange range) {
    auto*       list     = slot_->list_.Get();
    const auto& geometry = *draw.geometry_;
    if (geometry.Indices().empty()) {
        list->DrawInstanced(UINT(range.count_), 1, UINT(range.first_), 0);
    } else {
        list->DrawIndexedInstanced(UINT(range.count_), 1, UINT(range.first_), 0, 0);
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
        list->DrawIndexedInstanced(2, 1, 0, 0, 0);

        /*
         * Adjacent packets can continue to use the already cached geometry binding.
         */
        const D3D12_INDEX_BUFFER_VIEW original{
            mesh.resource_->GetGPUVirtualAddress() + geometry.Vertices().size_bytes(),
            UINT(geometry.Indices().size_bytes()),
            DXGI_FORMAT_R32_UINT};
        list->IASetIndexBuffer(&original);
    }
}

/**
 * @brief Expand visible points on the GPU and keep the point attributes reusable across frames.
 * @param frame Per-View lighting, clipping and draw storage.
 * @param pass Current scene pass, including physical scale and clip displacement.
 * @param draw Point geometry, material and optional active Morph.
 * @param target Color and depth extent for the expanded sprite.
 */
void Encoder::DrawPoints(
    const Frame&    frame,
    const DrawPass& pass,
    const Draw&     draw,
    const Target&   target) {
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
    const auto  blend    = material.RasterBlendMode();
    const bool  morphed  = !draw.Morph().empty();
    const bool  mapped   = map || alphaMap;
    const float diameter = NativePointDiameter(
        draw, pass, target.size_, target.samples_ > 1, light.eye_direction_.w > 0, {});
    const bool native     = diameter > 0;
    auto*      list       = slot_->list_.Get();
    const auto parameters = MakePointUniforms(draw, pass, target.size_, light, diameter);
    const auto data       = slot_->Upload(device_, sizeof(parameters), 256);
    std::memcpy(data.data_, &parameters, sizeof(parameters));
    list->SetGraphicsRootConstantBufferView(4, data.Address());
    BindRasterMaterial(frame, PackTextureUv({}, false), draw.raster_material_);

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
        list->SetGraphicsRootDescriptorTable(
            2, textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
        list->SetGraphicsRootDescriptorTable(
            kClearcoatSamplerRoot,
            textures_.Sampler(alphaMap ? alphaMap->Sampling() : TextureSampling{}));
    }
    BindTopology(native ? D3D_PRIMITIVE_TOPOLOGY_POINTLIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    BindPipeline(
        {.program_     = mapped ? Program::POINT_MAPPED : Program::POINT,
         .format_      = target.format_,
         .samples_     = target.samples_,
         .blend_       = blend == MaterialBlendMode::ADDITIVE
                             ? 2u
                             : unsigned(blend == MaterialBlendMode::NORMAL),
         .compare_     = material.depth_func_,
         .depth_test_  = material.depth_test_,
         .depth_write_ = draw.DepthWrite(),
         .color_write_ = material.color_write_,
         .deformed_    = morphed,
         .topology_        = native ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT
                                   : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
         .alpha_coverage_ = draw.AlphaToCoverage()});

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
         .blend_       = 1,
         .compare_     = material.depth_func_,
         .depth_test_  = material.depth_test_,
         .depth_write_ = draw.DepthWrite(),
         .color_write_ = material.color_write_});
    list->DrawInstanced(4, UINT(splats.size()), 0, 0);
}

/**
 * @brief Reuse the active pose allocation across adjacent packets sharing the same palette.
 * @param draw Packet with immutable joint and Morph values.
 * @param mesh GPU-local original geometry streams.
 */
void Encoder::BindPose(const Draw& draw, const MeshBuffer& mesh) {
    const auto palette = draw.Palette();
    const auto morph   = draw.Morph();
    auto*      list    = slot_->list_.Get();
    const auto address = mesh.resource_->GetGPUVirtualAddress();
    if (!palette.empty() && palette.data() != palette_source_) {
        const auto upload = slot_->Upload(device_, palette.size_bytes(), 16);
        std::memcpy(upload.data_, palette.data(), palette.size_bytes());
        palette_address_ = upload.Address();
        palette_source_  = palette.data();
    }
    if (!morph.empty() && morph.data() != morph_source_) {
        const auto upload = slot_->Upload(device_, morph.size_bytes(), 16);
        std::memcpy(upload.data_, morph.data(), morph.size_bytes());
        morph_address_ = upload.Address();
        morph_source_  = morph.data();
    }
    list->SetGraphicsRootShaderResourceView(6, address + (palette.empty() ? 0 : mesh.skin_offset_));
    list->SetGraphicsRootShaderResourceView(7, palette.empty() ? address : palette_address_);
    list->SetGraphicsRootShaderResourceView(8, morph.empty() ? address : morph_address_);
    list->SetGraphicsRootShaderResourceView(9, address + (morph.empty() ? 0 : mesh.morph_offset_));
}

/**
 * @brief Reuse an exact coordinate, coverage and clipping block across draws.
 * @param frame Submission that owns the coverage policy and projected local planes.
 * @param coordinates Two float4 rows matching the vertex and fragment constant buffer.
 * @param raster Local clipping record used below the coordinate rows, or zero.
 */
void Encoder::BindRasterMaterial(
    const Frame&     frame,
    const TextureUv& coordinates,
    unsigned         raster) {
    /*
     * Compare bits so a user-authored nonfinite UV cannot invalidate the cache ordering.
     */
    std::array<std::uint32_t, 9> key{};
    static_assert(sizeof(TextureUv) == 8 * sizeof(std::uint32_t));
    std::memcpy(key.data(), coordinates.data(), sizeof(coordinates));
    key.back()                  = raster;
    const auto [entry, created] = raster_blocks_.try_emplace(key);
    if (created) {
        const auto& state = frame.RasterState(raster);
        const auto& planes = state.clipping_;
        const auto  offset = sizeof(coordinates) + sizeof(state.coverage_);
        const auto  upload = slot_->Upload(device_, offset + sizeof(planes), 256);
        std::memcpy(upload.data_, coordinates.data(), sizeof(coordinates));
        std::memcpy(upload.data_ + sizeof(coordinates), &state.coverage_, sizeof(state.coverage_));
        /*
         * Unclipped draws read only the plane count. Copy the equations and viewport
         * offset only when the current camera or light face uses them.
         */
        const auto clipBytes = planes.viewport_.z != 0 ? sizeof(planes) : sizeof(planes.viewport_);
        std::memcpy(upload.data_ + offset, &planes, clipBytes);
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
    const Geometry*   previous    = nullptr;
    const MeshBuffer* mesh        = nullptr;
    unsigned          currentFace = plan.faces_;
    for (std::size_t caster = 0; caster < plan.casters_.size(); ++caster) {
        const auto& draw     = frame.draws_[plan.casters_[caster]];
        const auto& geometry = *draw.geometry_;
        const auto  range    = draw.NativeRange();
        if (!range.count_ || geometry.Vertices().empty()) {
            continue;
        }
        BindTopology(MeshTopology(geometry));
        if (previous != &geometry) {
            mesh     = &BindGeometry(draw.geometry_);
            previous = &geometry;
        }
        const ShadowDraw state{draw};
        const auto       palette  = draw.Palette();
        const auto       morph    = draw.Morph();
        const bool       deformed = !palette.empty() || !morph.empty();
        if (deformed) {
            BindPose(draw, *mesh);
        }
        const float coverage[]{
            state.coverage_.y,
            float(!geometry.Colors().empty()),
            float(!palette.empty()),
            float(morph.size())};
        list->SetGraphicsRoot32BitConstants(0, 4, coverage, kCoverageWord);
        const bool clipped = plan.Clipping(caster) != 0;
        auto       uv      = defaultUv;
        if (state.alpha_mask_) {
            const auto& map = draw.Material().map_;
            uv              = PackTextureUv(map, !geometry.SecondaryUvs().empty());
            const float tint[]{0, 0, float(bool(map)), state.coverage_.x};
            SetColor(list, tint);
            BindImage(textures_.Get(map ? map : SpecularIntegration(), *slot_));
            list->SetGraphicsRootDescriptorTable(
                2, textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
        }
        if (!clipped && state.alpha_mask_) {
            BindRasterMaterial(frame, uv);
        }
        BindPipeline(
            {.program_     = state.alpha_mask_ ? Program::SHADOW_MASK
                             : clipped         ? Program::SHADOW_CLIP
                                               : Program::SHADOW,
             .format_      = DXGI_FORMAT_UNKNOWN,
             .side_        = state.side_,
             .depth_test_  = true,
             .depth_write_ = true,
             .color_write_ = false,
             .wireframe_   = draw.Wireframe(),
             .mirrored_    = state.mirrored_,
             .deformed_    = deformed,
             .topology_    = geometry.IsLine() ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE
                                               : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE});
        plan.ForEachCasterFace(caster, [&](unsigned face, bool) {
            if (clipped) {
                /*
                 * The shared plan has already projected local planes for this light face.
                 */
                BindRasterMaterial(frame, uv, plan.Clipping(caster, face));
            }
            if (face != currentFace) {
                const auto tile = plan.Tile(face);
                SetRegion(list, tile, tile, size);
                currentFace = face;
            }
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
    const auto dsv        = target.depths_->GetCPUDescriptorHandleForHeapStart();
    const auto beginRange = [&] {
        if (!multisample) {
            Transition(
                list,
                target.color_.Get(),
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                0);
        }
        list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        SetRegion(list, Full(target.size_), pass.clip_, target.size_);
    };
    const auto finishRange = [&] {
        /*
         * Resolving color leaves the multisampled attachment and depth intact for glass
         * and blended draws. Only normal scene color needs to return to COMMON here.
         */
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
    list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
    const auto&         viewLighting    = frame.lighting_[pass.lighting_];
    const Geometry*     bound           = nullptr;
    bool                rasterBound     = false;
    bool                lightingBound   = false;
    bool                normalViewBound = false;
    const MeshBuffer*   meshBuffer      = nullptr;
    const MeshMaterial* lastMap         = nullptr;
    const MeshMaterial* lastLitMaterial = nullptr;
    /*
     * Consecutive packets with the same surface reuse the layout along with the
     * image and sampler bindings. Per-instance UV fallback is resolved separately.
     */
    std::optional<MaterialDataLayout> substrate;
    bool                              lastSecondary = false;
    unsigned                          lastRaster    = 0;
    ID3D12Resource*                   integration   = nullptr;
    const auto                        bindRaster    = [&](bool normalView = false) {
        if (!rasterBound || (normalView && !normalViewBound && !lightingBound)) {
            /*
             * Sky and unlit meshes read the raster prefix. Normal materials additionally
             * read the view matrix, and the forward path still owns its light resources.
             */
            const auto bytes = normalView ? offsetof(SceneLighting, world_to_view_) + sizeof(Matrix)
                                                                    : sizeof(viewLighting.raster_);
            const auto raster = slot_->Upload(device_, bytes, 256);
            std::memcpy(raster.data_, &viewLighting, bytes);
            list->SetGraphicsRootConstantBufferView(5, raster.Address());
            rasterBound     = true;
            normalViewBound = normalView;
        }
    };
    for (std::size_t i = pass.first_; i < pass.first_ + pass.count_; ++i) {
        if (pass.transmission_start_ == i && !backdropImage) {
            /*
             * Refraction must read the opaque range, including MSAA coverage, before glass
             * overwrites scene color. Preserve the depth buffer and resume the same target.
             */
            const bool directResolve = multisample && pass.clip_ == Full(target.size_);
            if (!directResolve) {
                finishRange();
            }
            bindBackdrop(CaptureBackdrop(target, pass.clip_, false, directResolve));
            beginRange();
            lastMap = nullptr;
        }
        const auto& draw            = frame.draws_[i];
        const auto& material        = draw.Material();
        const bool  captureBackface = pass.CapturesBackfacesAt(i);
        if (captureBackface && !draw.CapturesTransmissionBackface()) {
            continue;
        }
        const auto& geometry = *draw.geometry_;
        const auto  range    = draw.NativeRange();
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
            DrawPoints(frame, pass, draw, target);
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
        BindTopology(MeshTopology(geometry));
        if (draw.environment_background_) {
            bindRaster();
            /*
             * Reconstruct the same back-projected lookup ray without drawing the six cube
             * faces. The projection already includes the View clip scale and jitter.
             */
            const auto& atlas    = material.EnvironmentAtlas();
            const float rotation = material.unlit_.environment_.env_map_rotation_.y_;
            const float sky[]{
                material.color_.r_,
                std::cos(rotation),
                std::sin(rotation),
                float(atlas->IsRgba16f())};
            const auto      projected    = ShiftClip(draw.transform_, pass.clip_shift_);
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
            list->SetGraphicsRoot32BitConstants(0, 16, &ray, 0);
            SetColor(list, sky);
            const auto  size = atlas->GetImage().size_;
            const float sampling[]{
                draw.background_blurriness_, float(size.width_), float(size.height_), 0};
            list->SetGraphicsRoot32BitConstants(0, 4, sampling, kCoverageWord);
            BindImage(textures_.Get(atlas, *slot_), kEnvironmentRoot);
            BindPipeline(
                {.program_ = Program::SKY, .format_ = target.format_, .samples_ = target.samples_});
            list->DrawInstanced(3, 1, 0, 0);
            lastMap = nullptr;
            continue;
        }

        if (bound != &geometry) {
            meshBuffer = &BindGeometry(draw.geometry_);
            bound      = &geometry;
        }

        /*
         * Negative world scale reverses winding. Keep packet order for source-over transparency.
         */
        const bool  receiver = material.Shadow() != nullptr;
        const bool  lit = material.Standard() || material.Phong() || material.Lambert() || receiver;
        const bool  mapped   = material.map_ && !receiver;
        const auto* coat     = ActiveClearcoat(material);
        const auto* standard = material.Standard();
        const auto* normal   = material.Normal();
        const auto  blend    = material.RasterBlendMode();
        const auto& colorMap = normal ? normal->normal_map_ : material.map_;
        auto        key      = PipelineKey{
                        .program_     = normal ? (colorMap ? Program::NORMAL_MAPPED : Program::NORMAL)
                                        : lit ? (mapped ? Program::LIT_MAPPED : Program::LIT)
                                              : (mapped ? Program::MAPPED : Program::MESH),
                        .format_      = target.format_,
                        .samples_     = target.samples_,
                        .blend_       = blend == MaterialBlendMode::ADDITIVE
                                            ? 2u
                                            : unsigned(blend == MaterialBlendMode::NORMAL),
                        .side_        = draw.RasterSide(),
                        .compare_     = material.depth_func_,
                        .depth_test_  = material.depth_test_,
                        .depth_write_ = draw.DepthWrite(),
                        .color_write_ = material.color_write_,
                        .wireframe_   = draw.Wireframe(),
                        .mirrored_    = glm::determinant(glm::mat3(draw.model_)) < 0,
                        .deformed_    = !draw.Palette().empty() || !draw.Morph().empty(),
                        .shadows_ = lit && pass.shadows_ && draw.receive_shadow_ && material.ReceivesShadows(),
                        .transmission_    = material.Transmissive(),
                        .clearcoat_       = coat != nullptr,
                        .shadow_receiver_ = receiver,
                        .substrate_       = HasSubstrate(standard),
                        .topology_        = geometry.IsLine() ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE
                                                              : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                        .alpha_coverage_ = draw.AlphaToCoverage(),
                        .alpha_hash_     = material.alpha_hash_};
        const auto transform = ShiftClip(draw.transform_, pass.clip_shift_);
        const auto tint      = lit ? draw.MaterialColor() : draw.UnlitTint();
        if (lit) {
            /*
             * All packets of this View share the light block and GGX integration image.
             * Allocate a new material range only for the transform and surface factors.
             */
            if (!lightingBound) {
                static_assert(sizeof(SceneRasterUniforms) == 13 * 16);
                const auto size =
                    pass.environment_ ? pass.environment_->GetImage().size_ : PixelSize{1, 1};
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
            const auto maps = SurfaceMaps(material);
            if (!receiver && lastLitMaterial != &material) {
                if (!integration) {
                    /*
                     * A shadow receiver needs only the light block and atlas. Bind both
                     * lighting images on the first ordinary lit draw in this view.
                     */
                    integration = textures_.Get(SpecularIntegration(), *slot_);
                    BindImage(integration, 3);
                    BindImage(
                        pass.environment_ ? textures_.Get(pass.environment_, *slot_) : integration,
                        kEnvironmentRoot);
                }
                lastLitMaterial = &material;
                BindCoreImages(maps, integration);
                const auto mapCount =
                    key.transmission_ ? maps.size() : LitMaterial::raster_map_count_;
                for (UINT slot = 0; slot < mapCount; ++slot) {
                    const auto* map    = maps[slot];
                    const bool  active = map && *map;
                    list->SetGraphicsRootDescriptorTable(
                        kSurfaceSamplerRoot + slot,
                        textures_.Sampler(active ? (*map)->Sampling() : TextureSampling{}));
                }
                if (coat) {
                    const auto coatMaps = ClearcoatMaps(*coat);
                    for (UINT slot = 0; slot < coatMaps.size(); ++slot) {
                        const auto& map = *coatMaps[slot];
                        BindImage(
                            map ? textures_.Get(map, *slot_) : integration,
                            kClearcoatImageRoot + slot);
                        list->SetGraphicsRootDescriptorTable(
                            kClearcoatSamplerRoot + slot,
                            textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
                    }
                }
                if (key.substrate_) {
                    /*
                     * An empty layout still needs valid default descriptors on tier-1
                     * devices. One source uses its sampler, whereas an atlas uses texel loads.
                     */
                    substrate.emplace(standard);
                    const auto& image = material_data_.Get(*substrate);
                    BindImage(
                        image ? textures_.Get(image, *slot_) : integration, kSubstrateImageRoot);
                    list->SetGraphicsRootDescriptorTable(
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
                                       : key.transmission_
                                           ? offsetof(LitMaterial, coat_)
                                           : offsetof(LitMaterial, coordinates_) +
                                                 LitMaterial::raster_map_count_ * sizeof(TextureUv);
            const auto block         = slot_->Upload(
                device_, materialBytes + (key.substrate_ ? sizeof(SubstrateMaterial) : 0), 256);
            std::memcpy(block.data_, &materialData, materialBytes);
            if (key.substrate_) {
                const auto extra = SubstrateMaterial::Pack(
                    *standard, *substrate, !geometry.SecondaryUvs().empty());
                std::memcpy(block.data_ + materialBytes, &extra, sizeof(extra));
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
            const auto block = slot_->Upload(device_, bytes, 256);
            std::memcpy(block.data_, &data, bytes);
            list->SetGraphicsRootConstantBufferView(4, block.Address());
        } else {
            bindRaster();
        }
        list->SetGraphicsRoot32BitConstants(0, 16, &transform, 0);
        SetColor(list, &tint);
        const bool secondary = !geometry.SecondaryUvs().empty();
        if (lastMap != &material || lastSecondary != secondary ||
            lastRaster != draw.raster_material_) {
            lastMap       = &material;
            lastSecondary = secondary;
            lastRaster    = draw.raster_material_;
            auto uv       = PackTextureUv(material.map_, secondary);
            /*
             * The affine transform uses XYZ from its second row. Keep the per-material
             * fog opt-out in its remaining component without adding a root binding.
             */
            uv[1].w = float(!material.fog_);
            BindRasterMaterial(frame, uv, lastRaster);
            if (normal ? bool(colorMap) : mapped) {
                BindImage(textures_.Get(colorMap, *slot_));
                list->SetGraphicsRootDescriptorTable(2, textures_.Sampler(colorMap->Sampling()));
            }
        }
        if (key.deformed_) {
            BindPose(draw, *meshBuffer);
        }
        const auto  palette = draw.Palette();
        const auto  morph   = draw.Morph();
        const float coverage[]{
            material.UnlitAlphaThreshold(),
            float(!geometry.Colors().empty()),
            float(!palette.empty()),
            float(morph.size())};
        list->SetGraphicsRoot32BitConstants(0, 4, coverage, kCoverageWord);
        const auto issue = [&](MaterialSide side) {
            key.side_ = side;
            BindPipeline(key);
            DrawGeometryRange(draw, *meshBuffer, range);
        };
        const bool splitFaces = !captureBackface && draw.SplitsTransparentFaces();
        if (splitFaces) {
            issue(MaterialSide::BACK);
            issue(MaterialSide::FRONT);
        } else {
            issue(captureBackface ? MaterialSide::BACK : key.side_);
        }
        frame.RecordMeshInstances(draw, 1, splitFaces ? 2 : 1);
    }
    finishRange();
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
    BindPipeline({.program_ = Program::CANVAS, .format_ = target.format_, .blend_ = 1});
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
        auto cpu = slot_->images_->GetCPUDescriptorHandleForHeapStart();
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
    auto gpu = slot_->images_->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr += offset;
    slot_->list_->SetGraphicsRootDescriptorTable(root, gpu);
}

/**
 * @brief Write the core and volume lighting descriptors once per unique image tuple.
 * @param maps Immutable material maps whose shared image owns every descriptor resource.
 * @param fallback Already resident integration texture used for inactive slots.
 */
void Encoder::BindCoreImages(const LitMaps& maps, ID3D12Resource* fallback) {
    const auto [entry, created] = core_images_.try_emplace(CoreImages(maps), next_image_);
    auto gpu                    = slot_->images_->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr += entry->second * descriptor_step_;
    if (created) {
        /*
         * Reserve the complete range before writing it, including fallback entries for
         * drivers that require all shader-visible table slots to be valid.
         */
        if (slot_->image_capacity_ - next_image_ < LitMaterial::map_count_) {
            throw std::length_error("D3D12 frame exceeded its reserved surface descriptors");
        }
        auto cpu = slot_->images_->GetCPUDescriptorHandleForHeapStart();
        cpu.ptr += next_image_ * descriptor_step_;
        next_image_ += LitMaterial::map_count_;
        for (unsigned slot = 0; slot < LitMaterial::map_count_; ++slot) {
            const auto* map    = maps[slot];
            auto*       native = map && *map ? textures_.Get(*map, *slot_) : fallback;
            device_->CreateShaderResourceView(native, nullptr, cpu);
            cpu.ptr += descriptor_step_;
        }
    }
    slot_->list_->SetGraphicsRootDescriptorTable(kCoreImagesRoot, gpu);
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
        const auto* input = inputs[index];
        bindings[index + 1] =
            input ? ImageInput{input->color_.Get()}
                  : ImageInput{
                        textures_.Get(texture, *slot_), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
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
        if (input.state_ != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE &&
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
        list->SetGraphicsRootDescriptorTable(2, textures_.Sampler(sampling));
    }
    std::array<D3D12_RESOURCE_BARRIER, std::size(kImageInputRoots) + 1> barriers{};
    const auto                                                          transitions =
        BeginFullscreen(target, viewport, clip, inputs, kImageInputRoots, barriers, clear);
    BindPipeline({.program_ = program, .format_ = target.format_, .blend_ = blend});
    if (controls.size() > kDrawRootWords) {
        /*
         * Halftone and geometry effects have larger blocks for grids or projections.
         * Reuse the draw CBV and preserve the existing root-signature budget.
         */
        const auto upload = slot_->Upload(
            device_, controls.size_bytes(), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
        std::memcpy(upload.data_, controls.data(), controls.size_bytes());
        list->SetGraphicsRootConstantBufferView(4, upload.Address());
    } else {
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
            inputs[index + 1] = {
                textures_.Get(texture, *slot_), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        }
        list->SetGraphicsRootDescriptorTable(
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
