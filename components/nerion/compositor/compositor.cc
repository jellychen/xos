/**
 * @file compositor.cc
 * @brief Compiles updates of retained View images and an ordered composition of those images.
 */

#include "compositor.h"
#include "refraction-receivers.h"
#include "planar-reflections.h"
#include "prune-indirect-draws.h"
#include "../adapter/device.h"
#include "../adapter/scene-raster.h"
#include "../postprocess/pass/scratch.h"
#include "../postprocess/pass/supersampling.h"
#include "../postprocess/pass/temporal-aa.h"
#include "../postprocess/pass/render-pixelated.h"
#include "../postprocess/pass/emissive-lighting.h"
#include "../postprocess/stack.h"
#include "../postprocess/pass/mask.h"
#include "../renderable/reflector.h"
#include "../scene/camera/cube.h"
#include "../scene/camera/perspective.h"
#include "../scene/cube-layout.h"
#include "../scene/group.h"
#include "../scene/ibl/captured-prefilter.h"
#include "../scene/object-transform.h"
#include "../scene/scene.h"
#include "../scene/transforms.h"
#include "../view/canvas-view.h"
#include "../view/scene-view.h"
#include "../view/transition-view.h"
#include "../view/view-group.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Combine scene color and its separate contour layer before whole-View opacity.
 * @param frame Submission owning both images and the shared scratch pool.
 * @param source Scene color with every local effect applied.
 * @param outline Premultiplied contour at the same physical extent.
 * @return Scratch color ready for direct output or filtered View composition.
 */
[[nodiscard]] unsigned CompositeObjectOutline(Frame& frame, unsigned source, unsigned outline) {
    const auto      size   = frame.targets_[source].size_;
    const auto      hdr    = frame.targets_[source].hdr_;
    const auto      target = AcquireScratch(frame, size, hdr, std::array{source, outline});
    const PixelRect region{0, 0, size.width_, size.height_};
    frame.passes_.emplace_back(CopyColorPass{source, target});
    frame.passes_.emplace_back(CompositePass{outline, target, region, region, 0, 1});
    return target;
}

/**
 * @brief Keep color effects in order while moving screen-space antialiasing behind the contour.
 * @param effects User-authored part of a View or final stack.
 * @param colorEffects Storage used when non-AA stages follow a deferred AA stage.
 * @param antialiasing Receives a single deferred AA effect, with FXAA preferred.
 * @return Remaining color effects, borrowing the input when no effect needed to move.
 */
[[nodiscard]] std::span<const PostEffect> DeferAntialiasing(
    std::span<const PostEffect> effects,
    std::vector<PostEffect>&    colorEffects,
    std::optional<PostEffect>&  antialiasing) {
    const auto antialias = [](const PostEffect& effect) {
        return effect.kind_ == PostEffect::FXAA || effect.kind_ == PostEffect::SMAA;
    };
    const auto firstAA = std::ranges::find_if(effects, antialias);
    if (firstAA == effects.end()) {
        return effects;
    }
    const auto prefix = effects.first(static_cast<std::size_t>(firstAA - effects.begin()));
    // A terminal AA effect is common. Borrow the color prefix without copying shader settings.
    for (const auto& effect : effects.subspan(prefix.size())) {
        if (antialias(effect)) {
            if (!antialiasing ||
                (effect.kind_ == PostEffect::FXAA && antialiasing->kind_ == PostEffect::SMAA)) {
                antialiasing = effect;
            }
            continue;
        }
        // Materialize the color stages only when the source span has a hole to remove.
        if (colorEffects.empty()) {
            colorEffects.reserve(effects.size() - 1);
            colorEffects.assign(prefix.begin(), prefix.end());
        }
        colorEffects.push_back(effect);
    }
    if (colorEffects.empty()) {
        return prefix;
    }
    return colorEffects;
}

/**
 * @brief Round logical edges once and intersect them with an inherited physical clip.
 * @param bounds Bounds of the affected object or rendering region.
 * @param clip Clip rectangle in the destination coordinate space.
 * @param ratio Scale or ratio applied to the current operation.
 * @return The computed rectangular region in target pixels.
 */
PixelRect ClipTo(Rect bounds, PixelRect clip, float ratio) {
    const auto edge = [ratio](double value, int min, int max) {
        return static_cast<int>(std::clamp(std::round(value * ratio), double(min), double(max)));
    };
    const int left   = edge(bounds.x_, clip.x_, clip.x_ + clip.width_);
    const int top    = edge(bounds.y_, clip.y_, clip.y_ + clip.height_);
    const int right  = edge(double(bounds.x_) + bounds.width_, left, clip.x_ + clip.width_);
    const int bottom = edge(double(bounds.y_) + bounds.height_, top, clip.y_ + clip.height_);
    return {left, top, right - left, bottom - top};
}

/**
 * @brief Convert a visible View to its full pixel rectangle, including clipped-off portions.
 * @param bounds Bounds of the affected object or rendering region.
 * @param ratio Scale or ratio applied to the current operation.
 * @return The computed rectangular region in target pixels.
 */
PixelRect ToPixels(Rect bounds, float ratio) {
    const double left   = std::round(double(bounds.x_) * ratio);
    const double top    = std::round(double(bounds.y_) * ratio);
    const double width  = std::round((double(bounds.x_) + bounds.width_) * ratio) - left;
    const double height = std::round((double(bounds.y_) + bounds.height_) * ratio) - top;
    if (width > maxFramebufferExtent || height > maxFramebufferExtent) {
        throw std::invalid_argument("View backing image exceeds the maximum framebuffer extent");
    }
    return {
        static_cast<int>(left),
        static_cast<int>(top),
        static_cast<int>(width),
        static_cast<int>(height)};
}

/**
 * @brief Translate an absolute rectangle to the destination attachment's pixel coordinates.
 * @param target Render target receiving the pass output.
 * @return The computed rectangular region in target pixels.
 * @param rectangle Rectangle in the frame or viewport coordinate space.
 */
PixelRect RelativeTo(PixelRect rectangle, PixelRect target) {
    return {
        rectangle.x_ - target.x_, rectangle.y_ - target.y_, rectangle.width_, rectangle.height_};
}

/**
 * @brief Map logical bounds to normalized clip space for the given attachment.
 * @param bounds Bounds of the affected object or rendering region.
 * @param target Render target receiving the pass output.
 * @param ratio Scale or ratio applied to the current operation.
 * @return The compositor clip mapping for the given scale.
 */
ClipScale AsClip(Rect bounds, PixelRect target, float ratio) {
    const auto x      = (double(bounds.x_) * ratio - target.x_) / target.width_;
    const auto y      = (double(bounds.y_) * ratio - target.y_) / target.height_;
    const auto width  = double(bounds.width_) * ratio / target.width_;
    const auto height = double(bounds.height_) * ratio / target.height_;
    return {float(width), float(height), float(2 * x + width - 1), float(1 - 2 * y - height)};
}

/**
 * @brief Express the renderer's physical extent in layout coordinates.
 * @param size Requested dimensions or storage size for the resource.
 * @param ratio Scale or ratio applied to the current operation.
 * @return Screen rectangle in compositor logical coordinates.
 */
Rect LogicalScreen(PixelSize size, float ratio) {
    return {0, 0, size.width_ / ratio, size.height_ / ratio};
}

/**
 * @brief Empty linear color and coverage for an independent View attachment.
 */
constexpr Color transparent{0, 0, 0, 0};

/**
 * @brief Check whether a View stack needs a centered mesh normal and depth image.
 * @param effects Current View effects.
 * @param internalOnly Ignore effects with an external depth and normal pair.
 * @return True when an active occlusion effect requires the shared guide.
 */
bool NeedsAmbientGuide(std::span<const PostEffect> effects, bool internalOnly = false) {
    return std::ranges::any_of(effects, [internalOnly](const PostEffect& effect) {
        const auto* sao  = effect.SaoSettings();
        const auto* gtao = effect.GtaoSettings();
        return effect.SsaoSettings() || (sao && sao->Enabled()) ||
               (gtao && gtao->Enabled() && (!internalOnly || !gtao->depth_texture_));
    });
}

/**
 * @brief Check whether SSR needs to prepare a geometry or receiver image.
 * @param effects Active filter stack on this View.
 * @param depthOnly Ignore stages that only read the receiver mask.
 * @return Whether any stage consumes SSR geometry.
 */
bool NeedsSsrGuide(std::span<const PostEffect> effects, bool depthOnly = false) {
    return std::ranges::any_of(effects, [depthOnly](const PostEffect& effect) {
        const auto* ssr = effect.SsrSettings();
        return ssr && ssr->Enabled() &&
               (!depthOnly || ssr->output_ != SsrOptions::Output::SELECTION);
    });
}

/**
 * @brief Reverse the clip-space depth row of an isolated perspective raster.
 * @param frame Complete submission after culling and transparent sorting.
 * @param target Index of the private scene attachment.
 * @param view Source of the lens and clipping controls.
 */
void PrepareReversedDepth(Frame& frame, unsigned target, const SceneView& view) {
    const auto& scene      = view.GetScene();
    const auto& camera     = view.Camera();
    auto&       attachment = frame.targets_[target];
    if (frame.passes_.size() != 1 || attachment.samples_ != 1 || attachment.sample_depth_ ||
        camera.IsOrthographic() || scene.local_clipping_enabled_ ||
        !scene.ClippingPlanes().empty() || !std::holds_alternative<std::monostate>(scene.fog_)) {
        return;
    }

    /*
     * A depth attachment has a single convention. Validate every draw before
     * changing any transform, including draws that only test existing depth.
     */
    const auto* pass = std::get_if<DrawPass>(&frame.passes_.front());
    if (!pass || pass->target_ != target || !pass->count_ || pass->screen_lighting_ ||
        pass->transmission_start_) {
        return;
    }
    const auto entries = std::span{frame.draws_}.subspan(pass->first_, pass->count_);
    for (const Draw& item : entries) {
        if (item.environment_background_ || item.reflection_depth_ ||
            item.Topology() != PrimitiveTopology::TRIANGLES || item.Wireframe() ||
            item.Material().UsesSurfaceShader() || item.Material().polygon_offset_) {
            return;
        }
    }

    /*
     * Computing W minus a rounded forward Z loses the separation we need.
     * Build Z directly from positive eye distance W and homogeneous model W.
     * The slope also converges to zero for an infinite far plane.
     */
    const double nearPlane = camera.NearPlane();
    const double slope     = nearPlane / (camera.FarPlane() - nearPlane);
    const double bias      = nearPlane * (1.0 + slope);
    for (Draw& item : entries) {
        for (int column = 0; column < 4; ++column) {
            auto& clip = item.transform_[column];
            clip.z     = float(bias * item.model_[column].w - slope * clip.w);
        }
        item.reversed_depth_ = true;
    }
    attachment.reversed_depth_ = true;
}

/**
 * @brief Match bottom-up line coverage when a segment lies exactly between pixel rows.
 * @param frame Isolated scene whose output will be copied into a CPU image.
 * @param target Single-sample attachment owned exclusively by this readback.
 * @param scene Scene whose display policy requests bottom-up rasterization.
 */
void PrepareLineReadback(Frame& frame, unsigned target, const Scene& scene) {
    auto& attachment = frame.targets_[target];
    if (!scene.mirrored_msaa_ || !attachment.srgb_resolved_ || attachment.samples_ != 1 ||
        attachment.sample_depth_ || frame.passes_.size() != 1 || scene.local_clipping_enabled_ ||
        !scene.ClippingPlanes().empty()) {
        return;
    }

    /*
     * Only an entire unlit line pass can be reflected without altering
     * triangle winding, screen-space inputs or coordinates of shared views.
     */
    const auto* pass = std::get_if<DrawPass>(&frame.passes_.front());
    if (!pass || !pass->count_ || pass->target_ != target || pass->clip_.Size() != attachment.size_) {
        return;
    }
    const auto entries = std::span{frame.draws_}.subspan(pass->first_, pass->count_);
    for (const Draw& item : entries) {
        if ((!item.Wireframe() && !item.geometry_->IsLine()) || item.Material().UsesSurfaceShader()) {
            return;
        }
    }
    for (Draw& item : entries) {
        for (int column = 0; column < 4; ++column) {
            item.transform_[column].y = -item.transform_[column].y;
        }
    }
    attachment.bottom_up_readback_ = true;
}

}  // namespace

