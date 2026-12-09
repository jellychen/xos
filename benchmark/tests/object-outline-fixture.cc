/**
 * @file object-outline-fixture.cc
 * @brief Check selected-only drawing and stable opaque and transparent coverage across backends.
 */

#include "object-outline-fixture.h"

#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/renderable/line-2.h"
#include "../../components/nerion/renderable/points.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Check a planned frame or pixel invariant for the outline fixture.
 * @param passed Whether the invariant holds.
 * @param failure Message identifying the violated invariant.
 */
void Require(bool passed, const char* failure) {
    if (!passed) {
        throw std::runtime_error(failure);
    }
}

/**
 * @brief Read one top-down RGBA capture pixel.
 * @param image Native capture being checked.
 * @param x Horizontal coordinate within the fixture.
 * @param y Vertical coordinate within the fixture.
 * @return Channels in RGBA order.
 */
[[nodiscard]] std::array<std::uint8_t, 4> Pixel(const Image& image, unsigned x, unsigned y) {
    const auto offset = 4 * (static_cast<std::size_t>(y) * image.size_.width_ + x);
    return {
        image.pixels_[offset],
        image.pixels_[offset + 1],
        image.pixels_[offset + 2],
        image.pixels_[offset + 3]};
}

/**
 * @brief Report whether a planned scene contains the object-contour shader stage.
 * @param frame Recorded scene and postprocess operations.
 * @return Number of active style overlays.
 */
[[nodiscard]] std::size_t ContourCount(const Detail::Frame& frame) {
    return std::ranges::count_if(frame.passes_, [](const auto& stage) {
        const auto* outline = std::get_if<Detail::OutlinePass>(&stage);
        return outline && outline->stage_ == Detail::OutlinePass::Stage::SOBEL;
    });
}

/**
 * @brief Check that thin strokes and point instances retain their native mask dimensions.
 * @param renderer Active graphics backend.
 * @param camera Same centered orthographic camera used by the mesh fixture.
 */
void VerifyPrimitiveContours(Isolated& renderer, const OrthographicCamera& camera) {
    constexpr Color kBlue{0, 0, 1, 1};
    Scene           scene;
    scene.background_ = Color{0, 0, 0, 0};
    const std::array lineEnds{PointVertex{{-2, 1, 0}}, PointVertex{{-1, 1, 0}}};
    LineMaterial     lineStyle;
    lineStyle.width_ = 1;
    lineStyle.color_ = kBlue;
    const auto line  = scene.CreateChild<Line2>(Line2::CreateGeometry(lineEnds), lineStyle);
    line->outline_   = ObjectOutline{
          .width_ = 4, .color_ = {1, 0, 0, 1}
    };

    PointsMaterial pointStyle;
    pointStyle.color_            = kBlue;
    pointStyle.size_             = 6;
    pointStyle.size_attenuation_ = false;
    const auto points            = scene.CreateChild<Points>(
        std::make_shared<const Geometry>(std::vector<PointVertex>{{{1.5f, 1, 0}}}), pointStyle);
    points->outline_ = ObjectOutline{
        .width_ = 2, .color_ = {0, 1, 0, 1}
    };

    const auto image = renderer.RenderToImage(SceneView{scene, camera}, {96, 64});
    unsigned   red   = 0;
    unsigned   green = 0;
    // Verify multiple pixels near each rasterized primitive to tolerate subpixel AA coverage.
    for (unsigned y = 10; y < 23; ++y) {
        for (unsigned x = 12; x < 36; ++x) {
            red += Pixel(image, x, y)[0] > 60;
        }
        for (unsigned x = 65; x < 79; ++x) {
            green += Pixel(image, x, y)[1] > 60;
        }
    }
    Require(red > 20 && green > 12, "A wide line or point lost its silhouette during masking");
}

/**
 * @brief Verify strict effect order and deduplication in a fresh scene frame.
 * @param frame Plan produced with one Bloom and one visible outline.
 * @param expectedAA The terminal effect selected by the scene policy, or empty when disabled.
 */
