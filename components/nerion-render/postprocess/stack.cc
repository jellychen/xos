/**
 * @file stack.cc
 * @brief Allocates scratch attachments and enqueues fullscreen passes in user order.
 */

#include "stack.h"
#include "pass/temporal-stack.h"
#include "pass/bloom.h"
#include "pass/cube-texture-layer.h"
#include "pass/gtao.h"
#include "pass/mask.h"
#include "pass/sao.h"
#include "pass/saved-targets.h"
#include "pass/scratch.h"
#include "pass/smaa.h"
#include "pass/ssao.h"
#include "pass/ssr.h"
#include "pass/unreal-bloom.h"
#include "../adapter/frame.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Run effects in order, reusing transient attachments by extent and format.
 * @param frame Frame being planned, including the source target.
 * @param source Index of the completed input image.
 * @param effects Ordered stack to apply to the image.
 * @param mask Coverage shared with any explicit output conversion in this stack.
 * @param saved Saved images that can be written or sampled by the stack.
 * @param finalTarget Optional destination for the last pass.
 * @param history Prepared temporal scope for this effect stack.
 * @param preview Whether to keep its accepted history unchanged.
 * @param projection Camera that produced the original input, when it is a SceneView.
 * @param outlines Retained geometry masks from the same scene update as the color image.
 * @param occlusion Retained centered mesh geometry for a View's occlusion passes.
 * @param srgb Whether the stack's input already uses the output sRGB transfer function.
 * @return Index of the last produced image, or source for an empty stack.
 * @note Schedule consumption of the result before appending an unrelated stack.
 */