/**
 * @brief Snapshot native capabilities for the lifetime of the view planner.
 * @param device Backend executing this compositor's frames.
 */
Compositor::Compositor(const Device& device) noexcept
    : maximum_texture_extent_(device.MaxSampledTextureExtent()),
      ambient_occlusion_supported_(device.SupportsScreenSpaceAmbientOcclusion()),
      indirect_light_supported_(device.SupportsScreenSpaceIndirectLight()),
      screen_reflections_supported_(device.SupportsScreenSpaceReflections()),
      volume_texture_extent_(device.MaxVolumeTextureExtent()),
      reuse_volume_layer_(device.GetBackend() == Backend::VULKAN ||
                          device.GetBackend() == Backend::D3D12) {
}

/**
 * @brief Apply the scene policy and default to one economical FXAA pass in automatic mode.
 * @return Selected terminal effect, or empty for a disabled policy.
 */
std::optional<PostEffect> Compositor::OutlineComposition::Antialiasing() const noexcept {
    switch (antialiasing_mode_) {
    case OutlineAntialiasing::NONE: return std::nullopt;
    case OutlineAntialiasing::FXAA: return PostEffect{PostEffect::FXAA};
    case OutlineAntialiasing::SMAA: return PostEffect{PostEffect::SMAA};
    case OutlineAntialiasing::AUTO: return antialiasing_.value_or(PostEffect{PostEffect::FXAA});
    }
    return std::nullopt;
}

/**
 * @brief Report whether there is a painted or visible pending contour.
 * @return True when scene composition must keep the contour separate through its effects.
 */
bool Compositor::OutlineComposition::HasContour() const noexcept {
    return layer_.has_value() || (plan_ && plan_->HasSelection());
}

/**
 * @brief Render a pending contour only after the preceding stack has read beauty.
 * @param frame Submission where the mask and retained layer are recorded.
 * @return Index of the contour to blend, or empty for an unoutlined scene.
 */
std::optional<unsigned> Compositor::OutlineComposition::Resolve(Frame& frame) {
    if (plan_) {
        layer_ = plan_->Render(frame, previous_);
        plan_.reset();
        if (layer_) {
            staged_->object_outline_               = frame.targets_[*layer_];
            staged_->object_outline_->initialized_ = true;
        }
    }
    return layer_;
}

/**
 * @brief Reset the frame and drop records whose View no longer exists.
 * @param size Physical dimensions in pixels.
 * @param ratio Physical pixels per logical layout unit.
 * @param hdr Whether the target stores HDR color.
 * @param preview Whether this submission must leave published effect history unchanged.
 */