void VerifyContourOrder(const Detail::Frame& frame, std::optional<PostEffect::Kind> expectedAA) {
    const auto  end     = frame.passes_.size();
    std::size_t bloom   = end;
    std::size_t contour = end;
    std::size_t aa      = end;
    for (std::size_t index = 0; index < end; ++index) {
        const auto& stage = frame.passes_[index];
        if (const auto* outline = std::get_if<Detail::OutlinePass>(&stage);
            outline && outline->stage_ == Detail::OutlinePass::Stage::SOBEL) {
            contour = index;
        }
        if (const auto* effect = std::get_if<Detail::PostProcessPass>(&stage)) {
            const auto kind = effect->effect_.kind_;
            if (kind == PostEffect::BLOOM) {
                bloom = index;
            } else if (kind == PostEffect::FXAA || kind == PostEffect::SMAA) {
                Require(
                    aa == end && expectedAA && kind == *expectedAA,
                    "The outlined scene ran two AA effects or used the wrong policy");
                aa = index;
            }
        }
    }
    Require(bloom < contour && contour < end && (expectedAA ? contour < aa && aa < end : aa == end),
            "Bloom, Sobel and screen-space AA did not follow the selected order");
}

/**
 * @brief Verify View and standalone scene effect ordering, retention and visible Bloom results.
 * @param renderer Native backend used for the pixel comparison.
 * @param camera Centered camera projecting a blue plane into the test raster.
 */
void VerifyContourEffects(Isolated& renderer, const OrthographicCamera& camera) {
    constexpr PixelSize       kSize{96, 64};
    constexpr Color           kBlack{0, 0, 0, 1};
    constexpr OutputTransform kHdr{.linear_hdr_ = true};
    Scene                     scene;
    scene.background_ = kBlack;
    const auto plane  = scene.CreateChild<Mesh>(
        Geometry::Plane(1, 1),
        MeshBasicMaterial{
             {0, 0, 1, 1}
    });
    plane->outline_ = ObjectOutline{
        .width_ = 1, .color_ = {1, 0, 0, 1}
    };
    SceneView                     view{scene, camera};
    const std::vector<PostEffect> effects{
        PostEffect::SMAA, PostEffect::Bloom(1.0f, 4.0f), PostEffect::FXAA};
    Detail::Compositor compositor;

    view.SetPostEffects(effects);
    VerifyContourOrder(compositor.Build(view, kSize, 1, kBlack, kHdr), PostEffect::FXAA);
    compositor.Finish(false);
    view.SetPostEffects({PostEffect::Bloom(1.0f, 4.0f), PostEffect::FXAA});
    VerifyContourOrder(compositor.Build(view, kSize, 1, kBlack, kHdr), PostEffect::FXAA);
    compositor.Finish(false);
    scene.object_outline_antialiasing_ = OutlineAntialiasing::SMAA;
    view.SetPostEffects({});
    VerifyContourOrder(
        compositor.Build(view, kSize, 1, kBlack, kHdr, true, effects), PostEffect::SMAA);
    compositor.Finish(false);
    scene.object_outline_antialiasing_ = OutlineAntialiasing::NONE;
    VerifyContourOrder(compositor.Build(view, kSize, 1, kBlack, kHdr, true, effects), std::nullopt);
    compositor.Finish(false);

    // An update without presentation retains raw color and its separate outline for export.
    view.SetPostEffects({PostEffect::Bloom(1.0f, 4.0f)});
    const auto& update = compositor.BuildUpdate(view, kSize, 1, kBlack, true);
    Require(ContourCount(update) == 1, "Update-only rendering did not retain an outline layer");
    const auto written = std::ranges::find_if(update.passes_, [](const auto& operation) {
        const auto* outline = std::get_if<Detail::OutlinePass>(&operation);
        return outline && outline->stage_ == Detail::OutlinePass::Stage::SOBEL;
    });
    const auto layer   = update.targets_[std::get<Detail::OutlinePass>(*written).target_].image_;
    compositor.Finish(true);
    const auto& retained = compositor.Build(view, kSize, 1, kBlack, kHdr, false);
    const auto  composed = std::ranges::find_if(retained.passes_, [&](const auto& operation) {
        const auto* blend = std::get_if<Detail::CompositePass>(&operation);
        return blend && retained.targets_[blend->source_].image_ == layer;
    });
    Require(
        retained.draws_.empty() && ContourCount(retained) == 0 &&
            composed != retained.passes_.end(),
        "Compose-only rendering did not reuse the retained outline layer");
    compositor.Finish(false);

    // Blue Bloom must be visible outside the plane, but the late red contour must not add a halo.
    scene.object_outline_antialiasing_ = OutlineAntialiasing::NONE;
    view.SetPostEffects({PostEffect::Bloom(2.0f, 6.0f)});
    const auto outlined                = renderer.RenderToImage(view, kSize);
    scene.object_outlines_enabled_     = false;
    const auto bloom                   = renderer.RenderToImage(view, kSize);
    Require(Pixel(outlined, 56, 32)[0] > 200, "The late red contour was not visible");
    Require(Pixel(bloom, 57, 32)[2] > 10, "The fixture did not produce a blue Bloom halo");
    Require(Pixel(outlined, 57, 32) == Pixel(bloom, 57, 32),
            "The red contour entered Bloom or hid its blue halo");

    // Exercise both terminal shaders through the final color pipeline, with an HDR Bloom input.
    scene.object_outlines_enabled_ = true;
    view.SetPostEffects({});
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::REINHARD, .srgb_ = true});
    renderer.SetPostEffects(effects);
    for (const auto mode : {OutlineAntialiasing::FXAA, OutlineAntialiasing::SMAA}) {
        scene.object_outline_antialiasing_ = mode;
        const auto final                   = renderer.RenderToImage(view, kSize);
        const auto edge = Pixel(final, 56, 32);
        Require(
            edge[0] > 120 && edge[0] > 2 * edge[2] && Pixel(final, 52, 32)[2] > 175,
            "Terminal AA lost the red contour or the tone-mapped blue plane");
    }
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
}

