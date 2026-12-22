/**
 * @file nerion-raster-comparison.cc
 * @brief Capture the same retained meshes, transparent rectangles and output stack on Metal and
 * D3D12.
 */

#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/postprocess/post-capture.h"
#include "../../components/nerion/postprocess/fullscreen-shader.h"
#include "../../components/nerion/renderable/line.h"
#include "../../components/nerion/utils/write-png.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/cube-texture.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/group.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/view/canvas-view.h"
#include "../samples/desktop/model-camera.h"
#include "../samples/samba/scene.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Fail with a specific diagnostic when rendered output disagrees with the fixture.
 * @param condition Expected property.
 * @param message Explanation printed to the console.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Read one channel at a top-down image coordinate.
 * @param image Owned capture from the renderer.
 * @param x Column in pixels.
 * @param y Row in pixels.
 * @param channel RGBA channel in [0, 3].
 * @return Encoded, premultiplied color or alpha.
 */
int Channel(const Image& image, int x, int y, unsigned channel) {
    return image.pixels_[4 * (y * image.size_.width_ + x) + channel];
}

// 50% alpha lies halfway between adjacent UNORM8 values after filtering.
bool HalfAlpha(int alpha) {
    return alpha == 127 || alpha == 128;
}

/**
 * @brief Check coverage so matching clear colors never count as asset parity.
 * @param image Transparent capture from the comparison renderer.
 */
void RequireModelCoverage(const Image& image) {
    for (std::size_t offset = 3; offset < image.pixels_.size(); offset += 4) {
        if (image.pixels_[offset] != 0) {
            return;
        }
    }
    throw std::runtime_error("The comparison camera did not capture model geometry");
}

/**
 * @brief Check perspective depth, transparent sort order and source-over coverage.
 * @param backend Native device used for this comparison.
 * @param outputPath Optional capture destination.
 */
void CaptureTransparency(Backend backend, const std::filesystem::path& outputPath) {
    Scene             scene;
    PerspectiveCamera camera{48};
    camera.position_.z_ = 5;

    /*
     * Insert the front layer first. Correct source-over still requires drawing blue first.
     * The nearer red layer also projects wider despite having identical geometry.
     */
    const auto plate = Geometry::Plane(3.0f, 2.2f);
    const auto front = scene.CreateChild<Mesh>(
        plate,
        MeshBasicMaterial{
            .color_ = {1, 0, 0, 1},
              .opacity_ = 0.5f
    });
    front->position_.z_ = 1;
    scene.CreateChild<Mesh>(
        plate,
        MeshBasicMaterial{
            .color_ = {0, 0, 1, 1},
              .opacity_ = 0.5f
    });

    /*
     * An opaque plate between the two depth layers masks blue but admits red in front.
     */
    const auto blocker = scene.CreateChild<Mesh>(
        Geometry::Plane(0.56f, 1.3f),
        MeshBasicMaterial{
            .color_ = {0, 1, 0, 1}
    });
    blocker->position_ = {-0.68f, 0, 0.5f};

    Isolated renderer{
        101, 79, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::NONE, .srgb_ = false});
    renderer.Add(SceneView{scene, camera});
    const auto image = renderer.RenderToImage();

    /*
     * Check known premultiplied results before PNG conversion divides RGB by alpha.
     */
    Require(
        std::abs(Channel(image, 50, 39, 0) - 128) <= 1 &&
            std::abs(Channel(image, 50, 39, 2) - 64) <= 1 &&
            std::abs(Channel(image, 50, 39, 3) - 191) <= 1,
        "Transparent layers used the wrong sort order or source-over factors");
    Require(
        std::abs(Channel(image, 37, 39, 0) - 128) <= 1 &&
            std::abs(Channel(image, 37, 39, 1) - 128) <= 1 && Channel(image, 37, 39, 2) == 0 &&
            Channel(image, 37, 39, 3) == 255,
        "The opaque plate did not occlude the rear transparent layer");
    Require(
        Channel(image, 80, 39, 2) == 0 && std::abs(Channel(image, 80, 39, 3) - 128) <= 1,
        "The two depth layers did not project to different widths");
    if (!outputPath.empty()) {
        renderer.SavePng(outputPath);
    }
    std::cout << "Perspective, transparent depth sorting and source-over passed\n";
}

/**
 * @brief Capture scene clipping combined with both local plane-group policies.
 * @param backend Native raster device under test.
 * @param outputPath Destination for the clipped frame.
 */