unsigned AppendPostEffects(
    Frame&                         frame,
    unsigned                       source,
    std::span<const PostEffect>    effects,
    PostMask&                      mask,
    SavedTargets&                  saved,
    std::optional<unsigned>        finalTarget,
    TemporalStack*                 history,
    bool                           preview,
    std::optional<DepthProjection> projection,
    std::span<const OutlineMask>   outlines,
    const OcclusionGuide*          occlusion,
    bool                           srgb) {
    if (effects.empty()) {
        return source;
    }
    const auto size     = frame.targets_[source].size_;
    const auto hdr      = frame.targets_[source].hdr_;
    const auto depth    = source;
    const bool hasDepth = frame.targets_[source].sample_depth_;
    // Sibling Views consume the processed image before the next stack begins, so their fullscreen
    // work can reuse the same transient slots. Only the current stage's images stay live.
    for (std::size_t index = 0; index < effects.size(); ++index) {
        const auto& effect      = effects[index];
        const bool  bloom       = effect.kind_ == PostEffect::BLOOM;
        const bool  unrealBloom = effect.kind_ == PostEffect::UNREAL_BLOOM;
        const bool  afterimage  = effect.kind_ == PostEffect::AFTERIMAGE;
        const bool  bokeh       = effect.kind_ == PostEffect::BOKEH;
        const float bloomScale  = effect.parameters_[2];
        if (effect.kind_ == PostEffect::MASK) {
            const auto* geometry = effect.MaskSettings();
            if (!geometry) {
                throw std::invalid_argument("Create a geometry mask with PostEffect::Mask");
            }
            mask.Set(frame, source, *geometry);
            continue;
        }
        if (effect.kind_ == PostEffect::CLEAR_MASK) {
            mask.Disable();
            continue;
        }
        if (effect.kind_ == PostEffect::SAVE) {
            const auto* capture = effect.CaptureResource();
            if (!capture) {
                throw std::invalid_argument("Create a checkpoint with PostEffect::Save");
            }
            // The input already contains the masked effects and their untouched surroundings.
            saved.Append(frame, source, *capture, srgb);
            continue;
        }
        if (effect.kind_ == PostEffect::OUTPUT) {
            throw std::invalid_argument("NXR output conversion belongs in the final frame stack");
        }
        if (effect.kind_ > PostEffect::SHADER || effect.kind_ == PostEffect::SSAO_RESOLVE ||
            effect.kind_ == PostEffect::SAO_RESOLVE || effect.kind_ == PostEffect::SSR_FILTER ||
            effect.kind_ == PostEffect::SSR_RESOLVE ||
            effect.kind_ == PostEffect::BLOOM_CONVOLUTION ||
            effect.kind_ == PostEffect::UNREAL_BLOOM_EXTRACT ||
            effect.kind_ == PostEffect::UNREAL_BLOOM_BLUR ||
            effect.kind_ == PostEffect::SMAA_EDGES ||
            !std::ranges::all_of(
                effect.parameters_, [](float value) { return std::isfinite(value); }) ||
            (effect.kind_ == PostEffect::PIXELATE && effect.parameters_[0] < 1) ||
            (afterimage && (effect.parameters_[0] < 0 || effect.parameters_[0] > 1)) ||
            (bokeh && (effect.parameters_[1] < 0 || effect.parameters_[2] < 0)) ||
            (unrealBloom && (effect.parameters_[0] < 0 || effect.parameters_[1] < 0 ||
                             effect.parameters_[1] > 1 || effect.parameters_[2] < 0)) ||
            (bloom && (effect.parameters_[0] < 0 || effect.parameters_[1] <= 0 ||
                       (bloomScale != 1 && bloomScale != 2 && bloomScale != 4)))) {
            throw std::invalid_argument("Invalid NXR post-process effect or controls");
        }
        const auto presentation = index + 1 == effects.size() ? finalTarget : std::nullopt;
        if (effect.kind_ == PostEffect::SSR) {
            const auto* ssr = effect.SsrSettings();
            if (!ssr || !projection) {
                throw std::invalid_argument("NXR SSR requires a configured SceneView effect");
            }
            if (occlusion && occlusion->target_.image_ && ssr->Enabled()) {
                const auto* selection =
                    ssr->UsesSelection() ? FindSsrSelection(*occlusion, *ssr) : nullptr;
                // A compose-only frame can only use a selection painted with its own geometry.
                if (ssr->UsesSelection() && !selection) {
                    continue;
                }
                auto                    radiance = source;
                std::optional<unsigned> nextHistory;
                if (ssr->Bounces() && history) {
                    if (const auto* last = history->Previous(frame.targets_[source], index)) {
                        radiance = static_cast<unsigned>(frame.targets_.size());
                        frame.targets_.push_back(last->previous_);
                    }
                    if (!preview) {
                        nextHistory =
                            history->StageImage(frame, frame.targets_[source], index, hdr);
                    }
                }
                const auto target =
                    nextHistory && ssr->output_ == SsrOptions::Output::COMPOSITE
                        ? *nextHistory
                        : AcquireScratch(frame, size, hdr, std::array{source, depth});
                AppendSsr(
                    frame, source, target, radiance, *occlusion, *ssr, selection, nextHistory);
                source = mask.Apply(frame, source, target, presentation);
            }
            continue;
        }
        if (effect.kind_ == PostEffect::SSAO || effect.kind_ == PostEffect::SAO ||
            effect.kind_ == PostEffect::GTAO) {
            const auto* ssao = effect.SsaoSettings();
            const auto* sao  = effect.SaoSettings();
            const auto* gtao = effect.GtaoSettings();
            if ((!ssao && !sao && !gtao) || !projection) {
                throw std::invalid_argument("NXR occlusion requires a configured SceneView effect");
            }
            // A newly enabled effect can sample its guide after the next View update.
            if (occlusion && (occlusion->target_.image_ || (gtao && gtao->depth_texture_)) &&
                (!sao || sao->Enabled()) && (!gtao || gtao->Enabled())) {
                const auto target = AcquireScratch(frame, size, hdr, std::array{source, depth});
                if (gtao) {
                    AppendGtao(frame, source, target, *occlusion, *gtao);
                } else if (sao) {
                    AppendSao(frame, source, target, *occlusion, *sao);
                } else {
                    AppendSsao(frame, source, target, *occlusion, *ssao);
                }
                source = mask.Apply(frame, source, target, presentation);
            }
            continue;
        }
        if (effect.kind_ == PostEffect::OUTLINE) {
            const auto& options = effect.OutlineSettings();
            if (!options || !projection) {
                throw std::invalid_argument(
                    "NXR Outline requires PostEffect::Outline in a SceneView stack");
            }
            const auto selection = std::ranges::find_if(
                outlines,
                [&](const OutlineMask& candidate) { return candidate.Matches(*options); });
            // A changed selection takes effect on its next View update.
            if (selection != outlines.end() && selection->target_.image_ && options->Enabled()) {
                const auto painted = std::ranges::find(
                    frame.targets_, selection->target_.image_, &FrameTarget::image_);
                const auto maskIndex = static_cast<unsigned>(painted - frame.targets_.begin());
                if (painted == frame.targets_.end()) {
                    frame.targets_.push_back(selection->target_);
                }
                const auto target =
                    AcquireScratch(frame, size, hdr, std::array{source, depth, maskIndex});
                AppendOutline(frame, source, target, maskIndex, *options);
                source = mask.Apply(frame, source, target, presentation);
            }
            continue;
        }
        if (bokeh) {
            if (effect.parameters_[1] == 0 || effect.parameters_[2] == 0) {
                continue;
            }
            if (!projection) {
                throw std::invalid_argument("NXR Bokeh requires a Scene or SceneView stack");
            }
            // A retained image painted before enabling Bokeh gains depth on its next update.
            if (hasDepth) {
                const auto target = AcquireScratch(frame, size, hdr, std::array{source, depth});
                frame.passes_.emplace_back(BokehPass{source, target, depth, *projection, effect});
                source = mask.Apply(frame, source, target, presentation);
            }
            continue;
        }
        if (afterimage) {
            const auto previousColor = source;
            if (preview) {
                const auto* previous =
                    history ? history->Previous(frame.targets_[source], index) : nullptr;
                // A snapshot uses the same color format as playback, but writes only scratch.
                const auto target = AcquireScratch(frame, size, true, std::array{source});
                std::optional<unsigned> overlay;
                if (previous && effect.parameters_[0] != 0) {
                    overlay = static_cast<unsigned>(frame.targets_.size());
                    frame.targets_.push_back(previous->previous_);
                }
                frame.passes_.emplace_back(PostProcessPass{
                    source, target, overlay ? effect : PostEffect::Afterimage(0), overlay});
                source = target;
            } else {
                if (!history) {
                    throw std::logic_error("NXR Afterimage requires a history scope");
                }
                source = history->Append(frame, source, effect, index);
            }
            // The history advances on the full image. Coverage only limits its published color.
            source = mask.Apply(frame, previousColor, source, presentation);
            continue;
        }
        /*
         * Neither bloom variant retains history. A zero gain can forward the
         * input without allocating a destination or recording a copy.
         */
        if ((bloom || unrealBloom) && effect.parameters_[0] == 0) {
            continue;
        }
        const auto* lookup = effect.LutResource();
        if (effect.kind_ == PostEffect::LUT) {
            if (!lookup || !*lookup) {
                throw std::invalid_argument("Create a color LUT effect with PostEffect::Lut");
            }
            if (effect.parameters_[0] == 0) {
                continue;
            }
        }
        // Only the linear blend starts with the source. The other modes start with the marks.
        if (effect.kind_ == PostEffect::HALFTONE_EFFECT) {
            const auto& options = effect.HalftoneSettings();
            if (!options.enabled_ || (options.blend_ == HalftoneOptions::Blend::LINEAR &&
                                      options.blending_ == 0 && !options.grayscale_)) {
                continue;
            }
        }
        if (effect.kind_ == PostEffect::TEXTURE_OVERLAY) {
            if (!effect.OverlayTexture() || effect.parameters_[0] < 0 ||
                effect.parameters_[0] > 1) {
                throw std::invalid_argument("Invalid NXR TextureOverlay texture or opacity");
            }
            if (effect.parameters_[0] == 0) {
                continue;
            }
        }
        std::optional<unsigned> savedOverlay;
        if (effect.kind_ == PostEffect::CAPTURE_OVERLAY) {
            const auto* capture = effect.CaptureResource();
            if (!capture || effect.parameters_[0] < 0 || effect.parameters_[0] > 1) {
                throw std::invalid_argument("Invalid NXR captured texture overlay");
            }
            if (effect.parameters_[0] != 0) {
                savedOverlay = saved.Sample(frame, *capture);
            }
            // Consumers can be present before their producer's first accepted composition.
            if (!savedOverlay) {
                continue;
            }
        }
        std::optional<std::array<float, 8>> cube;
        if (effect.kind_ == PostEffect::CUBE_TEXTURE) {
            const auto* layer   = effect.CubeLayer();
            const float opacity = effect.parameters_[0];
            if (!layer || opacity < 0 || opacity > 1) {
                throw std::invalid_argument("Create a cube texture stage with PostEffect::CubeMap");
            }
            if (opacity == 0) {
                continue;
            }
            cube = layer->Controls(size, opacity);
        }
        std::optional<GlitchSample> glitch;
        if (effect.kind_ == PostEffect::GLITCH) {
            if (history) {
                glitch = history->AdvanceGlitch(effect.GlitchSettings(), index, preview);
            } else if (preview) {
                // An unplayed export can show the initial burst without storing a cursor.
                glitch = GlitchPlayback{}.Advance(effect.GlitchSettings());
            } else {
                throw std::logic_error("NXR Glitch requires a history scope");
            }
            if (!glitch) {
                // Reference bypass frames forward the input. Skip both the draw and its scratch.
                continue;
            }
        }
        // Only the last effect may write the host target, which may be unavailable as a sampled
        // texture.
        const auto target = presentation && !mask.Active()
                                ? *presentation
                                : AcquireScratch(frame, size, hdr, std::array{source});
        if (bloom) {
            const int       divisor = static_cast<int>(bloomScale);
            const PixelSize extent{
                (size.width_ + divisor - 1) / divisor, (size.height_ + divisor - 1) / divisor};
            /*
             * The vertical pass consumes the horizontal image before the resolve
             * writes its result. Let the pool reuse a matching HDR destination
             * for that first pass. External presentation images are outside the pool.
             */
            const auto horizontal = AcquireScratch(frame, extent, true, std::array{source});
            const auto vertical =
                AcquireScratch(frame, extent, true, std::array{source, target, horizontal});
            AppendBloom(frame, source, target, effect, {horizontal, vertical});
        } else if (unrealBloom) {
            AppendUnrealBloom(frame, source, target, effect);
        } else if (effect.kind_ == PostEffect::SHADER) {
            const auto& options = effect.ShaderSettings();
            if (!options) {
                throw std::invalid_argument("Create a custom stage with PostEffect::Shader");
            }
            frame.passes_.emplace_back(ShaderPass{source, target, options});
        } else if (effect.kind_ == PostEffect::SMAA) {
            AppendSmaa(frame, source, target);
        } else if (effect.kind_ == PostEffect::LUT) {
            frame.passes_.emplace_back(LutPass{source, target, *lookup, effect.parameters_[0]});
        } else if (effect.kind_ == PostEffect::HALFTONE_EFFECT) {
            AppendHalftone(frame, source, target, effect.HalftoneSettings());
        } else if (effect.kind_ == PostEffect::FILM) {
            auto film = effect;
            if (film.parameters_[3] != 0) {
                if (!frame.film_phase_) {
                    const double seconds = std::chrono::duration<double>(
                                               std::chrono::steady_clock::now().time_since_epoch())
                                               .count();
                    // The random input repeats each second. Reduce in double to preserve the
                    // fractional phase even after a long system uptime.
                    frame.film_phase_ = static_cast<float>(seconds - std::floor(seconds));
                }
                film.parameters_[2] = *frame.film_phase_;
            } else {
                film.parameters_[2] -= std::floor(film.parameters_[2]);
            }
            frame.passes_.emplace_back(PostProcessPass{source, target, film});
        } else if (glitch) {
            frame.passes_.emplace_back(
                PostProcessPass{source, target, effect, std::nullopt, std::move(glitch)});
        } else if (cube) {
            frame.passes_.emplace_back(
                PostProcessPass{source, target, effect, std::nullopt, std::nullopt, cube});
        } else {
            // Zero strength still forwards the image when the last pass targets the host output.
            frame.passes_.emplace_back(PostProcessPass{source, target, effect, savedOverlay});
        }
        source = mask.Apply(frame, source, target, presentation);
    }
    // Forward the image when the last effect was bypassed.
    if (finalTarget && source != *finalTarget) {
        frame.passes_.emplace_back(
            PostProcessPass{source, *finalTarget, PostEffect::Afterimage(0)});
        return *finalTarget;
    }
    return source;
}

}  // namespace XOS::Nerion::Detail