/**
 * @brief Verify stack bypass, depth allocation, and clean restart of frame histories.
 * @param renderer Backend used to check retained color and afterimage pixels.
 * @param camera Orthographic camera that keeps the plane centered in the test raster.
 */
void VerifyStackBypass(Isolated& renderer, const OrthographicCamera& camera) {
    constexpr PixelSize       kSize{96, 64};
    constexpr Color           kBlack{0, 0, 0, 1};
    constexpr OutputTransform kOutput{.srgb_ = true, .srgb_before_resolve_ = true};
    Scene                     scene;
    scene.background_ = kBlack;
    scene.SetMsaaSamples(4);
    scene.SetPostEffects({PostEffect::Bokeh(3, 0.03f, 0.08f), PostEffect::Bloom(1, 4)});
    const auto plane = scene.CreateChild<Mesh>(
        Geometry::Plane(1, 1),
        MeshBasicMaterial{
            Color{0, 0, 1, 1}
    });
    plane->outline_ = ObjectOutline{};
    SceneView view{scene, camera};

    // Require the authored stack to request depth before testing that bypass removes the request.
    Detail::Compositor compositor;
    const auto&        active       = compositor.Build(view, kSize, 1, kBlack);
    const auto         samplesDepth = [](const Detail::Frame& frame) {
        return std::ranges::any_of(
            frame.targets_, [](const auto& target) { return target.sample_depth_; });
    };
    Require(samplesDepth(active) && ContourCount(active) == 1, "The fixture did not request depth");
    const auto activePasses  = active.passes_.size();
    const auto activeTargets = active.targets_.size();
    compositor.Finish(false);

    view.post_effects_enabled_ = false;
    const auto& bypassed       = compositor.Build(view, kSize, 1, kBlack);
    Require(
        !samplesDepth(bypassed) && ContourCount(bypassed) == 1 &&
            bypassed.passes_.size() < activePasses && bypassed.targets_.size() < activeTargets,
        "Bypassing View image effects kept depth or disabled its independent contour");
    compositor.Finish(false);
    view.post_effects_enabled_ = true;
    Require(view.PostEffects().size() == 2, "The Scene stack was lost while the View bypassed it");
    view.SetPostEffects({PostEffect::Bokeh(4, 0.02f, 0.1f)});
    scene.post_effects_enabled_ = false;
    Require(view.PostEffects().empty(), "A View override ignored the Scene stack bypass");
    const auto& sceneBypass = compositor.Build(view, kSize, 1, kBlack);
    Require(!samplesDepth(sceneBypass), "The disabled Scene override requested sampleable depth");
    compositor.Finish(false);
    scene.post_effects_enabled_ = true;
    Require(view.PostEffects().size() == 1, "Re-enabling the Scene did not restore the override");
    view.ClearPostEffectsOverride();
    Require(view.PostEffects().size() == 2, "Clearing the override did not restore inheritance");

    // Bypassing the final stack reopens direct sRGB resolve. A submitted bypassed frame must
    // retire the old trail even though it skips the ordinary fullscreen composition path.
    scene.post_effects_enabled_    = false;
    scene.object_outlines_enabled_ = false;
    const auto& direct             = compositor.Build(view, kSize, 1, kBlack, kOutput);
    Require(
        direct.passes_.size() == 1 && direct.targets_[direct.output_target_].srgb_resolved_,
        "Disabling the stacks did not recover the direct multisample resolve");
    compositor.Finish(false);
    renderer.SetOutputTransform(kOutput);
    renderer.SetPostEffects({PostEffect::Afterimage(0.9f)});
    const auto bright           = renderer.RenderToImage(view, kSize);
    plane->GetMaterial().color_ = kBlack;
    const auto trail            = renderer.RenderToImage(view, kSize);
    renderer.SetPostEffectsEnabled(false);
    const auto clean = renderer.RenderToImage(view, kSize);
    renderer.SetPostEffectsEnabled(true);
    const auto resumed = renderer.RenderToImage(view, kSize);
    Require(
        Pixel(bright, 48, 32)[2] == 255 && Pixel(trail, 48, 32)[2] >= 225 &&
            Pixel(clean, 48, 32)[2] == 0 && clean.pixels_ == resumed.pixels_,
        "Toggling frame effects did not bypass or restart the Afterimage history");
    plane->GetMaterial().color_ = {0, 0, 1, 1};
    static_cast<void>(renderer.RenderToImage(view, kSize));
    plane->GetMaterial().color_ = kBlack;
    Require(
        Pixel(renderer.RenderToImage(view, kSize), 48, 32)[2] >= 225,
        "The final stack lost its authored Afterimage settings while disabled");
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
}

}  // namespace