void CaptureLocalClipping(Backend backend, const std::filesystem::path& outputPath) {
    Scene scene;
    scene.local_clipping_enabled_ = true;
    constexpr std::array kGlobal{
        ClippingPlane{{0, 1, 0}, 0.67f}
    };
    scene.SetClippingPlanes(kGlobal);
    scene.CreateChild<AmbientLight>(Color{1, 1, 1, 1}, 0.5f);
    PerspectiveCamera camera{42};
    camera.position_.z_ = 5;
    const auto plane    = Geometry::Plane(1.62f, 1.70f);

    /*
     * The left panel keeps the intersection of its inside half-spaces. The right panel
     * keeps their union. The scene plane removes the bottom of both panels.
     */
    MeshBasicMaterial left{
        .color_ = {0.8f, 0.18f, 0.1f, 1}
    };
    constexpr std::array kLeft{
        ClippingPlane{{-1, 0, 0}, -0.97f},
        ClippingPlane{ {0, 1, 0},      0}
    };
    left.clipping_.SetPlanes(kLeft);
    scene.CreateChild<Mesh>(plane, left)->position_.x_ = -1;
    MeshStandardMaterial right;
    right.color_ = {0.12f, 0.52f, 0.85f, 1};
    constexpr std::array kRight{
        ClippingPlane{{-1, 0, 0}, 1.02f},
        ClippingPlane{ {0, 1, 0},     0}
    };
    right.clipping_.SetPlanes(kRight);
    right.clipping_.clip_intersection_                  = true;
    scene.CreateChild<Mesh>(plane, right)->position_.x_ = 1;

    Isolated renderer{
        101, 79, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.Add(SceneView{scene, camera});
    const auto image = renderer.RenderToImage();
    Require(
        Channel(image, 24, 31, 3) == 255 && Channel(image, 38, 31, 3) == 0 &&
            Channel(image, 24, 49, 3) == 0,
        "The unlit panel ignored a local clipping plane");
    Require(
        Channel(image, 77, 31, 3) == 255 && Channel(image, 64, 49, 3) == 255 &&
            Channel(image, 77, 49, 3) == 0 && Channel(image, 64, 54, 3) == 0,
        "The lit panel did not combine scene and intersecting material cuts");
    renderer.SavePng(outputPath);
    scene.local_clipping_enabled_ = false;
    const auto unclipped          = renderer.RenderToImage();
    Require(
        Channel(unclipped, 38, 31, 3) == 255 && Channel(unclipped, 77, 49, 3) == 255 &&
            Channel(unclipped, 64, 54, 3) == 0,
        "Disabling material clipping altered the scene's global cut");
    std::cout << "Local clipping, intersection mode and scene planes passed\n";
}

/**
 * @brief Compare clearcoat maps independently under direct and environment lighting.
 * @param backend Native device under test.
 * @param outputPath Destination for the complete coating capture.
 */
void CaptureClearcoat(Backend backend, const std::filesystem::path& outputPath) {
    Scene scene;
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 0.8f;
    scene.CreateChild<AmbientLight>(Color{0.9f, 0.92f, 1, 1}, 0.38f);
    const auto key = scene.CreateChild<DirectionalLight>(Color{1, 0.85f, 0.72f, 1}, 2.6f);
    key->position_.Set(2, 3, 5);
    PerspectiveCamera camera{41};
    camera.position_.z_ = 4.5f;

    /*
     * Give strength and roughness different transforms and samplers. The normal map has
     * a distinct tangent-space direction and deliberately does not modify the substrate.
     */
    const Image channels{
        {2, 2},
        {64, 192, 0, 255, 210, 52, 0, 255, 114, 255, 0, 255, 255, 102, 0, 255}
    };
    const auto strength = std::make_shared<Texture>(
        channels,
        TextureColorSpace::LINEAR,
        TextureSampling{.wrap_u_ = TextureSampling::Wrap::REPEAT});
    const auto roughness = std::make_shared<Texture>(
        channels,
        TextureColorSpace::LINEAR,
        TextureSampling{.magnification_ = TextureSampling::Filter::NEAREST});
    const auto normal = std::make_shared<Texture>(
        Image{
            {2, 2},
            {128, 180, 244, 255, 86, 120, 246, 255, 156, 74, 246, 255, 172, 150, 244, 255}
    },
        TextureColorSpace::LINEAR);
    MeshStandardMaterial coated;
    coated.color_                  = {0.14f, 0.27f, 0.66f, 1};
    coated.roughness_              = 0.42f;
    coated.metalness_              = 0.25f;
    coated.clearcoat_              = 0.92f;
    coated.clearcoat_roughness_    = 0.36f;
    coated.clearcoat_normal_scale_ = {0.68f, 0.85f};
    coated.clearcoat_map_          = Texture::WithCoordinates(
        strength,
        {
                     .offset_ = {0.21f, 0.13f}
    });
    coated.clearcoat_roughness_map_ = Texture::WithCoordinates(
        roughness,
        {
            .scale_ = {0.7f, 0.85f}
    });
    coated.clearcoat_normal_map_                        = normal;
    const auto sphere                                   = Geometry::Sphere(0.93f, 36, 20);
    const auto left                                     = scene.CreateChild<Mesh>(sphere, coated);
    left->position_.x_                                  = -1.04f;
    left->rotation_.y_                                  = 0.4f;
    auto base                                           = coated;
    base.clearcoat_                                     = 0;
    scene.CreateChild<Mesh>(sphere, base)->position_.x_ = 1.04f;

    Isolated renderer{
        181, 123, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.Add(SceneView{scene, camera});
    const auto image = renderer.RenderToImage();
    RequireModelCoverage(image);
    Require(Channel(image, 52, 61, 3) == 255, "The coated material is missing from the capture");

    /*
     * Disable one contribution at a time without moving the model. This catches a shader
     * that accepts a material extension while sampling only some of its authored maps.
     */
    for (const auto slot :
         {&MeshStandardMaterial::clearcoat_map_,
          &MeshStandardMaterial::clearcoat_roughness_map_,
          &MeshStandardMaterial::clearcoat_normal_map_}) {
        auto fallback = coated;
        (fallback.*slot).reset();
        left->SetMaterial(fallback);
        Require(
            renderer.RenderToImage().pixels_ != image.pixels_,
            "A clearcoat map did not affect shading");
    }
    left->SetMaterial(base);
    Require(
        renderer.RenderToImage().pixels_ != image.pixels_,
        "The clearcoat factor did not affect shading");
    left->SetMaterial(coated);
    Require(
        renderer.RenderToImage().pixels_ == image.pixels_, "A reused clearcoat changed the frame");
    renderer.SavePng(outputPath);
    std::cout << "Clearcoat intensity, roughness, normal maps and IBL passed\n";
}

/**
 * @brief Exercise mapped film and fibers under the same clearcoat, lights and shadow atlas.
 * @param backend Metal or D3D12 device under test.
 * @param outputPath Destination PNG for the complete material.
 */
void CaptureSubstrate(Backend backend, const std::filesystem::path& outputPath) {
    Scene scene;
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 0.7f;
    scene.shadows_enabled_       = true;
    scene.shadow_map_size_       = 128;
    scene.CreateChild<AmbientLight>(Color{0.89f, 0.95f, 1, 1}, 0.42f);
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 0.91f, 0.84f, 1}, 2.45f);
    sun->position_.Set(2, 3, 5);
    sun->cast_shadow_         = true;
    sun->shadow_.radius_      = 5.0f;
    sun->shadow_source_angle_ = 0.09f;
    PerspectiveCamera camera{43};
    camera.position_.z_ = 4.2f;

    /*
     * The red and green data channels share an image, while the sRGB fiber uses a
     * different sampler and the roughness channel samples the linear alpha.
     */
    const auto data = std::make_shared<Texture>(
        Image{
            {2, 2},
            {255, 223, 0, 98, 96, 55, 0, 230, 42, 96, 0, 136, 192, 158, 0, 52}
    },
        TextureColorSpace::LINEAR,
        TextureSampling{.wrap_u_ = TextureSampling::Wrap::REPEAT});
    const auto tint = std::make_shared<Texture>(
        Image{
            {2, 1},
            {241, 128, 79, 255, 118, 62, 232, 255}
    },
        TextureColorSpace::SRGB,
        TextureSampling{
            .magnification_ = TextureSampling::Filter::NEAREST,
            .wrap_v_        = TextureSampling::Wrap::MIRRORED_REPEAT});
    MeshStandardMaterial layered;
    layered.color_                     = {0.23f, 0.31f, 0.39f, 1};
    layered.roughness_                 = 0.43f;
    layered.metalness_                 = 0.41f;
    layered.clearcoat_                 = 0.36f;
    layered.clearcoat_roughness_       = 0.25f;
    layered.iridescence_               = 0.91f;
    layered.iridescence_ior_           = 1.47f;
    layered.iridescence_thickness_min_ = 48.0f;
    layered.iridescence_thickness_max_ = 435.0f;
    layered.iridescence_map_           = Texture::WithCoordinates(
        data,
        {
                      .offset_ = {0.27f, 0.12f}
    });
    layered.iridescence_thickness_map_ = Texture::WithCoordinates(
        data,
        {
            .scale_ = {2, 0.8f}
    });
    layered.sheen_color_         = {0.8f, 0.6f, 0.52f, 1};
    layered.sheen_roughness_     = 0.71f;
    layered.sheen_color_map_     = Texture::WithCoordinates(tint, {.rotation_ = 0.42f});
    layered.sheen_roughness_map_ = Texture::WithCoordinates(
        data,
        {
            .scale_ = {1, 2.0f}
    });

    const auto mesh       = scene.CreateChild<Mesh>(Geometry::Sphere(1.08f, 42, 27), layered);
    mesh->receive_shadow_ = true;
    const auto caster     = scene.CreateChild<Mesh>(
        Geometry::Box(0.3f, 0.43f, 0.3f),
        MeshBasicMaterial{
                .color_ = {0.2f, 0.24f, 0.32f, 1}
    });
    caster->position_.Set(0.42f, 0.84f, 1.41f);
    caster->cast_shadow_ = true;

    Isolated renderer{
        197, 137, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.Add(SceneView{scene, camera});
    const auto full = renderer.RenderToImage();
    RequireModelCoverage(full);

    /*
     * Remove each authored map in isolation to expose missing channels or an inert
     * extension. Restoring the original material must reuse its image losslessly.
     */
    for (const auto slot :
         {&MeshStandardMaterial::iridescence_map_,
          &MeshStandardMaterial::iridescence_thickness_map_,
          &MeshStandardMaterial::sheen_color_map_,
          &MeshStandardMaterial::sheen_roughness_map_}) {
        auto changed = layered;
        (changed.*slot).reset();
        mesh->SetMaterial(changed);
        Require(
            renderer.RenderToImage().pixels_ != full.pixels_,
            "A mapped substrate channel did not affect the material");
    }
    mesh->SetMaterial(layered);
    Require(
        renderer.RenderToImage().pixels_ == full.pixels_,
        "The packed substrate image changed on reuse");
    /*
     * A nonzero angular radius exercises the raw blocker-depth lookup as well as
     * the shadow comparison sampler. Verify the caster affects the complete material.
     */
    scene.shadows_enabled_ = false;
    Require(
        renderer.RenderToImage().pixels_ != full.pixels_,
        "Soft shadows did not affect the layered material");
    scene.shadows_enabled_ = true;
    Require(
        renderer.RenderToImage().pixels_ == full.pixels_,
        "Restoring soft shadows did not reproduce the layered material");
    renderer.SavePng(outputPath);
    std::cout << "Sheen and thin film maps with clearcoat, shadows and IBL passed\n";
}

/**
 * @brief Compare multiple triangle outline styles and recomposition.
 * @param backend Native renderer consuming the same planned contours.
 * @param outputPath Transparent object outline fixture in premultiplied RGBA.
 * @param smaa Enable terminal SMAA on the diagonal silhouettes.
 */
void CaptureMeshContours(Backend backend, const std::filesystem::path& outputPath, bool smaa) {
    constexpr PixelSize kSize{96, 64};
    Scene               scene;
    scene.background_                  = Color{0, 0, 0, 0};
    scene.object_outline_antialiasing_ = OutlineAntialiasing::NONE;
    scene.SetMsaaSamples(4);
    OrthographicCamera camera{-3, 3, 2, -2, 0.1f, 10};
    camera.position_.z_ = 3;
    SceneView view{scene, camera};
    Isolated  renderer{
        kSize.width_, kSize.height_, {.backend_ = backend, .transparent_background_ = true}
    };
    const auto              plane = Geometry::Plane(1, 1);
    const MeshBasicMaterial blue{
        .color_ = {0, 0, 1, 1}
    };
    const auto left     = scene.CreateChild<Mesh>(plane, blue);
    const auto right    = scene.CreateChild<Mesh>(plane, blue);
    left->position_.x_  = -1.5f;
    right->position_.x_ = 1.5f;
    left->outline_      = ObjectOutline{
             .width_ = 4, .color_ = {1, 0, 0, 1}
    };
    right->outline_ = ObjectOutline{
        .width_ = 2, .color_ = {0, 1, 0, 0.5f}
    };

    /*
     * Both styles use the same mask slot. They still need source-over blending
     * and must preserve their individual widths and the premultiplied alpha.
     */
    const auto outlines = renderer.RenderToImage(view, kSize);
    Require(
        Channel(outlines, 35, 32, 0) > 200 && Channel(outlines, 80, 32, 1) > 100 &&
            HalfAlpha(Channel(outlines, 80, 32, 3)),
        "Per-object outline styles lost their width, tint, or coverage");
    Require(
        renderer.ComposeToImage(view, kSize).pixels_ == outlines.pixels_,
        "Recomposing the retained contour changed the outline");

    if (smaa) {
        /*
         * Slanted contours must change after the final AA pass. Recompose the
         * retained View to make sure SMAA does not filter a previously filtered image.
         */
        left->rotation_.z_                 = 0.27f;
        right->rotation_.z_                = -0.31f;
        const auto unfiltered              = renderer.RenderToImage(view, kSize);
        scene.object_outline_antialiasing_ = OutlineAntialiasing::SMAA;
        const auto filtered                = renderer.RenderToImage(view, kSize);
        Require(
            filtered.pixels_ != unfiltered.pixels_,
            "Terminal SMAA did not filter the slanted contour");
        Require(
            renderer.ComposeToImage(view, kSize).pixels_ == filtered.pixels_,
            "Terminal SMAA accumulated while recomposing the retained View");
        Detail::WritePng(filtered, outputPath, false);
    } else {
        Detail::WritePng(outlines, outputPath, false);
    }
    std::cout << "Mesh Sobel outlines and retention passed\n";
}

/**
 * @brief Compare single-sample depth for orthographic and perspective cameras.
 * @param backend Native device rendering the same pair of 3D views.
 * @param outputPath File containing the two depth displays, in camera order.
 */
void CaptureDepthPreview(Backend backend, const std::filesystem::path& outputPath) {
    constexpr PixelSize kSize{121, 81};
    Scene               scene;
    const auto          geometry = Geometry::Box(0.7f, 0.7f, 0.28f);
    scene.CreateChild<Mesh>(geometry, MeshBasicMaterial{})->position_.Set(-0.68f, 0, 1);
    scene.CreateChild<Mesh>(geometry, MeshBasicMaterial{})->position_.Set(0.68f, 0, -1);
    OrthographicCamera ortho{-1.5f, 1.5f, 1, -1, 0.1f, 8};
    PerspectiveCamera  perspective{38, 0.1f, 8};
    ortho.position_.z_ = perspective.position_.z_ = 3.5f;
    Isolated renderer{kSize.width_, kSize.height_, {.backend_ = backend}};
    Image    capture{
           {kSize.width_, 2 * kSize.height_},
           {}
    };

    /*
     * Enable the diagnostic after the initial color draw. The backend must replace
     * render-only depth with a sampleable attachment, then keep it on a repeated draw.
     */
    for (Camera* camera : std::array<Camera*, 2>{&ortho, &perspective}) {
        SceneView view{scene, *camera};
        static_cast<void>(renderer.RenderToImage(view, kSize));
        view.SetDepthVisualization(true);
        const auto image  = renderer.RenderToImage(view, kSize);
        const int  center = kSize.width_ / 2;
        const int  row    = kSize.height_ / 2;
        const int  near   = Channel(image, center - 23, row, 0);
        const int  far    = Channel(image, center + 19, row, 0);
        Require(
            near < far && far < Channel(image, 1, 1, 0),
            "Depth visualization did not distinguish the two camera distances");
        Require(
            renderer.RenderToImage(view, kSize).pixels_ == image.pixels_,
            "Reusing the sampled depth changed the visualization");
        capture.pixels_.insert(capture.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    Detail::WritePng(capture, outputPath, false);
    std::cout << "Perspective and orthographic depth visualization passed\n";
}

/**
 * @brief Capture ordered image effects on a transparent View and on the final frame.
 * @param backend D3D12 or Metal device used for the comparison.
 * @param outputPath Destination RGBA8 parity capture.
 * @param scenario Selects color, Bloom, temporal, or texture composition.
 */
void CapturePostEffects(
    Backend                      backend,
    const std::filesystem::path& outputPath,
    std::string_view             scenario) {
    constexpr PixelSize kSize{137, 89};
    Canvas2D            canvas;
    /*
     * Unequal colors, hard transitions and partial coverage expose coordinate flips
     * and alpha mistakes. The bright rectangles also drive the HDR bloom chain.
     */
    canvas.FillRect({7, 9, 50, 42}, {0.21f, 0.52f, 0.81f, 0.53f});
    canvas.FillRect({26, 34, 48, 35}, {0.82f, 0.13f, 0.24f, 0.87f});
    canvas.FillRect({81, 19, 27, 19}, {2.4f, 1.1f, 0.42f, 1});
    canvas.FillRect({89, 59, 13, 18}, {0.36f, 1.17f, 3.25f, 1});
    CanvasView view{canvas};

    Isolated renderer{
        kSize.width_, kSize.height_, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    const auto baseline = renderer.RenderToImage(view, kSize);
    Image      image;
    if (scenario == "--post-color") {
        /*
         * Capture each selector independently so an unused branch cannot hide behind
         * earlier color adjustments in a long effect stack.
         */
        const std::array effects{
            PostEffect::Vignette(1.08f, 0.84f),
            PostEffect::Sepia(0.82f),
            PostEffect::RgbShift(0.023f, 0.48f),
            PostEffect{PostEffect::LUMINOSITY},
            PostEffect::BrightnessContrast(0.08f, 0.19f),
            PostEffect::HueSaturation(0.29f, -0.17f),
            PostEffect::DotScreen(0.41f, 0.7f),
            PostEffect::Pixelate(5),
            PostEffect::Sobel(1.2f),
            PostEffect::Colorify(0.47f, 0.83f, 0.71f),
            PostEffect::GaussianBlur(1.4f, 1.05f)};
        image.size_ = {kSize.width_, kSize.height_ * (int(effects.size()) + 1)};
        for (const auto& effect : effects) {
            view.SetPostEffects({effect});
            const auto frame = renderer.RenderToImage(view, kSize);
            Require(frame.pixels_ != baseline.pixels_, "A color pass did not change the view");
            image.pixels_.insert(image.pixels_.end(), frame.pixels_.begin(), frame.pixels_.end());
        }
        view.SetPostEffects({PostEffect::HueSaturation(0.23f, -0.12f)});
        renderer.SetPostEffects(
            {PostEffect::Sepia(0.37f), PostEffect::Vignette(1.24f, 0.74f), PostEffect::FXAA});
        const auto layered = renderer.RenderToImage(view, kSize);
        renderer.SetPostEffects(
            {PostEffect::FXAA, PostEffect::Vignette(1.24f, 0.74f), PostEffect::Sepia(0.37f)});
        Require(
            renderer.RenderToImage(view, kSize).pixels_ != layered.pixels_,
            "Reordering the post-processing stack did not change the frame");
        image.pixels_.insert(image.pixels_.end(), layered.pixels_.begin(), layered.pixels_.end());
    } else if (scenario == "--post-bloom" || scenario == "--post-unreal-bloom") {
        /*
         * Odd extents exercise downsampling, temporary target aliasing and the final
         * resolve. Use different tints so reordering the blur scales is visible.
         */
        if (scenario == "--post-bloom") {
            view.SetPostEffects({PostEffect::Bloom(0.66f, 2.3f, 2)});
        } else {
            UnrealBloomOptions options;
            options.strength_  = 0.72f;
            options.radius_    = 0.58f;
            options.threshold_ = 0.67f;
            options.tints_[1]  = {0.73f, 1.1f, 0.46f};
            options.tints_[3]  = {0.49f, 0.83f, 1.24f};
            renderer.SetPostEffects({PostEffect::UnrealBloom(options)});
        }
        image = renderer.RenderToImage(view, kSize);
        Require(
            Channel(image, 79, 26, 3) > Channel(baseline, 79, 26, 3),
            "Bloom did not add a visible halo outside the source");
        Require(
            renderer.RenderToImage(view, kSize).pixels_ == image.pixels_,
            "Reusing the bloom scratch targets changed their output");
    } else if (scenario == "--post-history") {
        /*
         * Advance one View's retained history and verify that a second View at the
         * same size starts clean. End the sequence by releasing the history.
         */
        view.SetPostEffects({PostEffect::Afterimage(0.73f)});
        static_cast<void>(renderer.RenderToImage(view, kSize));
        canvas = {};
        canvas.FillRect({74, 56, 42, 17}, {0.25f, 0.74f, 1.25f, 0.71f});
        image = renderer.RenderToImage(view, kSize);
        CanvasView clean{canvas};
        clean.SetPostEffects({PostEffect::Afterimage(0.73f)});
        Require(
            Channel(image, 12, 20, 3) > 0 &&
                Channel(renderer.RenderToImage(clean, kSize), 12, 20, 3) == 0,
            "The previous frame was lost or leaked across views");
        renderer.ResetPostProcessingHistory();
        Require(
            Channel(renderer.RenderToImage(view, kSize), 12, 20, 3) == 0,
            "Resetting history did not remove the trail");
    } else if (scenario == "--post-texture") {
        /*
         * The first overlay samples a native sRGB image with straight alpha. The
         * second samples a saved premultiplied attachment in the same stack.
         */
        const PostCapture capture;
        const auto        texture = std::make_shared<Texture>(
            Image{
                       {2, 2},
                       {240, 40, 90, 51, 50, 181, 122, 123, 166, 238, 36, 182, 74, 56, 208, 88}
        },
            TextureColorSpace::SRGB,
            TextureSampling{.magnification_ = TextureSampling::Filter::NEAREST});
        view.SetPostEffects(
            {PostEffect::Save(capture),
             PostEffect::TextureOverlay(texture, 0.6f),
             PostEffect::TextureOverlay(capture, 0.32f)});
        image = renderer.RenderToImage(view, kSize);
        Require(
            renderer.HasCapture(capture) && Channel(image, 1, 1, 3) > 0,
            "The texture overlay or saved target was not sampled");
    } else if (scenario == "--post-cube") {
        /*
         * Distinct face colors exercise camera orientation, atlas seams and partial
         * coverage over the rest of the view.
         */
        const std::array<Image, 6> faces{
            Image{{1, 1}, {230, 121, 25, 255}},
            Image{{1, 1}, {31, 242, 108, 200}},
            Image{{1, 1}, {102, 32, 218, 255}},
            Image{{1, 1}, {45, 251, 119, 164}},
            Image{{1, 1},  {176, 68, 23, 255}},
            Image{{1, 1}, {63, 107, 223, 218}}
        };
        const auto        cube = CubeTexture::FromFaces(faces, TextureColorSpace::SRGB);
        PerspectiveCamera camera{65};
        camera.LookAt(1, 0.5f, -0.7f);
        renderer.SetPostEffects({PostEffect::CubeMap(camera, cube, 0.67f)});
        image = renderer.RenderToImage(view, kSize);
        Require(Channel(image, 1, 1, 3) > 0, "The cube overlay did not cover the background");
    } else if (scenario == "--post-film") {
        renderer.SetPostEffects({PostEffect::FilmAt(0.42f, 0.32f)});
        image = renderer.RenderToImage(view, kSize);
        Require(
            renderer.RenderToImage(view, kSize).pixels_ == image.pixels_,
            "A fixed film phase was not deterministic");
    } else if (scenario == "--post-glitch") {
        view.SetPostEffects({PostEffect::Glitch()});
        image = renderer.RenderToImage(view, kSize);
    } else {
        throw std::invalid_argument("Unknown raster post-processing fixture");
    }
    Require(image.pixels_ != baseline.pixels_, "The post-processing result matches the raw input");
    Detail::WritePng(image, outputPath, true);
    std::cout << "Post-processing capture passed: " << scenario << '\n';
}

/**
 * @brief Check clipped transparent layers and temporal history in a retained View tree.
 * @param backend Native device used for color and alpha comparison.
 * @param outputPath Destination for the frame composed from retained layers.
 */
void CaptureClippedViews(Backend backend, const std::filesystem::path& outputPath) {
    constexpr PixelSize kSize{80, 56};
    Canvas2D            red;
    Canvas2D            blue;
    Canvas2D            green;
    Canvas2D            yellow;
    red.FillRect({0, 0, 24, 24}, {1, 0, 0, 0.5f});
    blue.FillRect({0, 0, 32, 24}, {0, 0, 1, 0.5f});
    green.FillRect({0, 0, 30, 22}, {0, 1, 0, 0.5f});
    yellow.FillRect({0, 0, 24, 18}, {1, 1, 0, 0.5f});

    /*
     * The red layer crosses the root's left clip. The isolated group's child
     * extends beyond its parent, so its color must be clipped before compositing.
     */
    ViewGroup root;
    auto&     trail = root.Add(CanvasView{red});
    trail.SetBounds({-5, 4, 24, 24});
    trail.SetPostEffects({PostEffect::Afterimage(0.5f)});
    root.Add(CanvasView{blue}).SetBounds({12, 9, 32, 24});
    root.Add(CanvasView{green}).SetBounds({28, 5, 30, 22});
    auto& nested = root.Add(ViewGroup{});
    nested.SetBounds({47, 26, 20, 17});
    nested.SetFilters({ViewFilter::Opacity(0.5f)});
    nested.Add(CanvasView{yellow}).SetBounds({-4, 2, 24, 18});
    nested.Add(CanvasView{blue}).SetBounds({9, 5, 32, 24});

    Isolated renderer{
        kSize.width_, kSize.height_, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({});
    const auto initial = renderer.RenderToImage(root, kSize);
    const auto close   = [](int actual, int expected) { return std::abs(actual - expected) <= 1; };
    Require(
        close(Channel(initial, 16, 12, 0), 64) && close(Channel(initial, 16, 12, 2), 128) &&
            close(Channel(initial, 16, 12, 3), 191),
        "The clipped layers lost source-over ordering");

    /*
     * Paint the scene without red, then let composition advance only its
     * Afterimage. Pixels below the nested clip and beyond the red edge stay empty.
     */
    red = {};
    renderer.UpdateView(root, kSize);
    const auto retained = renderer.ComposeToImage(root, kSize);
    Require(
        close(Channel(retained, 2, 8, 0), 64) && close(Channel(retained, 2, 8, 3), 64) &&
            Channel(retained, 22, 6, 3) == 0 && Channel(retained, 60, 44, 3) == 0 &&
            Channel(retained, 57, 36, 3) > 80,
        "Retained composition leaked a layer into its neighbor or outside its clip");
    Detail::WritePng(retained, outputPath, false);
    std::cout << "Clipped transparent Views, retained layers and Afterimage passed\n";
}

/**
 * @brief Compare volume transmission with an opaque, rear-layer or clear-only backdrop.
 * @param backend Native raster device under test.
 * @param outputPath Destination for the glass frame.
 * @param scenario Command-line selection for the backdrop path.
 */
void CaptureGlass(
    Backend                      backend,
    const std::filesystem::path& outputPath,
    std::string_view             scenario) {
    const bool uniform    = scenario == "--glass-uniform";
    const bool rear       = scenario == "--glass-rear";
    const bool msaa       = scenario == "--glass-msaa";
    const bool dispersive = scenario == "--glass-dispersion";
    const bool substrate  = scenario == "--substrate-glass";
    const bool coated     = substrate || scenario == "--clearcoat-glass";
    Scene      scene;
    scene.SetMsaaSamples(msaa ? 4 : 1);
    scene.mirrored_msaa_                     = false;
    scene.transmission_backfaces_enabled_ = rear;
    scene.background_                     = Color{0.12f, 0.18f, 0.25f, 0.35f};
    PerspectiveCamera camera{42};
    camera.position_.Set(0.12f, 0.22f, 5);
    camera.LookAt(0, 0, 0);

    if (!uniform) {
        /*
         * Narrow alternating strips make the optical displacement and blur visible. The
         * odd capture size also exercises reductions from non-power-of-two dimensions.
         */
        const auto strip = Geometry::Plane(0.43f, 3.0f);
        for (int i = -6; i <= 6; ++i) {
            const Color color = i % 2 ? Color{1.8f, 0.17f, 0.04f, 1} : Color{0.08f, 0.52f, 1.4f, 1};
            const auto  mesh  = scene.CreateChild<Mesh>(strip, MeshBasicMaterial{.color_ = color});
            mesh->position_   = {0.43f * float(i), 0, -1.2f};
        }
    }
    scene.CreateChild<AmbientLight>(Color{0.7f, 0.8f, 1, 1}, 0.27f);
    const auto light = scene.CreateChild<DirectionalLight>(Color{1, 0.9f, 0.8f, 1}, 2.6f);
    light->position_.Set(1, 2, 4);

    MeshStandardMaterial material;
    material.color_                = {0.92f, 0.98f, 0.80f, 1};
    material.transmission_         = 0.92f;
    material.roughness_            = 0.27f;
    material.ior_                  = 1.48f;
    material.thickness_            = 0.47f;
    material.attenuation_distance_ = 1.1f;
    material.attenuation_color_    = {0.8f, 0.52f, 0.88f, 1};
    material.dispersion_           = dispersive ? 0.45f : 0.0f;
    material.side_                 = rear ? MaterialSide::DOUBLE : MaterialSide::FRONT;
    const auto maps                = std::make_shared<Texture>(
        Image{
                           {2, 2},
                           {255, 155, 0, 255, 220, 220, 0, 255, 205, 190, 0, 255, 250, 250, 0, 255}
    },
        TextureColorSpace::LINEAR);
    material.transmission_map_ = maps;
    material.thickness_map_    = maps;
    if (coated) {
        /*
         * The same packet must support texture-driven transmission, clearcoat and light-space
         * shadow lookup. A separate caster changes the shadow while preserving the backdrop.
         */
        material.clearcoat_               = 0.9f;
        material.clearcoat_roughness_     = 0.18f;
        material.clearcoat_map_           = maps;
        material.clearcoat_roughness_map_ = maps;
        scene.environment_                = Environment::Studio();
        scene.shadows_enabled_            = true;
        scene.shadow_map_size_            = 128;
        light->cast_shadow_               = true;
        const auto caster                 = scene.CreateChild<Mesh>(
            Geometry::Box(0.3f, 0.32f, 0.3f),
            MeshBasicMaterial{
                                .color_ = {0.22f, 0.43f, 0.31f, 1}
        });
        caster->position_.Set(0.25f, 0.68f, 1.4f);
        caster->cast_shadow_ = true;
    }
    if (substrate) {
        /*
         * This material's extension maps share one source. The native sampler path
         * must remain valid alongside the optical backdrop, clearcoat and shadows.
         */
        material.iridescence_               = 0.82f;
        material.iridescence_ior_           = 1.62f;
        material.iridescence_map_           = maps;
        material.iridescence_thickness_map_ = maps;
        material.sheen_color_               = {0.12f, 0.17f, 0.21f, 1};
        material.sheen_roughness_           = 0.55f;
    }
    const auto glass       = scene.CreateChild<Mesh>(Geometry::Sphere(0.96f, 32, 16), material);
    glass->scale_          = {1.09f, 0.89f, 0.75f};
    glass->receive_shadow_ = coated;

    Isolated renderer{
        161, 123, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.Add(SceneView{scene, camera});
    const auto image = renderer.RenderToImage();
    if (msaa || rear) {
        /*
         * This region refracts only fully opaque stripes. A derivative spike selects a
         * much coarser mip that sees the transparent border and incorrectly reduces alpha.
         */
        for (int y = 52; y < 72; ++y) {
            for (int x = 68; x < 94; ++x) {
                Require(Channel(image, x, y, 3) >= 254, "Glass sampled beyond the opaque backdrop");
            }
        }
    }
    auto opaque          = material;
    opaque.transmission_ = 0;
    glass->SetMaterial(opaque);
    const auto opaqueImage = renderer.RenderToImage();
    Require(opaqueImage.pixels_ != image.pixels_, "Glass did not sample the optical backdrop");
    if (coated) {
        auto plain       = material;
        plain.clearcoat_ = 0;
        glass->SetMaterial(plain);
        Require(
            renderer.RenderToImage().pixels_ != image.pixels_,
            "The coating did not shade transmissive glass");
    }
    if (uniform) {
        Require(
            Channel(image, 80, 61, 3) < Channel(opaqueImage, 80, 61, 3),
            "Volume transmission discarded alpha from a clear-only backdrop");
    }
    glass->SetMaterial(material);
    Require(
        renderer.RenderToImage().pixels_ == image.pixels_,
        "A reused glass target changed the frame");
    renderer.SavePng(outputPath);
    std::cout << "Transmission, roughness, thickness and repeat capture passed\n";
}

/**
 * @brief Verify two differently sized Views can reuse their optical pyramids across frames.
 * @param backend Native raster device used by the fixture.
 * @param outputPath Destination PNG file.
 */
void CaptureGlassViews(Backend backend, const std::filesystem::path& outputPath) {
    Scene              scene;
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 10};
    camera.position_.z_                   = 3;
    scene.background_                     = Color{0.03f, 0.05f, 0.20f, 0.65f};
    scene.transmission_backfaces_enabled_ = false;

    /*
     * The opaque line ends the background, then the optical pyramid and glass switch
     * the input assembler to triangles. The colored geometry makes refraction measurable.
     */
    scene
        .CreateChild<Mesh>(
            Geometry::Box(0.5f, 1.5f, 0.2f),
            MeshBasicMaterial{
                {0.1f, 0.8f, 0.2f, 1}
    })
        ->position_.Set(-0.38f, 0, -0.8f);
    const auto line = std::make_shared<Geometry>(
        PrimitiveTopology::LINE_SEGMENTS,
        std::vector<Vertex>{
            {.position_ = {-1, 0, -0.7f}},
            {.position_ = {1, 0, -0.7f}},
        });
    scene.CreateChild<Line>(line)->position_.y_ = -0.45f;
    MeshStandardMaterial glass;
    glass.transmission_ = 0.75f;
    glass.roughness_    = 0.35f;
    glass.thickness_    = 0.25f;
    const auto sphere   = scene.CreateChild<Mesh>(Geometry::Sphere(0.72f, 28, 16), glass);

    /*
     * Distinct extents require independent chains. Repeated paints must use
     * each View's own backdrop and leave earlier composites intact.
     */
    Isolated renderer{
        192, 112, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.Add(SceneView{scene, camera}).SetBounds({0, 0, 112, 112});
    renderer.Add(SceneView{scene, camera}).SetBounds({112, 8, 80, 72});
    const auto first = renderer.RenderToImage();
    Require(
        renderer.RenderToImage().pixels_ == first.pixels_, "Glass View reuse changed its pixels");

    /*
     * Verify that switching off transmission changes the sphere's center in
     * both Views. Restore the glass so the exported frame exercises both chains.
     */
    auto opaque          = glass;
    opaque.transmission_ = 0;
    sphere->SetMaterial(opaque);
    const auto solid = renderer.RenderToImage();
    Require(
        Channel(first, 56, 56, 2) > Channel(solid, 56, 56, 2) + 8 &&
            Channel(first, 152, 44, 2) > Channel(solid, 152, 44, 2) + 8,
        "Both glass Views must sample their own optical backdrop");
    sphere->SetMaterial(glass);
    Require(
        renderer.RenderToImage().pixels_ == first.pixels_, "Glass View repaint changed its pixels");
    renderer.SavePng(outputPath);
    std::cout << "Differently sized glass Views preserved their independent optical captures\n";
}

/**
 * @brief Test Michelle's complete skin, authored optical texture and perspective studio view.
 * @param backend Native raster backend used for this capture.
 * @param modelPath Official Michelle asset containing the SambaDance clip.
 * @param outputPath Destination PNG file.
 */
void CaptureSamba(
    Backend                      backend,
    const std::filesystem::path& modelPath,
    const std::filesystem::path& outputPath) {
    Scene          scene;
    AnimationMixer mixer;
    const auto     camera = sample::ConfigureSamba(scene, mixer, modelPath);
    Isolated       renderer{
        320, 240, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.Add(SceneView{scene, camera});

    /*
     * A seek back to exactly the same time must reproduce the pixels after a different pose.
     */
    mixer.SetTime(1.17);
    const auto frame = renderer.RenderToImage();
    RequireModelCoverage(frame);
    mixer.SetTime(2.83);
    Require(renderer.RenderToImage().pixels_ != frame.pixels_, "Samba skin did not change pose");
    mixer.SetTime(1.17);
    Require(
        renderer.RenderToImage().pixels_ == frame.pixels_,
        "Seeking Samba changed fixed-pose pixels");
    renderer.SavePng(outputPath);
    std::cout << "SambaDance GPU skin, specular map and deterministic seeking passed\n";
}

/**
 * @brief Capture an imported model at a deterministic point on its animation timeline.
 * @param backend Native raster backend used for this capture.
 * @param modelPath Path to the same model on both test hosts.
 * @param outputPath Destination PNG file.
 * @param environment Whether to add the same studio IBL on both rendering devices.
 */
void CaptureModel(
    Backend                      backend,
    const std::filesystem::path& modelPath,
    const std::filesystem::path& outputPath,
    bool                         environment) {
    const auto asset = ModelLoader{}.Load(modelPath);
    Require(bool(asset.scene_), "The imported model did not provide a scene root");
    Scene scene;
    scene.Add(asset.scene_);
    const auto  fittedCamera = sample::FitModelCamera(*asset.scene_);
    const auto& camera =
        asset.cameras_.empty() ? static_cast<const Camera&>(fittedCamera) : *asset.cameras_.front();

    /*
     * A fill and key ensure models without authored lights still exercise PBR.
     */
    scene.CreateChild<AmbientLight>(Color{0.9f, 0.95f, 1, 1}, 0.35f);
    const auto key = scene.CreateChild<DirectionalLight>(Color{1, 0.92f, 0.8f, 1}, 2.3f);
    key->position_ = {-3, 4, 6};
    if (environment) {
        /*
         * Test the indirect material lobes with a deterministic prefiltered environment.
         */
        scene.environment_           = Environment::Studio();
        scene.environment_intensity_ = 0.7f;
    }

    AnimationMixer mixer;
    Isolated       renderer{
        320, 240, {.backend_ = backend, .transparent_background_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.Add(SceneView{scene, camera});
    Image initial;
    if (!asset.animations_.empty()) {
        /*
         * Select one exported action so alternate clips, such as Michelle's TPose, cannot
         * overwrite its tracks. FaceCap exports the facial weight track as its first clip.
         */
        mixer.ClipAction(asset.animations_.front()).Play();
        mixer.SetTime(0);
        initial = renderer.RenderToImage();
        mixer.SetTime(1.17);
    }
    const auto image = renderer.RenderToImage();
    RequireModelCoverage(image);
    if (!asset.animations_.empty()) {
        Require(image.pixels_ != initial.pixels_, "The imported pose did not change");
    }
    renderer.SavePng(outputPath);
    std::cout << "Captured imported model";
    if (!asset.animations_.empty()) {
        std::cout << " playing " << asset.animations_.front()->name_;
    }
    std::cout << '\n';
}

}  // namespace

/**
 * @brief Record identical Metal and Windows raster inputs and check retained and fresh captures.
 * @param argc Argument count.
 * @param argv Backend name, optional PNG path and optional fixture or model selection.
 * @return Zero after checking color, alpha, cache stability and capture dimensions.
 */
int main(int argc, char** argv) try {
    Require(
        argc >= 2 && argc <= 4,
        "Expected metal|d3d12|gles|vulkan [output.png] [--lit|--animated|--maps|--ibl-light|--ibl|"
        "--shadows|--fog|--fog-ortho|--clipping|--transparency|--glass[-rear|-uniform|-msaa|-views|-"
        "dispersion]|"
        "--local-clip|--local-clip-shadows|--clearcoat|--clearcoat-glass|--substrate|\n"
        "--substrate-glass|--post-color|--post-bloom|--post-unreal-bloom|--post-history|"
        "--post-texture|--post-cube|--post-film|--post-glitch|--post-clipped-views|"
        "--depth-preview|--mesh-outline|--"
        "mesh-outline-smaa|--"
        "model=path|--model-"
        "ibl=path|--"
        "samba="
        "path]");
    const std::string_view name = argv[1];
    Require(name == "metal" || name == "d3d12" || name == "gles" || name == "vulkan",
            "Expected metal, d3d12, gles or vulkan");
    const auto backend = name == "metal" ? Backend::METAL :
                         name == "gles" ? Backend::GLES :
                         name == "vulkan" ? Backend::VULKAN : Backend::D3D12;

    /*
     * Imported assets run through the same renderer but have their own camera and assertions.
     */
    constexpr std::string_view kModelPrefix    = "--model=";
    constexpr std::string_view kModelIblPrefix = "--model-ibl=";
    const std::string_view scenario = argc == 4 ? std::string_view{argv[3]} : std::string_view{};
    const bool             modelIbl = scenario.starts_with(kModelIblPrefix);
    if (modelIbl || scenario.starts_with(kModelPrefix)) {
        const auto prefix = modelIbl ? kModelIblPrefix : kModelPrefix;
        CaptureModel(backend, scenario.substr(prefix.size()), argv[2], modelIbl);
        return 0;
    }
    constexpr std::string_view kSambaPrefix = "--samba=";
    if (argc == 4 && std::string_view{argv[3]}.starts_with(kSambaPrefix)) {
        CaptureSamba(backend, std::string_view{argv[3]}.substr(kSambaPrefix.size()), argv[2]);
        return 0;
    }
    if (argc == 4 && std::string_view{argv[3]} == "--transparency") {
        CaptureTransparency(backend, argv[2]);
        return 0;
    }
    if (scenario == "--mesh-outline" || scenario == "--mesh-outline-smaa") {
        CaptureMeshContours(backend, argv[2], scenario == "--mesh-outline-smaa");
        return 0;
    }
    if (scenario == "--depth-preview") {
        CaptureDepthPreview(backend, argv[2]);
        return 0;
    }
    if (scenario == "--post-clipped-views") {
        CaptureClippedViews(backend, argv[2]);
        return 0;
    }
    if (scenario.starts_with("--post-")) {
        CapturePostEffects(backend, argv[2], scenario);
        return 0;
    }
    if (scenario == "--substrate") {
        CaptureSubstrate(backend, argv[2]);
        return 0;
    }
    if (scenario == "--clearcoat") {
        CaptureClearcoat(backend, argv[2]);
        return 0;
    }
    if (scenario == "--local-clip") {
        CaptureLocalClipping(backend, argv[2]);
        return 0;
    }
    if (scenario == "--glass-views") {
        CaptureGlassViews(backend, argv[2]);
        return 0;
    }
    if (scenario == "--glass" || scenario == "--glass-rear" || scenario == "--glass-uniform" ||
        scenario == "--glass-msaa" || scenario == "--glass-dispersion" ||
        scenario == "--clearcoat-glass" || scenario == "--substrate-glass") {
        CaptureGlass(backend, argv[2], scenario);
        return 0;
    }
    const bool animated    = argc == 4 && std::string_view{argv[3]} == "--animated";
    const bool lit         = argc == 4;
    const bool maps        = argc == 4 && std::string_view{argv[3]} == "--maps";
    const bool ibl         = argc == 4 && (std::string_view{argv[3]} == "--ibl" ||
                                   std::string_view{argv[3]} == "--ibl-light");
    const bool sky         = argc == 4 && std::string_view{argv[3]} == "--ibl";
    const bool localShadow = scenario == "--local-clip-shadows";
    const bool shadows     = scenario == "--shadows" || localShadow;
    const bool fogOrtho    = argc == 4 && std::string_view{argv[3]} == "--fog-ortho";
    const bool fog         = fogOrtho || (argc == 4 && std::string_view{argv[3]} == "--fog");
    const bool clipping    = argc == 4 && std::string_view{argv[3]} == "--clipping";
    Require(
        !lit || animated || maps || ibl || shadows || fog || clipping ||
            std::string_view{argv[3]} == "--lit",
        "Unknown comparison scene");
    Scene              scene;
    PerspectiveCamera  camera;
    OrthographicCamera ortho{-3.0f, 3.0f, 2.35f, -2.35f};
    camera.position_.z_ = 5;
    ortho.position_.z_  = camera.position_.z_;
    if (fogOrtho) {
        scene.fog_ = FogExp2{
            .color_ = {0.38f, 0.39f, 0.48f, 1},
              .density_ = 0.23f
        };
    } else if (fog) {
        scene.fog_ = Fog{
            .color_ = {0.38f, 0.39f, 0.48f, 1},
              .near_ = 2.8f, .far_ = 6.0f
        };
    }
    if (clipping) {
        /*
         * Trim part of the lit mesh and unlit transparent layer with the same world plane.
         */
        constexpr std::array kPlanes{
            ClippingPlane{{-1, 0, 0}, 0.25f}
        };
        scene.SetClippingPlanes(kPlanes);
    }
    const auto box   = Geometry::Box(1.9f, 1.6f, 0.8f);
    const auto solid = scene.CreateChild<Mesh>(
        box,
        MeshBasicMaterial{
            .color_ = {2.5f, 0.35f, 0.08f, 1}
    });
    solid->rotation_.y_ = 0.31f;
    solid->rotation_.z_ = 0.21f;

    /*
     * Use an sRGB texture with distinguishable texels and a nonidentity UV view, so both
     * the resource upload and normalized color sampling paths participate in the capture.
     */
    const auto texture = std::make_shared<Texture>(
        Image{
            {2, 2},
            {48, 140, 64, 255, 162, 91, 72, 255, 66, 112, 162, 255, 128, 141, 70, 255}
    },
        TextureColorSpace::SRGB,
        TextureSampling{
            .magnification_ = TextureSampling::Filter::NEAREST,
            .minification_  = TextureSampling::Filter::NEAREST,
            .wrap_u_        = TextureSampling::Wrap::REPEAT,
            .wrap_v_        = TextureSampling::Wrap::MIRRORED_REPEAT});
    const auto patch = scene.CreateChild<Mesh>(
        Geometry::Box(0.47f, 0.62f, 0.38f),
        MeshBasicMaterial{
            .map_ =
                Texture::WithCoordinates(texture, TextureCoordinates{.offset_ = {0.12f, 0.06f}}
                 )
    });
    patch->position_ = {-1.26f, -0.62f, 0.36f};
    const auto layer = scene.CreateChild<Mesh>(
        box,
        MeshBasicMaterial{
            .color_             = {0.08f, 0.25f, 0.8f, 1},
            .opacity_           = 0.55f,
            .fog_               = !fog,
            .force_single_pass_ = true,
            .side_              = MaterialSide::FRONT
    });
    layer->position_ = {0.8f, 0, 0.7f};
    layer->scale_    = {0.42f, 0.62f, 0.42f};

    if (lit) {
        scene.CreateChild<AmbientLight>(Color{0.9f, 0.85f, 1, 1}, 0.25f);
        const auto sun    = scene.CreateChild<DirectionalLight>(Color{1, 0.9f, 0.72f, 1}, 3.0f);
        sun->position_    = {-1, 2, 4};
        sun->cast_shadow_ = shadows;
        const auto point  = scene.CreateChild<PointLight>(Color{0.5f, 0.7f, 1, 1}, 2.75f);
        point->position_  = {1, -1, 2};
        MeshStandardMaterial standard;
        standard.color_     = {0.75f, 0.4f, 0.15f, 1};
        standard.roughness_ = 0.4f;
        standard.metalness_ = 0.35f;
        if (maps) {
            /*
             * Use a second UV set with an independent transform, generated mip samples,
             * and nonconstant normal, roughness, occlusion and emissive inputs.
             */
            const auto&                        base = *solid->GetGeometry();
            std::vector<Geometry::SecondaryUv> secondary;
            secondary.reserve(base.Vertices().size());
            for (const auto& vertex : base.Vertices()) {
                secondary.push_back({
                    Vec2{vertex.uv_.x_ * 0.6f, vertex.uv_.y_ * 0.7f},
                    Vec2{vertex.uv_.x_, vertex.uv_.y_},
                    Vec2{}
                });
            }
            solid->SetGeometry(
                std::make_shared<Geometry>(
                    std::vector<Vertex>(base.Vertices().begin(), base.Vertices().end()),
                    std::vector<std::uint32_t>(base.Indices().begin(), base.Indices().end()),
                    std::vector<SkinVertex>{},
                    std::vector<MorphTarget>{},
                    std::move(secondary)));
            const auto makeMap = [](const std::array<Color, 4>& colors,
                                    TextureColorSpace           colorSpace) {
                Image image{
                    {16, 16},
                    std::vector<std::uint8_t>(16 * 16 * 4)
                };
                for (int y = 0; y < 16; ++y) {
                    for (int x = 0; x < 16; ++x) {
                        const auto& color    = colors[2 * (y >= 8) + (x >= 8)];
                        const auto  i        = 4 * (y * 16 + x);
                        image.pixels_[i]     = std::uint8_t(color.r_ * 255.0f);
                        image.pixels_[i + 1] = std::uint8_t(color.g_ * 255.0f);
                        image.pixels_[i + 2] = std::uint8_t(color.b_ * 255.0f);
                        image.pixels_[i + 3] = std::uint8_t(color.a_ * 255.0f);
                    }
                }
                const auto source = std::make_shared<Texture>(
                    std::move(image),
                    colorSpace,
                    TextureSampling{
                        .mipmap_ = TextureSampling::Mipmap::LINEAR,
                        .wrap_u_ = TextureSampling::Wrap::REPEAT});
                return Texture::WithCoordinates(
                    source,
                    {
                        .channel_ = 1, .offset_ = {0.2f, 0.125f}
                });
            };
            standard.normal_map_ = makeMap(
                {
                    Color{0.58f, 0.47f, 0.95f, 1},
                    {0.43f, 0.58f, 0.96f, 1},
                    {0.47f, 0.57f, 0.98f, 1},
                    {0.58f, 0.61f, 0.97f, 1}
            },
                TextureColorSpace::LINEAR);
            standard.metallic_roughness_map_ = makeMap(
                {
                    Color{1, 0.72f, 0.35f, 1},
                    {1, 0.64f, 0.65f, 1},
                    {1, 0.83f, 0.87f, 1},
                    {1, 0.43f, 0.25f, 1}
            },
                TextureColorSpace::LINEAR);
            standard.ao_map_ = makeMap(
                {
                    Color{0.8f, 0, 0, 1},
                    {0.3f, 0, 0, 1},
                    {0.5f, 0, 0, 1},
                    {   1, 0, 0, 1}
            },
                TextureColorSpace::LINEAR);
            standard.emissive_     = {0.05f, 0.08f, 0.22f, 1};
            standard.emissive_map_ = makeMap(
                {
                    Color{ 0.3f, 0.24f, 0.65f, 1},
                    { 0.8f, 0.24f,  0.1f, 1},
                    {0.07f, 0.12f,  0.3f, 1},
                    { 0.4f,  0.4f,  0.8f, 1}
            },
                TextureColorSpace::SRGB);
            standard.specular_intensity_map_ = makeMap(
                {
                    Color{1, 1, 1, 0.18f},
                    {1, 1, 1,  0.8f},
                    {1, 1, 1,  0.5f},
                    {1, 1, 1,     1}
            },
                TextureColorSpace::LINEAR);
            standard.specular_color_map_ = makeMap(
                {
                    Color{   1, 0.3f, 0.6f, 1},
                    {0.4f,    1, 0.8f, 1},
                    {0.7f, 0.5f,    1, 1},
                    {   1,    1,    1, 1}
            },
                TextureColorSpace::SRGB);
        }
        solid->SetMaterial(standard);
        MeshPhongMaterial phong;
        phong.color_ = {0.53f, 0.6f, 0.85f, 1};
        phong.map_   = texture;
        patch->SetMaterial(phong);
        MeshLambertMaterial lambert;
        lambert.color_   = {0.15f, 0.58f, 0.88f, 1};
        lambert.opacity_ = 0.55f;
        lambert.fog_     = !fog;
        lambert.side_    = MaterialSide::FRONT;
        layer->SetMaterial(lambert);
    }

    if (ibl) {
        /*
         * A directional panorama forces the shader to select faces and filtered bands.
         * Use a second rotation for the visible sky to verify its independent controls.
         */
        std::vector<float> panorama;
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 16; ++x) {
                const float emitter = x >= 4 && x <= 6 && y >= 2 && y <= 4 ? 3.8f : 0.05f;
                panorama.insert(
                    panorama.end(),
                    {0.12f + emitter, 0.14f + 0.8f * emitter, 0.21f + 0.32f * emitter});
            }
        }
        auto environment            = Environment::FromEquirectangular({16, 8}, panorama);
        scene.environment_          = environment;
        scene.environment_rotation_ = 0.43f;
        if (sky) {
            scene.background_environment_ = environment;
        }
        scene.background_rotation_   = -0.27f;
        scene.background_blurriness_ = 0.23f;
    }

    std::shared_ptr<Mesh> caster;
    MeshBasicMaterial     casterMaterial{
            .color_ = {0.45f, 0.37f, 0.31f, 1}
    };
    if (shadows) {
        scene.shadows_enabled_ = true;
        scene.shadow_map_size_ = 128;
        solid->cast_shadow_    = true;
        if (localShadow) {
            /*
             * Cut through the caster while keeping the receiver's full surface.
             */
            constexpr std::array kCasterCut{
                ClippingPlane{{1, 0, 0}, 0.1f}
            };
            casterMaterial.clipping_.SetPlanes(kCasterCut);
            casterMaterial.clipping_.clip_shadows_ = true;
            scene.local_clipping_enabled_          = true;
        }
        caster = scene.CreateChild<Mesh>(Geometry::Box(0.55f, 0.55f, 0.55f), casterMaterial);
        caster->position_      = {-0.1f, 0.25f, 0.8f};
        caster->cast_shadow_   = true;
        solid->receive_shadow_ = true;
    }

    std::shared_ptr<Group> joint;
    if (animated) {
        /*
         * Move, reshape and recolor the Phong mesh using simultaneous GPU skin and morph
         * streams. A second pose below changes both inputs without editing the geometry.
         */
        const auto&      source      = *patch->GetGeometry();
        const auto       vertexCount = source.Vertices().size();
        const SkinVertex rigid{
            {0, 0, 0, 0},
            {1, 0, 0, 0}
        };
        MorphTarget target;
        target.positions_.assign(vertexCount, {0.06f, 0.12f, 0.08f});
        target.normals_.assign(vertexCount, {0.12f, -0.1f, 0.02f});
        target.colors_.assign(vertexCount, {-0.2f, -0.14f, 0, 0});
        patch->SetGeometry(
            std::make_shared<Geometry>(
                std::vector<Vertex>(source.Vertices().begin(), source.Vertices().end()),
                std::vector<std::uint32_t>(source.Indices().begin(), source.Indices().end()),
                std::vector<SkinVertex>(vertexCount, rigid),
                std::vector{target}));
        joint     = scene.CreateChild<Group>();
        auto skin = std::make_shared<Skin>();
        skin->joints_.emplace_back(joint);
        skin->inverse_bind_.push_back(
            {1,
             0,
             0,
             0,
             0,
             1,
             0,
             0,
             0,
             0,
             1,
             0,
             patch->position_.x_,
             patch->position_.y_,
             patch->position_.z_,
             1});
        patch->skin_ = skin;
    }

    Canvas2D canvas;
    canvas.FillRect({6, 7, 17, 11}, {0, 0.5f, 0.1f, 0.5f});
    canvas.FillRect({19, 12, 11, 10}, {0.35f, 0.22f, 0.08f, 0.7f});

    Isolated renderer{
        101,
        79,
        {.backend_ = backend, .transparent_background_ = true, .enable_gpu_timing_ = true}
    };
    renderer.SetOutputTransform({.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true});
    renderer.SetPostEffects({PostEffect{PostEffect::FXAA}});
    const auto& activeCamera = fogOrtho ? static_cast<const Camera&>(ortho) : camera;
    renderer.Add(SceneView{scene, activeCamera});
    renderer.Add(CanvasView{canvas});

    /*
     * Cycle the command allocators through multiple outstanding updates before asking for pixels.
     */
    for (int i = 0; i < 9; ++i) {
        renderer.UpdateViews();
    }
    Image morphed;
    if (animated) {
        /*
         * Change each GPU deformation input separately so one can never mask the other.
         */
        const auto before = renderer.RenderToImage();
        patch->SetMorphWeight(0, 0.65f);
        morphed = renderer.RenderToImage();
        Require(morphed.pixels_ != before.pixels_, "The GPU morph input did not change the frame");
        joint->position_.Set(0.08f, 0.26f, 0);
        joint->rotation_.z_ = 0.19f;
    }
    const auto image = renderer.RenderToImage();
    if (animated) {
        Require(morphed.pixels_ != image.pixels_, "The GPU skin input did not change the frame");
    }
    Require(image.size_ == PixelSize{101, 79}, "Unexpected comparison capture dimensions");
    Require(
        Channel(image, 1, 1, 3) == (sky ? 255 : 0),
        "Unexpected sky or transparent background coverage");
    const auto alpha = Channel(image, 10, 10, 3);
    Require(
        Channel(image, 10, 10, 1) > 60 && (sky ? alpha == 255 : HalfAlpha(alpha)),
        "Premultiplied CanvasView did not survive the HDR output transform");
    Require(
        Channel(image, 46, 38, 0) > (shadows ? 20
                                     : lit   ? 100
                                             : 220) &&
            Channel(image, 46, 38, 3) == 255,
        "The tone-mapped mesh is missing");
    Require(
        renderer.RenderToImage().pixels_ == image.pixels_,
        "Reused backing and PSOs changed a deterministic frame");
    const auto gpu = renderer.TakeGpuFrameTimes();
    if (backend == Backend::D3D12) {
        Require(
            !gpu.empty() && std::ranges::all_of(gpu, [](float ms) { return ms >= 0; }),
            "D3D12 timestamp reporting did not produce a completed query");
    }
    if (argc >= 3) {
        renderer.SavePng(argv[2]);
    }
    if (ibl || shadows) {
        /*
         * Isolate each atlas by varying only its contribution to the material.
         */
        const float intensity = scene.environment_intensity_;
        if (ibl) {
            scene.environment_intensity_ = 0;
        }
        if (shadows) {
            scene.shadows_enabled_ = false;
        }
        Require(
            renderer.RenderToImage().pixels_ != image.pixels_,
            "Disabling environment lighting or shadows did not change the frame");
        scene.environment_intensity_ = intensity;
        scene.shadows_enabled_       = shadows;

        /*
         * Editing the scene does not republish its retained View. Render the
         * restored atlas before testing that failed submissions preserve it.
         */
        Require(
            renderer.RenderToImage().pixels_ == image.pixels_,
            "Restoring environment lighting or shadows did not recover the reference frame");
    }
    if (localShadow) {
        /*
         * Change only the light-space cut. The caster remains clipped in the camera.
         */
        casterMaterial.clipping_.clip_shadows_ = false;
        caster->SetMaterial(casterMaterial);
        Require(
            renderer.RenderToImage().pixels_ != image.pixels_,
            "Caster clipping did not change its shadow");
        casterMaterial.clipping_.clip_shadows_ = true;
        caster->SetMaterial(casterMaterial);
        Require(
            renderer.RenderToImage().pixels_ == image.pixels_,
            "Re-enabling caster clipping did not restore its shadow");
        std::cout << "Local shadow clipping passed\n";
    }
    if (fog || clipping) {
        /*
         * Verify the effect changes camera draws while retaining the same View contents.
         */
        scene.fog_ = std::monostate{};
        scene.SetClippingPlanes({});
        Require(
            renderer.RenderToImage().pixels_ != image.pixels_,
            "Camera raster controls were ignored");
        return 0;
    }
    if (backend == Backend::D3D12) {
        /*
         * A missing backend stage and a native compile error must both fail admission
         * without replacing the images already retained for composition.
         */
        const std::array invalidSources{
            ShaderSources{
                .gles_ = "#version 300 es\nprecision highp float;\nout vec4 color;\n"
                         "void main() { color = vec4(0.0); }"},
            ShaderSources{.d3d12_ = "float4 NxrShaderFragment() : SV_Target { return ; }"}};
        constexpr std::array<std::string_view, 2> kDiagnostics{
            "no D3D12 fragment stage", "NxrShaderFragment"};
        for (std::size_t index = 0; index < invalidSources.size(); ++index) {
            auto shader = std::make_shared<const FullscreenShader>(invalidSources[index]);
            renderer.SetPostEffects({PostEffect::Shader({.program_ = std::move(shader)})});
            bool rejected = false;
            try {
                static_cast<void>(renderer.RenderToImage());
            } catch (const std::exception& error) {
                rejected = std::string_view{error.what()}.find(kDiagnostics[index]) !=
                           std::string_view::npos;
            }
            Require(rejected, "Invalid D3D12 post shader did not report its failed stage");
            renderer.SetPostEffects({PostEffect{PostEffect::FXAA}});
            Require(
                renderer.ComposeToImage(image.size_).pixels_ == image.pixels_,
                "A rejected custom shader invalidated the retained D3D12 image");
        }
    }
    std::cout << "Retained views, transparency, HDR, FXAA and deterministic reuse passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