void Compositor::Begin(PixelSize size, float ratio, bool hdr, bool preview) {
    /*
     * A failed build may never reach the submit callback.
     */
    volume_layer_.Finish(false);
    frame_.targets_.clear();
    frame_.output_target_ = 0;
    frame_.post_process_scratch_.clear();
    frame_.planar_scratch_.clear();
    frame_.transmission_scratch_.clear();
    frame_.planar_depth_.clear();
    frame_.occupied_scratch_.clear();
    frame_.film_phase_.reset();
    frame_.draws_.clear();
    frame_.raster_materials_.clear();
    frame_.mesh_instance_stats_ = {};
    frame_.lighting_.clear();
    frame_.shadow_plans_.clear();
    frame_.canvas_.clear();
    frame_.skia_.clear();
    frame_.passes_.clear();
    frame_.hdr_ = hdr;
    cube_capture_ = false;
    preview_effects_ = preview;
    saved_.Begin(preview);
    cube_captures_.Begin(false);
    pending_.clear();
    pending_history_.clear();
    std::erase_if(images_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(histories_, [](const auto& entry) {
        return entry.first.expired() ||
               std::ranges::none_of(entry.second, &TemporalStack::HasHistory);
    });
    pixel_ratio_ = ratio;
    static_cast<void>(AddTarget({.size_ = size, .image_ = {}}));
}

/**
 * @brief Replace the curve used by subsequent frame and View exports.
 * @param options Program settings to retain, or null for the identity curve.
 */
void Compositor::SetCustomToneMapping(std::shared_ptr<const ShaderOptions> options) noexcept {
    custom_tone_mapping_ = std::move(options);
}

/**
 * @brief Plan presentation or readback. With update disabled only completed images are sampled.
 * @param root Root of the scene or view tree to traverse.
 * @param size Physical dimensions in pixels.
 * @param pixelRatio Physical pixels per logical point.
 * @param clearColor Color used to clear scene or presentation targets.
 * @param output Destination image or surface supplied to the current operation.
 * @param update Whether to record new painting before composition.
 * @param effects Ordered post-processing stack for the composed color image.
 * @param localOrigin Whether to normalize the exported view to its own origin.
 * @param previewEffects Whether this frame should leave temporal history unchanged.
 * @param standalone Whether the single-scene View is private and cannot be composed later.
 * @return Plan borrowed until the next operation on this compositor.
 */
const Frame& Compositor::Build(
    const View&                 root,
    PixelSize                   size,
    float                       pixelRatio,
    Color                       clearColor,
    OutputTransform             output,
    bool                        update,
    std::span<const PostEffect> effects,
    bool                        localOrigin,
    bool                        previewEffects,
    bool                        standalone,
    bool                        bottomUpReadback) {
    Begin(size, pixelRatio, output.RequiresHdr(), previewEffects);
    update_                 = update;
    clear_color_            = clearColor;
    unsigned   target       = 0;
    const auto marker       = std::ranges::find(effects, PostEffect::OUTPUT, &PostEffect::kind_);
    const bool hasMarker    = marker != effects.end();
    const auto beforeOutput = hasMarker ? static_cast<std::size_t>(marker - effects.begin()) : 0;
    auto       afterOutput  = hasMarker ? effects.subspan(beforeOutput + 1) : effects;
    if (hasMarker && std::ranges::find(afterOutput, PostEffect::OUTPUT, &PostEffect::kind_) !=
                         afterOutput.end()) {
        throw std::invalid_argument("NXR frame post-processing accepts only one output conversion");
    }
    const bool hasOutputTransform = hasMarker || frame_.Hdr() || output.srgb_;
    // An irreversible forward curve is usable only when nothing will sample the scene later.
    const bool forwardCurve = standalone && update && !output.linear_hdr_ &&
                              (output.tone_mapping_ == ToneMapping::NEUTRAL ||
                               output.tone_mapping_ == ToneMapping::ACES_FILMIC);
    const bool displayResolve =
        output.srgb_before_resolve_ && output.srgb_ && (!frame_.Hdr() || forwardCurve);
    // A full-size scene can already hold the background and all coverage its output needs.
    const bool directScene = [&] {
        if (!effects.empty() || !root.visible_ || root.Bounds() || !root.Filters().empty() ||
            !root.PostEffects().empty()) {
            return false;
        }
        const auto* scene = dynamic_cast<const SceneView*>(&root);
        if (!scene) {
            return false;
        }
        if (update) {
            // A byte export cannot borrow the floating-point color of a supersampled paint.
            if (!hasOutputTransform &&
                (scene->Taa() || scene->Ssaa().samples_ > 1 || scene->RenderPixelated())) {
                return false;
            }
            const auto background = scene->GetScene().background_;
            return scene->ResolutionScale() == 1.0f && (!background || clearColor.a_ == 0.0f ||
                                                        (displayResolve && background->a_ == 1.0f));
        }
        // A compose-only operation must use the last completed paint's extent and backdrop.
        const auto* retained = Find(root, false);
        return retained && retained->target_.image_ && retained->target_.size_ == size &&
               ((displayResolve && retained->target_.srgb_resolved_) ||
                (!retained->target_.srgb_resolved_ &&
                 (hasOutputTransform || !retained->target_.hdr_) &&
                 (retained->includes_backdrop_ || clearColor.a_ == 0.0f)));
    }();
    // Fullscreen stages sample their input, so the initial composite needs a sampleable target.
    if (!directScene && (hasOutputTransform || !effects.empty())) {
        target = AddTarget({.size_ = size, .image_ = {}, .hdr_ = frame_.Hdr()});
    }
    const PixelRect region{0, 0, size.width_, size.height_};
    // Child paints use private targets. The first blend into the root can clear it in place.
    auto initialClear = directScene ? std::nullopt : std::optional{clearColor};
    auto screen = LogicalScreen(size, pixelRatio);
    // Export in the view's own coordinates so its parent offset cannot crop the saved pixels.
    if (const auto bounds = root.Bounds(); localOrigin && bounds) {
        screen.x_ = -bounds->x_;
        screen.y_ = -bounds->y_;
    }
    std::optional<unsigned> directSource;
    OutlineComposition      finalOutline;
    // The final stack is also the scene stack when rendering one full-screen SceneView.
    const bool deferOutline = !effects.empty() && dynamic_cast<const SceneView*>(&root) &&
                              !root.Bounds() && root.Filters().empty();
    Visit(
        root,
        screen,
        region,
        CompositionTarget{target, region, &initialClear},
        true,
        directScene ? &directSource : nullptr,
        deferOutline ? &finalOutline : nullptr);
    if (initialClear) {
        // An empty, hidden or entirely clipped tree still produces the requested clear color.
        frame_.passes_.emplace_back(ClearPass{target, *initialClear});
    }
    if (directScene) {
        if (directSource) {
            target = *directSource;
            const auto& view = static_cast<const SceneView&>(root);
            if (standalone && update && view.GetScene().prefer_reversed_depth_) {
                PrepareReversedDepth(frame_, target, view);
            }
            if (displayResolve && update) {
                EncodeSceneSamples(target, output, standalone);
                if (standalone && bottomUpReadback) {
                    PrepareLineReadback(frame_, target, view.GetScene());
                }
            }
            if (displayResolve && frame_.targets_[target].srgb_resolved_) {
                // The View already contains the requested display bytes. Only the backend
                // needs to transfer them if the host surface has its own image.
                // Accept the empty frame stacks so a previously active trail cannot reappear.
                static_cast<void>(PrepareHistory(root, TemporalScope::FRAME_LINEAR, {}, false));
                static_cast<void>(
                    PrepareHistory(root, TemporalScope::FRAME_DISPLAY, {}, output.srgb_));
                frame_.output_target_ = target;
                if (reuse_volume_layer_ && standalone && update) {
                    volume_layer_.Prepare(frame_);
                }
                shared_morph_.Prepare(frame_.draws_);
                return frame_;
            }
            if (!hasOutputTransform) {
                frame_.output_target_ = target;
            }
        } else if (!hasOutputTransform) {
            frame_.passes_.emplace_back(ClearPass{0, clearColor});
        } else {
            /*
             * An empty paint needs the same working precision as the rest of the frame.
             * Display encoding alone must also work on GLES devices with only RGBA8 targets.
             */
            target = AddTarget({.size_ = size, .image_ = {}, .hdr_ = frame_.Hdr()});
            frame_.passes_.emplace_back(ClearPass{target, clearColor});
        }
    }
    auto linear = effects.first(beforeOutput);
    std::vector<PostEffect> linearColors;
    std::vector<PostEffect> displayColors;
    const bool              lateOutline = finalOutline.HasContour();
    if (lateOutline) {
        linear      = DeferAntialiasing(linear, linearColors, finalOutline.antialiasing_);
        afterOutput = DeferAntialiasing(afterOutput, displayColors, finalOutline.antialiasing_);
    }
    PostMask    mask{pixelRatio};
    auto* const linearHistory = PrepareHistory(root, TemporalScope::FRAME_LINEAR, linear, false);
    auto* const displayHistory =
        PrepareHistory(root, TemporalScope::FRAME_DISPLAY, afterOutput, output.srgb_);
    bool       encoded      = output.srgb_;
    const auto convertColor = [&](unsigned source, unsigned destination) {
        auto       transform = output;
        const bool custom    = transform.tone_mapping_ == ToneMapping::CUSTOM;
        if (custom && custom_tone_mapping_) {
            // Preserve fractional linear values until the transfer stage encodes them.
            const auto extent = frame_.targets_[destination].size_;
            const auto linearColor =
                transform.srgb_
                    ? AcquireScratch(frame_, extent, true, std::array{source, destination})
                    : destination;
            frame_.passes_.emplace_back(
                ShaderPass{source, linearColor, custom_tone_mapping_, transform.exposure_});
            if (transform.srgb_) {
                frame_.passes_.emplace_back(
                    OutputPass{linearColor, destination, OutputTransform{.srgb_ = true}});
            }
        } else {
            if (custom) {
                // r187 uses the identity curve until an application installs a custom function.
                transform.tone_mapping_ = ToneMapping::NONE;
            }
            frame_.passes_.emplace_back(OutputPass{source, destination, transform});
        }
    };
    if (hasMarker) {
        // Effects before the marker use the working format. The output conversion then produces
        // display color for any remaining fullscreen stages.
        target = AppendPostEffects(
            frame_, target, linear, mask, saved_, std::nullopt, linearHistory, preview_effects_);
    }
    if (hasOutputTransform) {
        // An explicit Output effect participates in the stack. The implicit presentation
        // transform still applies to the entire image before any display-space effects.
        const bool masked = hasMarker && mask.Active();
        // A selective output conversion can leave both encoded and working values in one image.
        encoded              = output.srgb_ && !masked;
        const auto converted = afterOutput.empty() && !masked && !lateOutline
                                   ? 0
                                   : AddTarget({.size_ = size, .image_ = {}});
        convertColor(target, converted);
        target = masked
                     ? mask.Apply(
                           frame_,
                           target,
                           converted,
                           afterOutput.empty() && !lateOutline ? std::optional{0u} : std::nullopt)
                     : converted;
    }
    if (!afterOutput.empty()) {
        target = AppendPostEffects(
            frame_,
            target,
            afterOutput,
            mask,
            saved_,
            lateOutline ? std::nullopt : std::optional{0u},
            displayHistory,
            preview_effects_,
            std::nullopt,
            {},
            nullptr,
            encoded);
    }
    mask.Reset(frame_);
    if (const auto layer = finalOutline.Resolve(frame_)) {
        auto contour = *layer;
        if (hasOutputTransform) {
            const auto extent = frame_.targets_[contour].size_;
            const auto converted =
                AcquireScratch(frame_, extent, false, std::array{contour, target, 0u});
            convertColor(contour, converted);
            contour = converted;
        }
        // Only the terminal antialiasing samples the outline. Bloom and histories see scene color.
        if (const auto antialias = finalOutline.Antialiasing()) {
            const auto outlined = CompositeObjectOutline(frame_, target, contour);
            static_cast<void>(AppendPostEffects(
                frame_,
                outlined,
                std::span{&*antialias, 1},
                mask,
                saved_,
                0,
                nullptr,
                preview_effects_,
                std::nullopt,
                {},
                nullptr,
                encoded));
        } else {
            // A native presentation surface need only support color attachment writes.
            frame_.passes_.emplace_back(ClearPass{0, transparent});
            frame_.passes_.emplace_back(CompositePass{target, 0, region, region, 0, 1});
            frame_.passes_.emplace_back(CompositePass{contour, 0, region, region, 0, 1});
        }
    }
    if (reuse_volume_layer_ && standalone && update) {
        volume_layer_.Prepare(frame_);
    }
    shared_morph_.Prepare(frame_.draws_);
    return frame_;
}

/**
 * @brief Compose one retained View at its local origin against transparent black.
 * @param view View being painted, exported or located in the compositor cache.
 * @param layoutSize Logical layout extent used to resolve the view bounds.
 * @param ratio Physical pixels per logical layout unit.
 * @param output Destination image or surface supplied to the current operation.
 * @return Borrowed frame recording valid until the next compositor build.
 */
const Frame& Compositor::BuildViewExport(
    const View&     view,
    PixelSize       layoutSize,
    float           ratio,
    OutputTransform output) {
    const auto* image   = Find(view, false);
    const bool  painted = image && image->target_.image_;
    if (!painted && !dynamic_cast<const ViewGroup*>(&view) &&
        !dynamic_cast<const TransitionView*>(&view)) {
        throw std::logic_error("Paint the View before exporting it");
    }
    const bool arranged =
        image && image->layout_size_.width_ > 0 && image->layout_size_.height_ > 0;
    const auto scale  = arranged ? image->pixel_ratio_ : ratio;
    auto       extent = arranged ? image->layout_size_ : layoutSize;
    if (const auto bounds = view.Bounds()) {
        extent = ToPixels({0, 0, bounds->width_, bounds->height_}, scale).Size();
    }
    if (extent.width_ <= 0 || extent.height_ <= 0) {
        throw std::logic_error("PNG export requires a nonempty View extent");
    }
    return Build(view, extent, scale, transparent, output, false, {}, true, true);
}

/**
 * @brief Prepare a readback of the latest checkpoint on its own physical extent.
 * @param capture Logical identity whose published GPU attachment is sampled.
 * @param srgb Output label describing the captured RGB values.
 * @return Frame rendering the checkpoint to the readback surface.
 * @throws std::logic_error If the capture has not been saved on this renderer.
 */
const Frame& Compositor::BuildCaptureExport(const PostCapture& capture, bool& srgb) {
    const auto* saved = saved_.Published(capture);
    if (!saved) {
        throw std::logic_error("Compose an effect that saves the capture before exporting it");
    }
    const auto image = saved->published_;
    srgb = saved->srgb_;
    Begin(image.size_, 1, false, true);
    const auto source = AddTarget(image);
    frame_.passes_.emplace_back(ClearPass{0, transparent});
    // Preserve the color space of the checkpoint. Only its floating-point storage needs
    // conversion to the byte readback attachment.
    if (image.hdr_) {
        frame_.passes_.emplace_back(OutputPass{source, 0, {}});
    } else {
        frame_.passes_.emplace_back(CopyColorPass{source, 0});
    }
    return frame_;
}

/**
 * @brief Query a checkpoint on this compositor's device.
 * @param capture Identity that may be used in several renderers.
 * @return True when this renderer has accepted a corresponding image.
 */
bool Compositor::HasCapture(const PostCapture& capture) const {
    return saved_.Published(capture) != nullptr;
}

/**
 * @brief Plan scene and canvas updates without presenting or composing the tree.
 * @param root Root of the scene or view tree to traverse.
 * @param size Physical dimensions in pixels.
 * @param pixelRatio Physical pixels per logical point.
 * @param clearColor Color used to clear scene or presentation targets.
 * @param hdr Whether the target stores HDR color.
 * @return Borrowed update frame valid until the next compositor build.
 */
const Frame& Compositor::BuildUpdate(
    const View& root,
    PixelSize   size,
    float       pixelRatio,
    Color       clearColor,
    bool        hdr) {
    Begin(size, pixelRatio, hdr);
    update_                = true;
    clear_color_           = clearColor;
    const auto      screen = LogicalScreen(size, pixelRatio);
    const PixelRect region{0, 0, size.width_, size.height_};
    Visit(root, screen, region, std::nullopt, true);
    shared_morph_.Prepare(frame_.draws_);
    return frame_;
}

/**
 * @brief Reuse one face attachment for six raster passes and copy into a staged cube atlas.
 * @param capture Mounted cube camera and shared destination.
 * @param scene Scene sampled by each face.
 * @param clearColor Fallback color when the scene has no explicit background.
 * @return Borrowed offscreen submission owning all six passes.
 */
const Frame& Compositor::BuildCube(
    const CubeCamera& capture, const Scene& scene, Color clearColor) {
    const auto& target   = *capture.target_;
    const bool  hdr      = target.Hdr();
    const int   faceSize = target.FaceSize();
    const int   stride   = faceSize + 2;
    static_assert(kCubeFaceAxes.size() == kCubeColumns * kCubeRows);
    const PixelSize atlasSize{stride * kCubeColumns, stride * kCubeRows};
    // Offscreen updates keep a minimal target zero for the optional presentation output.
    Begin({1, 1}, 1, hdr);
    cube_capture_ = true;

    const auto output =
        cube_captures_.Stage(frame_, atlasSize, hdr, *target.GetTexture()->capture_, false);
    const auto face   = AddTarget(
        {.size_ = {stride, stride}, .image_ = target.face_storage_, .hdr_ = hdr,
         .initialized_ = true});
    const PixelRect raster{0, 0, stride, stride};
    const Rect      bounds{0, 0, float(stride), float(stride)};
    const Color     background = scene.background_.value_or(clearColor);
    const Matrix    parent     = WorldTransform(capture);

    // At stride pixels the 90-degree frustum covers exactly the interior. The extra
    // texels are rendered from the neighboring directions and filter across tile edges.
    const float fov = std::atan(float(stride) / float(faceSize)) * 360 / std::numbers::pi_v<float>;
    PerspectiveCamera camera{fov, capture.near_plane_, capture.far_plane_, 1};
    camera.layers_ = capture.layers_;
    // Camera::Pose derives a rigid optical basis from its mount, including at the poles.
    const auto mount = std::make_shared<Group>();
    auto&      matrix = mount->matrix_.emplace();
    camera.position_ = {};
    camera.LookAt(0, 0, -1);
    camera.SetMount(mount);
    SceneView view{scene, camera};
    view.SetRenderPixelated(std::nullopt);
    view.SetScreenSpaceAmbientOcclusion(std::nullopt);
    view.SetScreenSpaceIndirectLight(std::nullopt);
    view.SetScreenSpaceReflections(std::nullopt);
    view.SetSsaa(SsaaOptions{.samples_ = 1});
    const ViewImage previous;
    ViewImage       next;
    for (unsigned i = 0; i < kCubeFaceAxes.size(); ++i) {
        // A right-handed camera reverses cube columns. The sampling shader handles it
        // so that face culling and ordinary scene shading keep their usual orientation.
        const Matrix local{
            glm::vec4{-kCubeColumnAxes[i], 0},
            glm::vec4{-kCubeRowAxes[i], 0},
            glm::vec4{-kCubeFaceAxes[i], 0},
            glm::vec4{0, 0, 0, 1}
        };
        const Matrix world = parent * local;
        std::copy_n(glm::value_ptr(world), matrix.size(), matrix.begin());
        AppendContent(view, bounds, {face, raster}, 1, background, {}, previous, next);
        /*
         * Each face initializes a complete padded tile. Copy the resolved texels
         * directly so atlas writes preserve HDR color and premultiplied coverage.
         */
        frame_.passes_.emplace_back(
            CopyColorPass{
                face, output, int(i % kCubeColumns) * stride, int(i / kCubeColumns) * stride});
    }
    if (target.environment_) {
        // Filter from the complete raw capture. The previous pair remains usable until the
        // accepted submission publishes both new images.
        const auto environment = cube_captures_.Stage(
            frame_, CapturedEnvironmentSize(faceSize), hdr, *target.environment_->capture_, false);
        const auto pyramid = AddTarget(
            {.size_ = CapturedPyramidSize(faceSize), .image_ = target.filter_storage_,
             .hdr_ = hdr, .initialized_ = true});
        AppendCapturedPrefilter(frame_, output, pyramid, environment, faceSize);
    }
    shared_morph_.Prepare(frame_.draws_);
    return frame_;
}

/**
 * @brief Paint a local Skia target of the supplied physical size without presenting.
 * @param view View being painted, exported or located in the compositor cache.
 * @param painter Borrowed paint callback that must stay alive until the recorded frame is consumed.
 * @param size Physical dimensions in pixels.
 * @param ratio Physical pixels per logical layout unit.
 * @param hdr Whether the target stores HDR color.
 * @return Borrowed Skia paint frame valid until the next compositor build.
 */
const Frame& Compositor::BuildSkia(
    const SkiaView&          view,
    const SkiaView::Painter& painter,
    PixelSize                size,
    float                    ratio,
    bool                     hdr) {
    Begin(size, ratio, hdr);
    const auto target = BeginPaint(*Find(view, true), size, true);
    frame_.skia_.push_back({target, &painter, ratio, 0, 0});
    return frame_;
}

/**
 * @brief Find an image slot, creating the View's stable identity on first paint.
 * @param view View being painted, exported or located in the compositor cache.
 * @param create Whether to allocate a cache entry when the view has no slot.
 * @return Borrowed cache entry, or null if none exists and creation is disabled.
 */
ViewImage* Compositor::Find(const View& view, bool create) {
    if (!view.backing_key_) {
        if (!create) {
            return nullptr;
        }
        view.backing_key_ = std::make_shared<const std::byte>();
    }
    if (create) {
        return &images_.try_emplace(view.backing_key_).first->second;
    }
    const auto found = images_.find(view.backing_key_);
    return found == images_.end() ? nullptr : &found->second;
}

/**
 * @brief Append a frame slot for an immutable or writable backing image.
 * @param target Destination selected for this pass.
 * @return Index of the newly recorded target within the frame.
 */
unsigned Compositor::AddTarget(FrameTarget target) {
    const auto index = static_cast<unsigned>(frame_.targets_.size());
    frame_.targets_.push_back(std::move(target));
    return index;
}

/**
 * @brief Produce display color directly from a scene with opaque coverage.
 * @param target Full-size image that will be presented as a replacement.
 * @param output Tone mapping and exposure requested for the canvas.
 * @param standalone Whether this private View may resolve directly into the final output.
 */
void Compositor::EncodeSceneSamples(
    unsigned               target,
    const OutputTransform& output,
    bool                   standalone) {
    const bool toneMapped = output.tone_mapping_ != ToneMapping::NONE;
    // Only the linear glass backdrop may precede the final camera raster. Other consumers,
    // including planar reflections and temporal accumulation, keep the linear composition path.
    // Both supported forward curves can encode the sky and glass after that linear capture.
    if (frame_.passes_.empty() || frame_.passes_.size() > (toneMapped ? 2 : 1) ||
        pending_.size() != 1 || (!standalone && frame_.targets_[target].samples_ <= 1)) {
        return;
    }
    auto* draw = std::get_if<DrawPass>(&frame_.passes_.back());
    if (!draw || draw->target_ != target || draw->clear_color_.a_ != 1.0f ||
        draw->screen_lighting_ ||
        (draw->transmission_start_ &&
         (!toneMapped || *draw->transmission_start_ == draw->first_))) {
        return;
    }
    if (frame_.passes_.size() == 2) {
        const auto* backdrop = std::get_if<DrawPass>(&frame_.passes_.front());
        if (!backdrop || !backdrop->transmission_backfaces_only_ ||
            draw->transmission_source_ != backdrop->target_) {
            return;
        }
    }

    // The opaque clear keeps destination alpha at one throughout ordinary source-over.
    // A private opaque canvas can therefore blend display colors directly.
    const auto entries   = std::span{frame_.draws_}.subspan(draw->first_, draw->count_);
    const bool supported = std::ranges::all_of(entries, [&](const Draw& item) {
        const auto& material = item.Material();
        const auto  topology = item.Topology();
        /*
         * Opaque point sprites already run the scene fog shader. Encode before
         * fog on a private canvas so a linear byte attachment cannot quantize
         * dark particles or apply the transfer function after the fog blend.
         */
        if (topology == PrimitiveTopology::POINTS) {
            return standalone && !toneMapped && !material.Transparent() &&
                   !item.AlphaToCoverage() && !material.alpha_hash_ && !item.reflector_;
        }
        // Basic's default mode samples texture and vertex alpha. The untextured white fallback
        // is also opaque when neither vertex colors nor active morphs can supply coverage.
        const bool opaqueBasic = !material.UsesSurfaceShader() &&
                                 (material.UnlitAlphaThreshold() >= -1.0f ||
                                  (!material.map_ && material.color_.a_ == 1.0f &&
                                   item.geometry_->Colors().empty() && item.Morph().empty()));
        // Native thin lines and wireframes share the sRGB canvas transfer with triangles.
        // The tone-mapped private output currently uses only triangle shaders.
        const bool canvasTopology = topology == PrimitiveTopology::TRIANGLES ||
                                    (!toneMapped && (item.geometry_->IsLine() || item.Wireframe()));
        /*
         * Unlit, diffuse and Phong surfaces encode the straight source color
         * before applying coverage. The opaque canvas can then blend those
         * display values directly without an extra full-screen conversion.
         *
         * A wireframe retains its triangle geometry but submits line segments.
         * Apply the same display-space blend as other canvas lines, including
         * repeated translucent edges shared by adjacent triangles.
         */
        /*
         * An additive sprite over an opaque display target keeps alpha
         * saturated. Blend its encoded color in the same space as the
         * other canvas draws, leaving HDR and multi-view passes linear.
         */
        const auto blend = material.RasterBlendMode();
        const bool canvasBlend = standalone && !toneMapped && canvasTopology &&
                                 ((!material.UsesSurfaceShader() && blend == MaterialBlendMode::ADDITIVE) ||
                                  (blend == MaterialBlendMode::NORMAL &&
                                   (!material.UsesSurfaceShader() || material.Phong() || material.Diffuse())));
        /*
         * A live cube changes the Basic shader variant but not the
         * receiver's coverage. Its surface shader supports the same
         * display transfer, so keep other draws on their original path.
         */
        const bool opaqueMirror = standalone && !toneMapped && item.cube_target_ &&
                                  !material.Lit() && material.MappedUnlit() &&
                                  !material.Transparent() && material.UnlitAlphaThreshold() >= -1.0f;
        /*
         * View-space shading applies the display transfer before fog in each
         * backend. Keeping opaque triangles on that path avoids quantizing
         * dark colors to linear RGBA8 and blending fog in the wrong space.
         */
        const bool opaqueViewShaded = standalone && !toneMapped && material.ViewShaded() &&
                                      topology == PrimitiveTopology::TRIANGLES &&
                                      !material.Transparent() && material.Opacity() == 1.0f;
        return canvasTopology && !item.reflector_ && (!material.Transparent() || canvasBlend) &&
               !item.AlphaToCoverage() && !material.alpha_hash_ &&
               (material.Lit() || opaqueBasic || opaqueMirror || opaqueViewShaded || canvasBlend ||
                (toneMapped && item.environment_background_));
    });
    if (!supported) {
        return;
    }

    if (toneMapped && frame_.lighting_[draw->lighting_].raster_.fog_.color_.w != 0) {
        // Use the full linear path when the fog parameters are already occupied.
        return;
    }

    std::optional<DrawPass> capture;
    if (draw->transmission_start_) {
        // The display raster can read glass only after an opaque linear capture. Reuse the
        // existing rear-glass capture when present. Otherwise borrow the same opaque packets.
        if (!draw->transmission_source_) {
            const auto& beauty = frame_.targets_[target];
            // The full auxiliary resolve can supply its own refraction mip chain. A clipped
            // capture would mix pixels outside the view rectangle when downsampling.
            const bool wholeBackdrop =
                draw->clip_ == PixelRect{0, 0, beauty.size_.width_, beauty.size_.height_};
            const auto backdrop = AddTarget(
                {.size_                  = beauty.size_,
                 .image_                 = {},
                 .hdr_                   = true,
                 .samples_               = std::max(4u, beauty.samples_),
                  .transmission_backdrop_ = wholeBackdrop});
            capture          = *draw;
            capture->target_ = backdrop;
            capture->count_  = *draw->transmission_start_ - draw->first_;
            capture->transmission_start_.reset();
            draw->transmission_source_ = backdrop;
        }
        // The display preset covers the linear backdrop too, including a rear capture that
        // the scene planner recorded before the display resolve was selected.
        frame_.targets_[*draw->transmission_source_].mirrored_msaa_ = true;
        // The linear capture retains the original lighting block. Only the beauty raster
        // sees the display curve, while both still use the same geometry and shadow map.
        const auto displayLighting = frame_.lighting_.size();
        frame_.lighting_.push_back(frame_.lighting_[draw->lighting_]);
        draw->lighting_ = displayLighting;
    }

    // Solid display-space clears receive the transfer function before the raster resolve.
    // The material curve applies only to fragments that the scene actually draws.
    const auto encode = [](float value) {
        const float linear = std::max(value, 0.0f);
        return linear < 0.0031308f ? 12.92f * linear
                                   : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    };
    auto& clear = draw->clear_color_;
    clear       = {encode(clear.r_), encode(clear.g_), encode(clear.b_), clear.a_};
    // Blend fog after converting the surface to display space.
    auto& fog  = frame_.lighting_[draw->lighting_].raster_.fog_;
    fog.color_ = {encode(fog.color_.r), encode(fog.color_.g), encode(fog.color_.b), fog.color_.w};
    fog.EncodeBeforeResolve(output.tone_mapping_, output.exposure_);
    const bool singleRaster = frame_.passes_.size() == 1 && !draw->transmission_start_;
    if (capture) {
        frame_.passes_.insert(frame_.passes_.begin(), std::move(*capture));
    }

    auto& attachment          = frame_.targets_[target];
    attachment.srgb_resolved_ = true;
    if (standalone) {
        /*
         * A private paint resolves directly to the output. No later pass
         * needs an additional single-sample copy of the scene color.
         */
        attachment.hdr_ = false;

        /*
         * Explicit mirrored coverage also requests consistent byte rounding.
         * Keep the native tile resolve for regular Views and for passes whose
         * multisample color or depth will be consumed before the final draw.
         */
        attachment.canvas_average_ = attachment.mirrored_msaa_ && attachment.samples_ == 4 &&
                                     !attachment.sample_depth_ && singleRaster;
        attachment.initialized_ = false;
        attachment.image_.reset();
        pending_.back().second.target_ = {};
        frame_.output_target_          = target;
    } else {
        pending_.back().second.target_.srgb_resolved_ = true;
    }
}

/**
 * @brief Decode a retained display resolve when it is sampled for linear composition.
 * @param source Retained scene image selected by layout.
 * @return A sampleable linear image that preserves the decoded fractional RGB values.
 */
unsigned Compositor::LinearSource(unsigned source) {
    const auto& image = frame_.targets_[source];
    if (!image.srgb_resolved_) {
        return source;
    }
    // Display bytes decoded directly to a linear byte target lose shadow detail.
    const auto linear = AcquireScratch(frame_, image.size_, true, std::array{source});
    frame_.passes_.emplace_back(OutputPass{source, linear, {}, true});
    return linear;
}

/**
 * @brief Compose both endpoints at full View size before mixing their premultiplied images.
 * @param view Transition to evaluate.
 * @param bounds Logical endpoint layout rectangle.
 * @param region Physical View extent and origin.
 * @return Index of the mixed target or the selected endpoint.
 */
unsigned Compositor::ComposeTransition(const TransitionView& view, Rect bounds, PixelRect region) {
    const auto held = frame_.occupied_scratch_.size();
    // The first image remains live while drawing the second. Nested effects cannot reuse either
    // endpoint until the transition's resolve has been recorded.
    const auto compose = [&](const View& endpoint) {
        const auto slot = AcquireScratch(frame_, region.Size(), frame_.Hdr(), {});
        frame_.occupied_scratch_.push_back(slot);
        frame_.passes_.emplace_back(ClearPass{slot, transparent});
        Visit(endpoint, bounds, region, CompositionTarget{slot, region});
        return slot;
    };
    const float progress = view.Progress();
    if (progress == 0 || progress == 1) {
        // Keep the hidden endpoint's backing ready for a later compose-only progress change.
        if (update_) {
            Visit(progress == 0 ? view.To() : view.From(), bounds, region, std::nullopt);
        }
        const auto result = compose(progress == 0 ? view.From() : view.To());
        frame_.occupied_scratch_.resize(held);
        return result;
    }
    const auto  from   = compose(view.From());
    const auto  to     = compose(view.To());
    const auto  result = AcquireScratch(frame_, region.Size(), frame_.Hdr(), {});
    const auto& mask   = view.Mask();
    frame_.passes_.emplace_back(
        TransitionPass{from, to, result, mask, {progress, view.Threshold(), mask ? 1.0f : 0.0f}});
    frame_.occupied_scratch_.resize(held);
    return result;
}

/**
 * @brief Stage a backing image compatible with the desired physical size and color format.
 * @param image Image to upload, export or replace in the current operation.
 * @param size Physical dimensions in pixels.
 * @param skia Ganesh state or the setting selecting Skia-compatible backing storage.
 * @param backdrop Whether a copy of the already composed backdrop is needed for the paint pass.
 * @param projection Camera to publish alongside this 3D image.
 * @param sampleDepth Whether to retain depth for a later effect or compose operation.
 * @param forceHdr Whether this view needs floating-point storage even for a byte output frame.
 * @return Frame target index for the staged backing image.
 */
unsigned Compositor::BeginPaint(
    ViewImage&                     image,
    PixelSize                      size,
    bool                           skia,
    bool                           backdrop,
    std::optional<DepthProjection> projection,
    bool                           sampleDepth,
    bool                           forceHdr) {
    // A depth-usage upgrade can replace a native texture just like a resize. Give it a new key
    // so rejecting the new paint leaves the previously published texture available.
    const bool hdr = forceHdr || frame_.Hdr();
    const bool reuse =
        image.target_.image_ && image.target_.size_ == size && image.target_.hdr_ == hdr &&
        (!sampleDepth || image.target_.sample_depth_);
    FrameTarget attachment{
        .size_         = size,
        .image_        = reuse ? image.target_.image_ : std::make_shared<const std::byte>(),
        .hdr_          = hdr,
        .skia_         = skia,
        .initialized_  = reuse,
        .sample_depth_ = sampleDepth};
    const auto target       = AddTarget(attachment);
    attachment.initialized_ = true;
    pending_.emplace_back(
        &image, ViewImage{std::move(attachment), backdrop, pixel_ratio_, size, projection});
    return target;
}

/**
 * @brief Publish updated images after submission, or discard backing images touched on
 * failure.
 * @param submitted Whether the submission completed successfully enough to publish its staged
 * images.
 * @param mayHaveFailedWrites Whether a failed submission may have modified target images.
 */
void Compositor::Finish(bool submitted, bool mayHaveFailedWrites) noexcept {
    volume_layer_.Finish(submitted);
    saved_.Finish(frame_, submitted, mayHaveFailedWrites);
    cube_captures_.Finish(frame_, submitted, mayHaveFailedWrites);
    // Publish retained targets together after submission. Before that point composition must see
    // only completed content.
    for (auto& [image, painted] : pending_) {
        if (submitted) {
            image->lod_history_.Accept(std::move(painted.lod_history_));
            painted.lod_history_ = std::move(image->lod_history_);
            *image = std::move(painted);
        } else if (mayHaveFailedWrites && painted.target_.image_) {
            // A partial write can invalidate a previously published sum or View attachment.
            image->outline_masks_.clear();
            if (painted.object_outline_ && image->object_outline_ &&
                painted.object_outline_->image_ == image->object_outline_->image_) {
                image->object_outline_.reset();
            }
            image->occlusion_guide_.reset();
            if (painted.taa_) {
                image->taa_.reset();
            }
            if (painted.indirect_ && image->indirect_) {
                // The staged write may have changed the spare's native contents or layout.
                image->indirect_->spare_ = {};
            }
            if (painted.reflection_ && image->reflection_) {
                image->reflection_->spare_ = {};
            }
            if (image->target_.image_ == painted.target_.image_) {
                auto history = std::move(image->lod_history_);
                *image = {};
                image->lod_history_ = std::move(history);
            }
        }
    }
    pending_.clear();
    for (auto* history : pending_history_) {
        history->Finish(submitted);
    }
    pending_history_.clear();
}

/**
 * @brief Drop all renderer-local temporal history, for example at a camera cut.
 */
void Compositor::ResetPostProcessingHistory() noexcept {
    histories_.clear();
    for (auto& entry : images_) {
        entry.second.taa_.reset();
        entry.second.indirect_.reset();
        entry.second.reflection_.reset();
    }
}

/**
 * @brief Prepare a View or frame history alongside the existing backing image cache.
 * @param owner The View identity to which the history belongs.
 * @param scope Position of the stack in composition.
 * @param effects Current effects in order.
 * @param srgb Whether the input has already been converted to sRGB.
 * @return Scoped history, or null for stacks without temporal state.
 */
TemporalStack* Compositor::PrepareHistory(
    const View&                 owner,
    TemporalScope             scope,
    std::span<const PostEffect> effects,
    bool                        srgb) {
    const bool temporal = TemporalStack::NeedsHistory(effects);
    auto entry = owner.backing_key_ ? histories_.find(owner.backing_key_) : histories_.end();
    if (entry == histories_.end()) {
        if (!temporal || preview_effects_) {
            return nullptr;
        }
        // Lazy identity also covers a root with no drawable content.
        if (!owner.backing_key_) {
            owner.backing_key_ = std::make_shared<const std::byte>();
        }
        entry = histories_.try_emplace(owner.backing_key_).first;
    }
    auto& stack = entry->second[static_cast<std::size_t>(scope)];
    if (!temporal && !stack.HasHistory()) {
        return nullptr;
    }
    stack.Begin(effects, srgb, preview_effects_);
    if (!preview_effects_) {
        pending_history_.push_back(&stack);
    }
    return &stack;
}

/**
 * @brief Resolve layout, optionally paint content, and optionally blend into the parent.
 * @param view View being painted, exported or located in the compositor cache.
 * @param parent Parent layout bounds used to position the view.
 * @param parentClip Inherited clip rectangle in parent coordinates.
 * @param parentTarget Frame target receiving the view composition.
 * @param screenRoot Whether this view forms the screen composition root.
 * @param directSource Receives the verified full-size root image when blending would be identity.
 * @param finalOutline Defers the standalone scene contour until after the final effect stack.
 */
void Compositor::Visit(
    const View&                      view,
    Rect                             parent,
    PixelRect                        parentClip,
    std::optional<CompositionTarget> parentTarget,
    bool                             screenRoot,
    std::optional<unsigned>*         directSource,
    OutlineComposition*              finalOutline) {
    // A hidden subtree emits no work; its retained images remain available when visibility returns.
    if (!view.visible_) {
        return;
    }
    const auto* group            = dynamic_cast<const ViewGroup*>(&view);
    const auto* transition       = dynamic_cast<const TransitionView*>(&view);
    const bool  standaloneUpdate = screenRoot && !parentTarget && !group;
    Rect        bounds           = parent;
    const auto  local            = view.Bounds();
    if (local) {
        bounds = {
            standaloneUpdate ? 0 : parent.x_ + local->x_,
            standaloneUpdate ? 0 : parent.y_ + local->y_,
            local->width_,
            local->height_};
    }
    const auto clip = ClipTo(bounds, parentClip, pixel_ratio_);
    // A standalone update paints the entire retained image, even if composition would clip it.
    if ((clip.width_ == 0 || clip.height_ == 0) && !standaloneUpdate) {
        return;
    }
    float saturation = 1;
    float opacity    = 1;
    // Luma and opacity retain linear, multiplicative contributions, so a single composite can fold
    // either filter chain.
    for (const auto& filter : view.Filters()) {
        if (filter.GetKind() == ViewFilter::Kind::GRAYSCALE) {
            saturation *= 1 - filter.Amount();
        } else {
            opacity *= filter.Amount();
        }
    }
    // Skip invisible composites. Update-only submissions still refresh the backing image for later
    // opacity changes.
    if (parentTarget && opacity == 0) {
        return;
    }
    const auto region = ToPixels(bounds, pixel_ratio_);
    if (region.width_ == 0 || region.height_ == 0) {
        return;
    }
    const auto effects = view.PostEffects();
    const bool directGroup =
        group && screenRoot && parentTarget && !local && view.Filters().empty() && effects.empty();
    if (transition || (group && (directGroup || !parentTarget))) {
        // Layout is meaningful even when this group owns no raster attachment.
        auto* record         = Find(view, true);
        record->layout_size_ = region.Size();
        record->pixel_ratio_ = pixel_ratio_;
    }
    if (directGroup) {
        static_cast<void>(PrepareHistory(view, TemporalScope::VIEW, effects, false));
        // An unfiltered full-screen root can composite straight into the frame destination.
        const auto first = frame_.passes_.size();
        for (const auto& child : group->Children()) {
            Visit(*child, bounds, clip, parentTarget);
        }
        /*
         * Independent scene views write their own retained images. Finish their
         * draws before opening the parent attachment so tiled GPUs need only
         * one load and store. Reject scratch images, effects and other producers
         * before moving any operation. Sibling blend order stays unchanged.
         */
        const auto count = frame_.passes_.size() - first;
        if (count < 4 || count != 2 * group->Children().size()) {
            return;
        }
        const auto layers = count / 2;
        for (std::size_t i = 0; i < layers; ++i) {
            const auto* draw  = std::get_if<DrawPass>(&frame_.passes_[first + 2 * i]);
            const auto* blend = std::get_if<CompositePass>(&frame_.passes_[first + 2 * i + 1]);
            if (!draw || !blend || blend->target_ != parentTarget->index_ ||
                blend->source_ != draw->target_ || draw->target_ == parentTarget->index_ ||
                !frame_.targets_[draw->target_].image_ ||
                !dynamic_cast<const SceneView*>(group->Children()[i].get())) {
                return;
            }
        }
        deferred_layers_.clear();
        deferred_layers_.reserve(layers);
        for (std::size_t i = 0; i < layers; ++i) {
            const auto offset = first + 2 * i;
            deferred_layers_.push_back(std::get<CompositePass>(frame_.passes_[offset + 1]));
            if (i != 0) {
                frame_.passes_[first + i] = std::move(frame_.passes_[offset]);
            }
        }
        for (std::size_t i = 0; i < layers; ++i) {
            frame_.passes_[first + layers + i] = deferred_layers_[i];
        }
        return;
    }
    const auto* skia        = dynamic_cast<const SkiaView*>(&view);
    const auto* scene       = dynamic_cast<const SceneView*>(&view);
    bool paintSkia = update_ && skia && skia->GetPainter();
    std::optional<ViewImage::SkiaPaint> skiaPaint;
    if (paintSkia && skia->CacheEnabled()) {
        skiaPaint = ViewImage::SkiaPaint{skia->revision_,
                                        bounds.x_ * pixel_ratio_ - region.x_,
                                        bounds.y_ * pixel_ratio_ - region.y_,
                                        bounds.width_, bounds.height_};
        const auto* image = Find(view, false);
        paintSkia = !image || !image->target_.image_ || image->target_.size_ != region.Size() ||
                    image->target_.hdr_ != frame_.Hdr() || image->pixel_ratio_ != pixel_ratio_ ||
                    image->skia_paint_ != skiaPaint;
    }
    const bool paints = paintSkia || (update_ && (scene || dynamic_cast<const CanvasView*>(&view)));
    const bool  screenScene = screenRoot && scene && !local && view.Filters().empty();
    float       rasterRatio = scene ? pixel_ratio_ * scene->ResolutionScale() : pixel_ratio_;
    std::optional<unsigned>        source;
    std::optional<DepthProjection> projection;
    std::span<const OutlineMask>   outlineMasks;

    /*
     * Compose and PNG export must see the same grid and camera as the last
     * accepted depth image even if the application has already edited the scene.
     */
    std::span<const CoordinatePass> coordinates;
    OutlineComposition             outline;
    const OcclusionGuide*          occlusionGuide = nullptr;
    bool                           hasBackdrop    = false;
    // Parent and transition targets already reserved by callers must survive this visit.
    const auto inheritedScratch = frame_.occupied_scratch_.size();
    const bool contoursEnabled =
        scene && !scene->VisualizesDepth() && scene->GetScene().object_outlines_enabled_;
    if (contoursEnabled) {
        outline.antialiasing_mode_ = scene->GetScene().object_outline_antialiasing_;
    }
    const auto borrowLayers = [&](const ViewImage& image) {
        coordinates = image.coordinates_;
        if (contoursEnabled && image.object_outline_) {
            outline.layer_ = AddTarget(*image.object_outline_);
        }
    };
    if (group) {
        // Nested groups own an independent clear even when siblings reuse the same scratch slot.
        std::optional<Color> groupClear;
        if (parentTarget) {
            // A group rebuilds its composite even during Compose(). Its children own the retained
            // content, so only the active chain of isolated groups needs intermediate color.
            source = AcquireScratch(frame_, region.Size(), frame_.Hdr(), {});
            frame_.occupied_scratch_.push_back(*source);
            groupClear = transparent;
            pending_.emplace_back(
                Find(view, true),
                ViewImage{.pixel_ratio_ = pixel_ratio_, .layout_size_ = region.Size()});
        }
        // Render children into the group's transparent image before applying the group's effects
        // and opacity.
        const auto groupTarget = source
            ? std::optional{CompositionTarget{*source, region, &groupClear}} : std::nullopt;
        for (const auto& child : group->Children()) {
            Visit(*child, bounds, region, groupTarget);
        }
        if (groupClear) {
            // Effects and the parent blend may still sample an empty group's reused image.
            frame_.passes_.emplace_back(ClearPass{*source, *groupClear});
        }
    } else if (transition) {
        if (parentTarget) {
            source = ComposeTransition(*transition, bounds, region);
        } else {
            // Separate View updates prepare both endpoints without running the blend.
            Visit(transition->From(), bounds, region, std::nullopt);
            Visit(transition->To(), bounds, region, std::nullopt);
        }
    } else if (paints) {
        // The raster can be smaller than the arranged rectangle. Preserve the logical camera
        // aspect, and composite the finished texture into the original placement below.
        auto raster = rasterRatio == pixel_ratio_ ? region : ToPixels(bounds, rasterRatio);
        if (raster.width_ == 0 || raster.height_ == 0) {
            // Already tiny Views keep their existing pixel grid rather than dropping coverage.
            raster = region;
            rasterRatio = pixel_ratio_;
        }
        const auto background = scene ? scene->GetScene().background_ : std::nullopt;
        hasBackdrop           = screenScene && parentTarget.has_value() && !background;
        if (scene) {
            const auto& camera = scene->Camera();
            projection.emplace(
                camera.NearPlane(), camera.DepthEffectFarPlane(), camera.IsOrthographic());
        }
        // Retain sampleable depth only for a scene that will use it after painting. A disabled
        // effect adds neither a depth store nor a fullscreen draw.
        const bool colorScene  = scene && !scene->VisualizesDepth();
        const bool ssrGuide    = colorScene && NeedsSsrGuide(effects);
        const bool sampleDepth = scene && std::ranges::any_of(effects, [](const auto& effect) {
                                     return effect.kind_ == PostEffect::BOKEH &&
                                            effect.parameters_[1] > 0 && effect.parameters_[2] > 0;
                                 });
        auto&      backing     = *Find(view, true);
        const auto clearColor  = background.value_or(hasBackdrop ? clear_color_ : transparent);
        const bool pixelated   = colorScene && scene->RenderPixelated().has_value();
        const bool outlines =
            colorScene && std::ranges::any_of(effects, [](const PostEffect& effect) {
                const auto& options = effect.OutlineSettings();
                return options && options->Enabled();
            });
        const bool needsOcclusionGuide = ssrGuide || (colorScene && NeedsAmbientGuide(effects));
        const auto taa                 = colorScene && !pixelated ? scene->Taa() : std::nullopt;
        std::optional<TaaInput> taaInput;
        if (taa && taa->accumulate_) {
            // The history belongs to one projection, one pixel grid and one cleared backdrop.
            const auto& camera   = scene->Camera();
            const auto [eye, aim, up] = camera.Pose();
            const auto  viewport = AsClip(bounds, raster, rasterRatio);
            taaInput                  = TaaInput{
                                 .scene_    = &scene->GetScene(),
                                 .revision_ = scene->taa_revision_,
                                 .pose_     = {eye.x_, eye.y_, eye.z_, aim.x_, aim.y_, aim.z_, up.x_, up.y_, up.z_},
                                 .bounds_   = camera.Bounds(bounds.width_ / bounds.height_),
                                 .viewport_ =
                                     {viewport.scale_x_, viewport.scale_y_, viewport.offset_x_, viewport.offset_y_},
                                 .clear_        = {clearColor.r_, clearColor.g_, clearColor.b_, clearColor.a_},
                                 .near_         = camera.NearPlane(),
                                 .far_          = camera.FarPlane(),
                                 .layers_       = camera.layers_.mask_,
                                 .orthographic_ = camera.IsOrthographic(),
                                 .object_outlines_enabled_ = scene->GetScene().object_outlines_enabled_,
                                 .high_quality_rendering_ =
                                     (ambient_occlusion_supported_ || indirect_light_supported_ ||
                                      screen_reflections_supported_) &&
                                     scene->GetScene().IsHighQualityRenderingEnabled(),
                                 .geometry_generation_ = Geometry::EditGeneration(),
                                 .override_material_   = scene->GetScene().override_material_,
                                 .environment_         = EnvironmentState::Capture(scene->GetScene(), true)
            };
        }
        const bool masksReady =
            !outlines || std::ranges::all_of(effects, [&](const PostEffect& effect) {
                const auto& options = effect.OutlineSettings();
                return !options || !options->Enabled() ||
                       std::ranges::any_of(backing.outline_masks_, [&](const OutlineMask& mask) {
                           return mask.Matches(*options);
                       });
            });
        const bool selectionsReady =
            !needsOcclusionGuide || std::ranges::all_of(effects, [&](const PostEffect& effect) {
                const auto* ssr = effect.SsrSettings();
                return !ssr || !ssr->Enabled() || !ssr->UsesSelection() ||
                       (backing.occlusion_guide_ && std::ranges::any_of(
                                                        backing.occlusion_guide_->selections_,
                                                        [&](const SsrSelection& selection) {
                                                            return selection.Matches(*ssr);
                                                        }));
            });
        // An accumulated shot already owns the beauty depth requested by its last SSR guide.
        const bool retainedSsrDepth = ssrGuide && backing.occlusion_guide_ &&
                                      backing.occlusion_guide_->ssr_depth_ &&
                                      NeedsSsrGuide(effects, true);
        const bool resume = masksReady && selectionsReady &&
                            (!needsOcclusionGuide ||
                             (backing.occlusion_guide_ &&
                              (backing.occlusion_guide_->target_.image_ ||
                               (!ssrGuide && !NeedsAmbientGuide(effects, true))))) && taaInput &&
                            backing.taa_ && backing.taa_->input_ == *taaInput &&
                            backing.target_.size_ == raster.Size() &&
                            backing.target_.sample_depth_ ==
                                (sampleDepth || retainedSsrDepth || !backing.coordinates_.empty()) &&
                            backing.pixel_ratio_ == pixel_ratio_ &&
                            backing.raster_ratio_.value_or(pixel_ratio_) == rasterRatio;
        if (resume && backing.taa_->completed_ == TaaHistory::sample_limit_) {
            // A stationary View has already integrated all offsets. Keep composing its image
            // without collecting scene draws or allocating accumulation targets.
            if (parentTarget) {
                source         = AddTarget(backing.target_);
                outlineMasks   = backing.outline_masks_;
                occlusionGuide = backing.occlusion_guide_ ? &*backing.occlusion_guide_ : nullptr;
                borrowLayers(backing);
            }
        } else {
            const bool linearColor =
                colorScene && (pixelated || outlines || taa || scene->Ssaa().samples_ > 1);
            source                  = BeginPaint(
                backing,
                raster.Size(),
                skia != nullptr,
                hasBackdrop,
                projection,
                sampleDepth,
                linearColor);
            if (skia) {
                pending_.back().second.skia_paint_ = skiaPaint;
                frame_.skia_.push_back(
                    {*source,
                     &skia->GetPainter(),
                     pixel_ratio_,
                     bounds.x_ * pixel_ratio_ - region.x_,
                     bounds.y_ * pixel_ratio_ - region.y_});
            } else {
                auto& staged = pending_.back().second;
                staged.layout_size_ = region.Size();
                staged.raster_ratio_ = rasterRatio;
                if (taaInput) {
                    staged.taa_ = resume ? *backing.taa_ : TaaHistory{.input_ = *taaInput};
                }
                AppendContent(
                    view, bounds, {*source, raster}, rasterRatio, clearColor, effects, backing, staged,
                    contoursEnabled ? &outline.plan_ : nullptr);
                outline.previous_ = backing.object_outline_ ? &*backing.object_outline_ : nullptr;
                outline.staged_   = &staged;
                coordinates    = staged.coordinates_;
                outlineMasks   = staged.outline_masks_;
                occlusionGuide = staged.occlusion_guide_ ? &*staged.occlusion_guide_ : nullptr;
            }
        }
        // Compose-only uses the last successfully published image. An unpainted view has no
        // sampleable texture.
    } else if (parentTarget) {
        if (const auto* image = Find(view, false); image && image->target_.image_) {
            source      = AddTarget(image->target_);
            rasterRatio = image->raster_ratio_.value_or(pixel_ratio_);
            hasBackdrop = image->includes_backdrop_;
            projection  = image->projection_;
            outlineMasks = image->outline_masks_;
            occlusionGuide = image->occlusion_guide_ ? &*image->occlusion_guide_ : nullptr;
            borrowLayers(*image);
        }
    }

    std::vector<PostEffect> colorStorage;
    const auto colorEffects = outline.HasContour()
        ? DeferAntialiasing(effects, colorStorage, outline.antialiasing_) : effects;
    auto* const history = parentTarget
        ? PrepareHistory(view, TemporalScope::VIEW, colorEffects, false) : nullptr;
    bool deferred = false;
    if (parentTarget && source) {
        /*
         * Each guide reads the centered camera depth, never the depth of an
         * intermediate filter. Alternate scratch colors without resampling depth
         * into a private FBO or blending a common axis twice.
         */
        const auto compositeCoordinates = [&](unsigned color) {
            for (auto pass : coordinates) {
                const auto& input = frame_.targets_[color];
                pass.source_      = color;
                pass.depth_       = *source;
                pass.target_      = AcquireScratch(
                    frame_, input.size_, input.hdr_, std::array{color, *source});
                frame_.passes_.emplace_back(pass);
                color = pass.target_;
            }
            return color;
        };
        if (directSource) {
            // A retained scene image can feed tone mapping directly. Its ownership and publication
            // still follow the normal BeginPaint and Finish path.
            const auto contour = outline.Resolve(frame_);
            auto result = contour ? CompositeObjectOutline(frame_, *source, *contour) : *source;
            if (contour) {
                if (const auto antialias = outline.Antialiasing()) {
                    PostMask mask{rasterRatio};
                    result = AppendPostEffects(
                        frame_, result, std::span{&*antialias, 1}, mask, saved_, std::nullopt,
                        nullptr, preview_effects_);
                }
            }
            *directSource = compositeCoordinates(result);
            frame_.occupied_scratch_.resize(inheritedScratch);
            return;
        }
        auto* const pendingClear = parentTarget->pending_clear_;
        if (screenScene && hasBackdrop && pendingClear) {
            // The full-screen scene already composited against the renderer's background.
            *pendingClear = transparent;
        }
        PostMask mask{rasterRatio};
        auto     filtered = AppendPostEffects(
            frame_,
            LinearSource(*source),
            colorEffects,
            mask,
            saved_,
            std::nullopt,
            history,
            preview_effects_,
            projection,
            outlineMasks,
            occlusionGuide);
        mask.Reset(frame_);
        const auto destination = RelativeTo(region, parentTarget->region_);
        const auto visible     = RelativeTo(clip, parentTarget->region_);
        deferred               = finalOutline && outline.HasContour();
        std::optional<unsigned> contour;
        if (deferred) {
            // The final scene stack will run Sobel and AA. Keep its first mask reserved.
            *finalOutline = std::move(outline);
        } else {
            contour = outline.Resolve(frame_);
            if (contour) {
                if (const auto antialias = outline.Antialiasing()) {
                    filtered = CompositeObjectOutline(frame_, filtered, *contour);
                    filtered = AppendPostEffects(
                        frame_,
                        filtered,
                        std::span{&*antialias, 1},
                        mask,
                        saved_,
                        std::nullopt,
                        nullptr,
                        preview_effects_);
                    contour.reset();
                }
            }
        }
        /*
         * Resolve analytic coverage at the final local pixel grid. The parent
         * then clips and fades the entire View, including the construction planes.
         */
        filtered = compositeCoordinates(filtered);

        // A filtered View applies opacity to scene color and contours as one image. Otherwise
        // both layers can blend directly into its parent without another temporary attachment.
        if (contour && (saturation != 1.0f || opacity != 1.0f)) {
            filtered = CompositeObjectOutline(frame_, filtered, *contour);
            contour.reset();
        }
        // Siblings share the same token. Later layers must load the first blend.
        const auto clear = pendingClear ? std::exchange(*pendingClear, std::nullopt) : std::nullopt;
        frame_.passes_.emplace_back(CompositePass{
            .source_      = filtered,
            .target_      = parentTarget->index_,
            .destination_ = destination,
            .clip_        = visible,
            .grayscale_   = 1 - saturation,
            .opacity_     = opacity,
            .clear_       = clear});
        if (contour) {
            frame_.passes_.emplace_back(
                CompositePass{*contour, parentTarget->index_, destination, visible, 0, 1});
        }
    } else {
        // Update-only calls retain the layer for later composition or View PNG export.
        static_cast<void>(outline.Resolve(frame_));
    }
    // The parent composite is the final reader. A later sibling can borrow the same attachment.
    if (!deferred) {
        frame_.occupied_scratch_.resize(inheritedScratch);
    }
}

/**
 * @brief Create a non-depth-writing draw bound to this View's visible environment.
 * @param scene Scene whose clear color is the fallback for an unavailable sky.
 * @return Sky packet ready for the camera projection, or empty when only a clear is needed.
 */
std::optional<Draw> Compositor::PrepareEnvironmentBackground(const Scene& scene) {
    const auto& environment = scene.background_environment_;
    if (!environment) {
        return std::nullopt;
    }
    const auto capture = environment->capture_
                             ? cube_captures_.Sample(frame_, *environment->capture_, false)
                             : std::nullopt;
    if (!capture && !environment->Atlas()) {
        // A renderer-local cube can be assigned before it has successfully painted.
        return std::nullopt;
    }

    /*
     * Blurred backgrounds use the lighting atlas. Only a bound detailed sky can select
     * box-filtered levels, including when the device cannot fit the larger allocation.
     */
    const float       blur = std::isfinite(scene.background_blurriness_)
                                 ? std::clamp(scene.background_blurriness_, 0.0f, 1.0f)
                                 : 0.0f;
    static const auto cube = Geometry::Box();
    MeshBasicMaterial material;
    material.color_.r_   = std::max(0.0f, scene.background_intensity_);
    material.side_       = MaterialSide::BACK;
    material.depth_test_ = false;
    material.fog_        = false;
    material.unlit_.environment_.env_map_ =
        environment->Background(maximum_texture_extent_, blur > 0.0f);
    material.unlit_.environment_.env_map_rotation_ = scene.BackgroundRotation();
    const bool detailed = environment->detailed_background_binding_ &&
                          material.unlit_.environment_.env_map_ == environment->detailed_background_binding_;
    return Draw{
        .geometry_               = cube,
        .material_               = std::move(material),
        .transform_              = Matrix{1},
        .model_                  = Matrix{1},
        .environment_background_ = true,
        .background_filter_      = detailed ? -float(environment->sky_last_mip_) : blur,
        .cube_target_            = capture};
}

/**
 * @brief Prepare this drawable View's 3D or canvas commands in local coordinates.
 * @param view View being painted, exported or located in the compositor cache.
 * @param bounds Resolved view bounds used to clip and position drawing commands.
 * @param target Destination selected for this pass.
 * @param rasterRatio Physical target pixels per logical point.
 * @param clearColor Initial straight linear color before painting.
 * @param effects Effective stack requesting additional scene inputs for this View.
 * @param previous Previous completed image for this View.
 * @param next Image staged for this paint and eventual publication.
 * @param objectOutlines Optional contour plan to execute after the View's postprocessing.
 */
void Compositor::AppendContent(
    const View&                 view,
    Rect                        bounds,
    CompositionTarget           target,
    float                       rasterRatio,
    Color                       clearColor,
    std::span<const PostEffect> effects,
    const ViewImage&            previous,
    ViewImage&                  next,
    std::optional<ObjectOutlines>* objectOutlines) {
    const PixelRect clip{0, 0, target.region_.width_, target.region_.height_};
    if (const auto* scene = dynamic_cast<const SceneView*>(&view)) {
        const auto                  first         = frame_.draws_.size();
        const auto                  lightingIndex = frame_.lighting_.size();
        auto&                       lighting      = frame_.lighting_.emplace_back();
        std::unique_ptr<ShadowPlan> shadows;
        next.lod_history_.Begin(scene->GetScene(), scene->Camera());
        const bool inspectDepth = scene->VisualizesDepth();
        const auto background =
            inspectDepth ? std::nullopt : PrepareEnvironmentBackground(scene->GetScene());
        const auto pixelated = inspectDepth ? std::nullopt : scene->RenderPixelated();
        // A minimum-one-pixel point expands further in clip space in the reduced raster.
        const auto cullingRaster =
            pixelated ? PixelatedRasterSize(clip.Size(), *pixelated) : clip.Size();
        // Devices without sampleable lighting guides keep the ordinary scene and its culling.
        auto indirect = indirect_light_supported_ && !inspectDepth
                            ? scene->ScreenSpaceIndirectLight() : std::nullopt;
        auto reflections = screen_reflections_supported_ && !inspectDepth
                               ? scene->ScreenSpaceReflections() : std::nullopt;
        if (indirect && indirect->downsample_ == 2 && indirect->half_resolution_sample_limit_) {
            // Match the half-resolution grid's edge rounding before choosing the cheaper gather.
            const auto halfWidth  = (std::uint64_t(cullingRaster.width_) + 1) / 2;
            const auto halfHeight = (std::uint64_t(cullingRaster.height_) + 1) / 2;
            if (halfWidth * halfHeight > indirect->half_resolution_sample_limit_) {
                indirect->downsample_ = 4;
            }
        }
        // World-space emitter integration also tests off-camera triangles as occluders.
        // With no possible world emitter, only visible screen samples contribute. Keep normal
        // camera culling even when the scene's high-quality preset requests mesh emission.
        const bool diffuseEmitters =
            indirect && indirect->strength_ > 0 && indirect->mesh_emitters_;
        const bool specularEmitters =
            reflections && reflections->strength_ > 0 && reflections->world_space_emitters_;
        // The diffuse proxy evaluates analytic lights. Keep screen/IBL when a scene
        // environment would give the captured surface a different radiance.
        const bool specularLitSurfaces =
            reflections && reflections->strength_ > 0 && reflections->world_space_lit_surfaces_ &&
            (!scene->GetScene().environment_ || scene->GetScene().environment_intensity_ <= 0);
        const bool preserveOffscreen =
            specularLitSurfaces ||
            ((diffuseEmitters || specularEmitters) && MayHaveWorldEmitters(scene->GetScene()));
        auto occlusion = ambient_occlusion_supported_ && !inspectDepth
                             ? scene->ScreenSpaceAmbientOcclusion() : std::nullopt;
        /*
         * Auxiliary lighting targets expect point coverage in every guide.
         * Keep these passes and depth inspection on the portable projector.
         */
        const int volumeExtent = inspectDepth || pixelated || occlusion || reflections || indirect
                                     ? 0 : volume_texture_extent_;
        const auto range = AppendSceneDraws(
            scene->GetScene(),
            scene->Camera(),
            bounds.width_ / bounds.height_,
            AsClip(bounds, target.region_, rasterRatio),
            cullingRaster,
            frame_.targets_[target.index_].size_,
            preserveOffscreen,
            rasterRatio,
            bounds.height_,
            frame_.draws_,
            frame_.raster_materials_,
            lighting,
            shadows,
            previous.lod_history_,
            next.lod_history_,
            false,
            background ? &*background : nullptr,
            false,
            !inspectDepth && scene->HighQualityShadows(),
            volumeExtent,
            inspectDepth || cube_capture_ ? nullptr : &next.coordinates_);

        /*
         * A grid-only scene still needs a real far depth clear. When a retained
         * color first gains a readable depth attachment, isolate that upgrade
         * under a fresh key until the GPU accepts this paint.
         */
        if (!next.coordinates_.empty()) {
            auto& image = frame_.targets_[target.index_];
            if (image.initialized_ && !previous.target_.sample_depth_) {
                image.image_        = std::make_shared<const std::byte>();
                image.initialized_  = false;
                next.target_.image_ = image.image_;
            }
            image.sample_depth_        = true;
            next.target_.sample_depth_ = true;
        }
        auto count             = range.count_;
        auto transmissionStart = range.transmission_start_;
        // Resolve on the submission owner. Other renderers may have different captures
        // for the same material, and a recording cube must not sample its writable image.
        if (!cube_captures_.Empty()) {
            for (auto& draw : std::span{frame_.draws_}.subspan(first, count)) {
                const auto* environment = draw.Material().EnvironmentParameters();
                if (!draw.environment_background_ && environment && environment->env_map_ &&
                    environment->env_map_->capture_) {
                    draw.cube_target_ =
                        cube_captures_.Sample(frame_, *environment->env_map_->capture_, false);
                }
            }
        }
        const bool ambientGuide = !inspectDepth && NeedsAmbientGuide(effects);
        const bool ssrGuide = !inspectDepth && NeedsSsrGuide(effects);
        const bool needsOcclusionGuide = ambientGuide || ssrGuide;
        // Empty scenes still resolve depth to the far plane when a downstream pass reads it.
        if (count == 0 && !inspectDepth && !needsOcclusionGuide &&
            !frame_.targets_[target.index_].sample_depth_) {
            // Uniform clear color has no coverage to integrate.
            next.taa_.reset();
            frame_.lighting_.pop_back();
            frame_.passes_.emplace_back(ClearPass{target.index_, clearColor});
            return;
        }
        /*
         * Keep the high-quality BRDF for direct lighting or indirect transport.
         * Resolve this before mirror culling. Toggling AO alone must only
         * attenuate radiance, never change roughness or brighten a highlight.
         */
        const bool highQuality = scene->GetScene().IsHighQualityRenderingEnabled();
        lighting.diffuse_gradient_[0].w =
            highQuality && !inspectDepth && (scene->HighQualityShadows() || indirect || reflections)
                ? 1.0f : 0.0f;
        if (shadows) {
            // A View may retain ordinary direct shadows while independently testing AO or GI.
            const bool quality = !inspectDepth && scene->HighQualityShadows();
            shadows->uniforms_.raster_.x = static_cast<float>(clip.height_);
            shadows->uniforms_.raster_.w = quality ? 1.0f : 0.0f;
        }
        auto* shadowPlan = shadows.get();
        if (shadows) {
            frame_.shadow_plans_.push_back(std::move(shadows));
        }
        if (transmissionStart) {
            lighting.backdrop_uv_ = {1, 1, 0, 0};
        }
        std::optional<ScreenSpaceLightingPass> screenLighting;
        // Only collect beauty depth for SSR when a candidate mirror survived draw collection.
        // Inspecting the collected packets avoids traversing the scene a second time.
        const bool ssrBeauty =
            ssrGuide && NeedsSsrGuide(effects, true) &&
            std::ranges::any_of(
                std::span{frame_.draws_}.subspan(first, count), [](const Draw& item) {
                    return item.reflector_ && item.reflector_->Options().depth_fade_;
                });
        frame_.targets_[target.index_].sample_depth_ |= ssrBeauty;
        next.target_.sample_depth_ |= ssrBeauty;

        // Screen-lighting inputs come from the opaque prefix. Glass captures the resolved color
        // later, and depth inspection bypasses all lighting.
        const bool centerDepth = frame_.targets_[target.index_].sample_depth_;
        if (reflections || indirect || occlusion) {
            const auto draws     = std::span{frame_.draws_}.subspan(first, count);
            /*
             * Transmission planning already located the opaque boundary for
             * glass. Evaluate the fallback scan only for other scenes.
             */
            const auto opaqueCount = transmissionStart
                ? *transmissionStart - first
                : static_cast<std::size_t>(
                      std::ranges::find_if(draws, [](const Draw& draw) {
                          return draw.Material().Transparent();
                      }) - draws.begin());
            const auto opaque = draws.first(opaqueCount);
            if (reflections &&
                (reflections->strength_ == 0 || !std::ranges::any_of(opaque, [&](const Draw& draw) {
                     const auto* material = draw.Material().Standard();
                     /*
                      * A filtered GGX lobe can reflect the room even on rough
                      * conductors. The narrow trace still has a roughness cutoff.
                      */
                     return material &&
                            (material->metallic_roughness_map_ || material->roughness_ < 0.73f ||
                             reflections->prefilter_rough_reflections_);
                 }))) {
                reflections.reset();
            }
            const bool lit =
                (indirect || occlusion) &&
                std::ranges::any_of(opaque, [](const Draw& draw) { return draw.Material().Lit(); });
            if (indirect && (indirect->strength_ == 0 || !lit)) {
                indirect.reset();
            } else if (indirect && indirect->screen_diffuse_multibounce_) {
                /*
                 * The color buffer includes ambient and probe irradiance. Recycling that
                 * energy would brighten a room twice. Resolve the effective option on the
                 * local pass before history validation, leaving the Scene preset intact.
                 * A linear atlas encodes its rectangle count as -count - 1.
                 */
                const float rectangles = lighting.environment_.w;
                const bool  direct     = lighting.camera_.w > 0 || rectangles > 0 || rectangles < -1;
                indirect->screen_diffuse_multibounce_ =
                    direct && lighting.environment_.x <= 0 && lighting.ambient_ == glm::vec4{};
            }
            if (occlusion && (occlusion->strength_ == 0 || !lit)) {
                occlusion.reset();
            }
            if (reflections || indirect || occlusion) {
                frame_.targets_[target.index_].sample_depth_ = true;
                screenLighting.emplace(
                    ScreenSpaceLightingPass{
                        first + opaqueCount,
                        scene->Camera().NearPlane(),
                        scene->Camera().DepthEffectFarPlane(),
                        reflections,
                        indirect,
                        occlusion});
                if (preserveOffscreen &&
                    ((indirect && diffuseEmitters) ||
                     (reflections && (specularEmitters || specularLitSurfaces)))) {
                    // Diffuse transport is built in world coordinates before camera-only pruning.
                    auto emitters = std::make_shared<const EmissiveLighting>(
                        opaque,
                        world_occluder_partitions_,
                        indirect && diffuseEmitters ? &*indirect : nullptr,
                        WorldReflectionLighting{
                            .include_emitters_ = reflections && specularEmitters,
                            .lighting_ = reflections && specularLitSurfaces ? &lighting : nullptr,
                            .shadows_ = shadowPlan});
                    if (indirect && diffuseEmitters && emitters->HasDiffuse()) {
                        // Only diffuse sources are removed from the screen gather. The lit
                        // proxies share visibility storage without injecting that light into GI.
                        emitters->MarkSources(
                            std::span{frame_.draws_}.subspan(first, opaque.size()));
                        screenLighting->emitters_ = emitters;
                    }
                    if (reflections && emitters->HasReflections()) {
                        screenLighting->reflection_emitters_ = std::move(emitters);
                    }
                }
            }
        }
        if (preserveOffscreen && screenLighting) {
            // The world-space light list owns its triangles now. Remove only packets proven
            // outside the centered and jittered camera while preserving each light's cast list.
            const auto removed = PruneIndirectDraws(
                frame_.draws_,
                first,
                screenLighting->opaque_end_,
                CameraFrustum{lighting.world_to_clip_, cullingRaster},
                shadowPlan);
            count -= removed;
            screenLighting->opaque_end_ -= removed;
            if (transmissionStart) {
                *transmissionStart -= removed;
            }
        }
        if (transmissionStart && highQuality) {
            FindRefractionReceivers(
                std::span{frame_.draws_}.subspan(first, *transmissionStart - first), lighting);
        }
        auto& attachment = frame_.targets_[target.index_];
        attachment.sample_depth_ |= inspectDepth;
        const auto* taa = !cube_capture_ && scene->Taa() ? &*scene->Taa() : nullptr;
        const auto  ssaa =
            taa ? SsaaOptions{taa->samples_per_frame_, taa->unbiased_} : scene->Ssaa();
        const bool supersampled = !inspectDepth && !pixelated && (taa || ssaa.samples_ > 1);
        // The portable depth consumers sample a single-sample depth texture. Preserve their
        // geometry and transparency ordering by using that path for the entire View.
        attachment.samples_ =
            attachment.sample_depth_ || supersampled || pixelated ? 1 : scene->MsaaSamples();
        next.target_.samples_ = attachment.samples_;
        // Store the raster policy alongside the retained color so a compose-only submission
        // keeps the same backend attachment and does not discard its published pixels.
        attachment.mirrored_msaa_   = scene->GetScene().mirrored_msaa_;
        next.target_.mirrored_msaa_ = attachment.mirrored_msaa_;
        const auto& environment  = scene->GetScene().environment_;
        const auto  environmentTarget =
            environment && environment->capture_
                 ? cube_captures_.Sample(frame_, *environment->capture_, false)
                 : std::nullopt;
        const auto atlas = environment ? environment->Atlas() : nullptr;
        // A live environment can be bound before the first successful camera update.
        lighting.SetEnvironmentAtlas(
            environmentTarget || atlas, environmentTarget || (atlas && atlas->IsRgba16f()));
        DrawPass draw{
            target.index_,
            clip,
            first,
            count,
            lightingIndex,
            atlas,
            transmissionStart,
            screenLighting,
            shadowPlan,
            rasterRatio,
            bounds.height_,
            clearColor};
        draw.environment_target_ = environmentTarget;
        draw.transmission_backfaces_enabled_ = scene->GetScene().transmission_backfaces_enabled_;
        if (!inspectDepth) {
            AppendPlanarReflections(frame_, scene->GetScene(), scene->Camera(), draw,
                bounds.width_ / bounds.height_, AsClip(bounds, target.region_, rasterRatio));
        }
        if (needsOcclusionGuide) {
            // The mirror belongs to the beauty/depth pass and is hidden from SSR's normal render.
            const bool mirrorGuide = ssrBeauty && std::ranges::any_of(
                                                     std::span{frame_.draws_}.subspan(first, count),
                                                     [](const Draw& item) {
                                                         return item.reflection_depth_.has_value();
                                                     });
            const auto* beautyDepth = mirrorGuide ? &next.target_ : nullptr;
            next.occlusion_guide_   = AppendOcclusionGuide(
                frame_,
                draw,
                scene->Camera(),
                bounds.width_ / bounds.height_,
                AsClip(bounds, target.region_, rasterRatio),
                previous.occlusion_guide_ ? &*previous.occlusion_guide_ : nullptr,
                beautyDepth,
                ambientGuide && NeedsAmbientGuide(effects, true),
                !ssrGuide && !NeedsAmbientGuide(effects, true));

            // Build each receiver mask once for this paint. A later change to opacity or ray
            // settings can reuse it without re-rasterizing scene geometry.
            auto& selections = next.occlusion_guide_->selections_;
            for (const auto& effect : effects) {
                const auto* ssr = effect.SsrSettings();
                if (!ssr || !ssr->Enabled() || !ssr->UsesSelection() ||
                    std::ranges::any_of(selections, [&](const SsrSelection& mask) {
                        return mask.Matches(*ssr);
                    })) {
                    continue;
                }
                const SsrSelection* prior = nullptr;
                if (previous.occlusion_guide_) {
                    const auto& retained = previous.occlusion_guide_->selections_;
                    const auto found = std::ranges::find_if(retained, [&](const SsrSelection& mask) {
                        return mask.Matches(*ssr);
                    });
                    if (found != retained.end()) {
                        prior = &*found;
                    }
                }
                selections.emplace_back(AppendSsrSelection(frame_, draw, *ssr, prior));
            }
        }
        if (!inspectDepth) {
            // Record each unique silhouette with centered projection. Recoloring it during
            // composition uses the retained mask, including after TAA has converged.
            for (const auto& effect : effects) {
                const auto& options = effect.OutlineSettings();
                if (!options || !options->Enabled() ||
                    std::ranges::any_of(next.outline_masks_, [&](const OutlineMask& mask) {
                        return mask.Matches(*options);
                    })) {
                    continue;
                }
                const auto prior = std::ranges::find_if(
                    previous.outline_masks_,
                    [&](const OutlineMask& mask) { return mask.Matches(*options); });
                next.outline_masks_.emplace_back(AppendOutlineMask(
                    frame_,
                    draw,
                    options,
                    prior != previous.outline_masks_.end() ? &*prior : nullptr));
            }
        }
        if (inspectDepth) {
            // Depth visualization can skip secondary color captures.
            frame_.passes_.emplace_back(draw);
            frame_.passes_.emplace_back(
                DepthPreviewPass{
                    target.index_,
                    scene->Camera().NearPlane(),
                    scene->Camera().DepthEffectFarPlane(),
                    scene->Camera().IsOrthographic()});
            return;
        }
        // Draw a centered silhouette first. Blend into resolved beauty so the effect stays out
        // of transmission captures, supersampling history and native depth visualizations.
        if (objectOutlines) {
            objectOutlines->emplace(frame_, draw);
        }
        /*
         * Jittered samples must retain the rough GGX gather and spatial resolve.
         * Their color accumulation already supplies the temporal filter, so one
         * transient atlas can be overwritten by every offset without feedback.
         */
        if (supersampled && draw.screen_lighting_ && draw.screen_lighting_->reflections_ &&
            draw.screen_lighting_->reflections_->prefilter_rough_reflections_) {
            draw.screen_lighting_->reflections_->history_weight_ = 0;
            static_cast<void>(AppendReflectionHistory(frame_, draw, *scene, std::nullopt));
        }
        if (pixelated) {
            AppendRenderPixelated(frame_, draw, *pixelated, centerDepth);
        } else if (next.taa_) {
            AppendTemporalAa(frame_, draw, *taa, centerDepth, *next.taa_);
        } else if (supersampled && ssaa.samples_ > 1) {
            AppendSupersampling(frame_, draw, ssaa, centerDepth);
        } else {
            if (preview_effects_) {
                next.indirect_   = previous.indirect_;
                next.reflection_ = previous.reflection_;
            } else if (
                !supersampled && draw.screen_lighting_ && draw.screen_lighting_->indirect_ &&
                draw.screen_lighting_->indirect_->history_weight_ > 0) {
                // The opaque raster and its optional glass backdrop sample the same immutable
                // history. Publish the staging atlas once when the View update succeeds.
                next.indirect_ = AppendIndirectHistory(frame_, draw, *scene, previous.indirect_);
            }
            if (!preview_effects_ && !supersampled && draw.screen_lighting_ &&
                draw.screen_lighting_->reflections_) {
                const auto& reflection = *draw.screen_lighting_->reflections_;
                if (reflection.downsample_ > 1 || reflection.history_weight_ > 0 ||
                    reflection.prefilter_rough_reflections_) {
                    next.reflection_ =
                        AppendReflectionHistory(frame_, draw, *scene, previous.reflection_);
                }
            }
            AppendSceneRaster(frame_, draw);
        }
        return;
    }
    if (const auto* canvas = dynamic_cast<const CanvasView*>(&view)) {
        frame_.passes_.emplace_back(ClearPass{target.index_, clearColor});
        const auto first = frame_.canvas_.size();
        // Pack clipped rectangles in painter order so translucent instances preserve their
        // layering.
        for (const auto& shape : canvas->Canvas().Rectangles()) {
            const Rect rectangle{
                bounds.x_ + shape.bounds_.x_,
                bounds.y_ + shape.bounds_.y_,
                shape.bounds_.width_,
                shape.bounds_.height_};
            const auto visible = ClipTo(rectangle, target.region_, rasterRatio);
            if (visible.width_ > 0 && visible.height_ > 0) {
                const auto [width, height, x, y] = AsClip(rectangle, target.region_, rasterRatio);
                frame_.canvas_.push_back({
                    {x - width, y + height, 2 * width, -2 * height},
                    shape.color_
                });
            }
        }
        if (frame_.canvas_.size() > first) {
            frame_.passes_.emplace_back(
                CanvasPass{target.index_, clip, first, frame_.canvas_.size() - first});
        }
    }
}

}  // namespace XOS::Nerion::Detail