/**
 * @brief Verify two independent widths and colors, a shared mask, and the no-outline path.
 * @param renderer Active graphics device.
 * @return Native capture with the selected object's red and green contours.
 */
Image VerifyObjectOutlines(Isolated& renderer) {
    constexpr PixelSize kSize{96, 64};
    constexpr Color     kClear{0, 0, 0, 0};
    Scene               scene;
    scene.background_                  = kClear;
    scene.object_outline_antialiasing_ = OutlineAntialiasing::NONE;
    scene.SetMsaaSamples(4);
    OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 10};
    camera.position_.z_ = 3;
    const SceneView view{scene, camera};
    const auto      plane = Geometry::Plane(1, 1);
    const auto      left  = scene.CreateChild<Mesh>(
        plane,
        MeshBasicMaterial{
                  {0, 0, 1, 1}
    });
    const auto right = scene.CreateChild<Mesh>(
        plane,
        MeshBasicMaterial{
            {0, 0, 1, 1}
    });
    left->position_.x_  = -1.5f;
    right->position_.x_ = 1.5f;

    renderer.SetClearColor(kClear);
    renderer.SetOutputTransform({});
    const auto capture  = [&] { return renderer.RenderToImage(view, kSize); };
    const auto original = capture();
    left->outline_      = ObjectOutline{
             .width_ = 1, .color_ = {1, 0, 0, 1}
    };
    const auto thin = capture();
    Require(
        Pixel(thin, 32, 32)[0] > 200 && Pixel(thin, 34, 32)[3] == 0,
        "One-pixel outline missed the selected edge or touched a distant pixel");
    Require(
        Pixel(thin, 24, 32) == Pixel(original, 24, 32) &&
            Pixel(thin, 80, 32) == Pixel(original, 80, 32),
        "Object outlines altered the interior or an unselected object");

    left->outline_->width_ = 4;
    right->outline_        = ObjectOutline{
               .width_ = 2, .color_ = {0, 1, 0, 0.5f}
    };
    const auto multiple = capture();
    const auto green    = Pixel(multiple, 80, 32);
    Require(
        Pixel(multiple, 35, 32)[0] > 200 && green[1] > 100 && green[3] >= 125 && green[3] <= 129,
        "Object outline width or transparent color changed during compositing");

    Detail::Compositor      compositor;
    const auto&             planned = compositor.Build(view, kSize, 1, kClear);
    std::array<unsigned, 2> masks{};
    std::size_t             count = 0;
    for (const auto& operation : planned.passes_) {
        const auto* outline = std::get_if<Detail::OutlinePass>(&operation);
        if (outline && outline->stage_ == Detail::OutlinePass::Stage::SOBEL) {
            Require(
                count < masks.size() && outline->inputs_[0] != outline->target_,
                "A Sobel contour read its destination or scheduled excess masks");
            masks[count++] = outline->inputs_[0];
        }
    }
    Require(count == 2 && masks[0] == masks[1], "Distinct styles did not reuse one mask target");
    const auto* firstMask = std::get_if<Detail::DrawPass>(&planned.passes_.front());
    Require(
        firstMask && firstMask->target_ == masks.front() && firstMask->count_ == 1,
        "The first mask included unselected style packets or followed beauty");
    compositor.Finish(false);

    // Identical styles share a single mask draw range and only one fullscreen Sobel pass.
    right->outline_     = left->outline_;
    const auto& grouped = compositor.Build(view, kSize, 1, kClear);
    const auto* both    = std::get_if<Detail::DrawPass>(&grouped.passes_.front());
    Require(
        ContourCount(grouped) == 1 && both && both->count_ == 2,
        "Identical per-object styles were not batched into one contour");
    compositor.Finish(false);

    // The global switch must skip all mask packets even though both objects remain configured.
    scene.object_outlines_enabled_ = false;
    const auto& disabled           = compositor.Build(view, kSize, 1, kClear);
    Require(
        ContourCount(disabled) == 0 && disabled.draws_.size() == 2,
        "The scene switch left object outline work in the frame");
    compositor.Finish(false);
    Require(capture().pixels_ == original.pixels_, "The scene switch left visible contours");

    scene.object_outlines_enabled_ = true;
    left->outline_.reset();
    right->outline_->color_.a_ = 0;
    const auto& skipped        = compositor.Build(view, kSize, 1, kClear);
    Require(
        ContourCount(skipped) == 0 && skipped.draws_.size() == 2,
        "An empty or transparent selection still recorded outline work");
    compositor.Finish(false);
    Require(capture().pixels_ == original.pixels_, "Disabling both outlines changed the scene");

    // A converged View can reuse its image. Switching the scene off must repaint it without
    // carrying the old contour forward or adding a new Sobel pass.
    left->outline_ = ObjectOutline{};
    scene.SetTaa(TaaOptions{.samples_per_frame_ = 32});
    const SceneView           temporalView{scene, camera};
    constexpr OutputTransform kHdr{.linear_hdr_ = true};
    Require(
        ContourCount(compositor.Build(temporalView, kSize, 1, kClear, kHdr)) == 1,
        "Temporal rendering did not composite the initial outline");
    compositor.Finish(true);
    Require(
        compositor.Build(temporalView, kSize, 1, kClear, kHdr).draws_.empty(),
        "A converged static frame did not reuse its painted scene");
    compositor.Finish(true);
    scene.object_outlines_enabled_ = false;
    const auto& repaint            = compositor.Build(temporalView, kSize, 1, kClear, kHdr);
    Require(
        !repaint.draws_.empty() && ContourCount(repaint) == 0,
        "The TAA cache kept the old outline after the scene switch changed");
    compositor.Finish(false);
    VerifyPrimitiveContours(renderer, camera);
    VerifyContourEffects(renderer, camera);
    VerifyStackBypass(renderer, camera);
    return multiple;
}

}  // namespace XOS::Nerion::test
