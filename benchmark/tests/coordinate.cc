/**
 * @file coordinate.cc
 * @brief Verify depth, analytic line coverage and View isolation on an explicit raster device.
 * @details Run nerion_coordinate_tests BACKEND [OUTPUT_DIRECTORY] [ANGLE_DIRECTORY].
 */

#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/coordinate.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/material/standard.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/utils/write-png.h"
#include "../../components/nerion/view/view-group.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <variant>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Fail a device check even in release builds.
 * @param condition Expected rendering invariant.
 * @param reason Diagnostic for a failed invariant.
 * @throws std::runtime_error When the device produced an unexpected result.
 */
void Check(bool condition, const char* reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Read a top-down pixel component in a regression capture.
 * @param image Completed RGBA8 frame.
 * @param x Horizontal pixel index.
 * @param y Vertical pixel index.
 * @param channel Component index, defaulting to coverage.
 * @return One byte in the range [0, 255].
 */
int Pixel(const Image& image, int x, int y, int channel = 3) {
    return image.pixels_.at(4 * (image.size_.width_ * y + x) + channel);
}

/**
 * @brief Place an opaque cube in front of and behind each plane, viewed from both sides.
 * @param renderer Explicit device under test.
 * @param camera Perspective or orthographic test camera.
 */
void CheckDepth(Isolated& renderer, Camera& camera) {
    /*
     * A black cube provides identical color on both sides of the crossing.
     * Only depth can decide if the white coordinate axis reaches the center.
     */
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto grid = scene.CreateChild<Coordinate>();
    grid->SetLineWidth(2);
    grid->axis_alpha_ = 1;
    grid->x_color_ = grid->y_color_ = grid->z_color_ = 0xffffff;

    /*
     * The material stays unlit so a light change cannot hide a depth regression.
     */
    MeshBasicMaterial black;
    black.color_             = {0, 0, 0, 1};
    const auto          cube = scene.CreateChild<Mesh>(Geometry::Box(), black);
    constexpr PixelSize size{129, 129};

    /*
     * A Y-facing camera needs a distinct up vector. Both signs of the
     * normal must use identical coverage without face culling.
     */
    constexpr std::array normals{
        Vec3{0, 0, 1},
        Vec3{0, 1, 0},
        Vec3{1, 0, 0}
    };
    for (const auto& normal : normals) {
        grid->SetPlanes(normal.z_ != 0, normal.y_ != 0, normal.x_ != 0);
        camera.up_ = normal.y_ ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
        for (float side : {-1.0f, 1.0f}) {
            camera.position_.Set(5 * side * normal.x_, 5 * side * normal.y_, 5 * side * normal.z_);
            camera.LookAt(0, 0, 0);
            for (float ratio : {1.0f, 2.0f}) {
                const auto center = [&] {
                    return Pixel(renderer.RenderToImage(scene, camera, size, ratio), 64, 64, 0);
                };
                cube->position_.Set(side * normal.x_, side * normal.y_, side * normal.z_);
                Check(center() == 0, "An axis leaked through a foreground cube");
                cube->position_.Set(-side * normal.x_, -side * normal.y_, -side * normal.z_);
                Check(center() > 240, "A background cube hid an axis");
                grid->enabled_ = false;
                Check(center() == 0, "Disabling the grid did not hide its lines");
                grid->enabled_ = true;
                Check(center() > 240, "Re-enabling the grid lost its plane selection");
            }
        }
    }
}

/**
 * @brief Inspect a subpixel line without MSAA or fullscreen antialiasing.
 * @param renderer Device with a transparent clear and linear output.
 */
void CheckCoverage(Isolated& renderer) {
    /*
     * A quarter pixel offset should split the red axis across two rows.
     * Keep the other axis and the lattice disabled to isolate integrated width.
     */
    Scene scene;
    scene.SetMsaaSamples(1);
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    const auto grid    = scene.CreateChild<Coordinate>();
    grid->grid_alpha_  = 0;
    grid->axis_alpha_  = 1;
    grid->x_color_     = 0xff0000;
    grid->x_width_     = 1;
    grid->y_width_     = 0;
    grid->position_.y_ = 0.5f / 129.0f;
    constexpr PixelSize size{129, 129};
    SceneView           view{scene, camera};
    const auto          thin  = renderer.RenderToImage(view, size);
    const auto          outer = Pixel(thin, 70, 63);
    const auto          inner = Pixel(thin, 70, 64);
    Check(
        outer > 5 && outer < inner && inner < 250 && std::abs(outer + inner - 255) < 4,
        "The one-pixel stroke lost fractional coverage");
    Check(
        Pixel(thin, 70, 64, 0) == inner && Pixel(thin, 70, 64, 1) == 0,
        "An authored red axis was not premultiplied");

    /*
     * A retained paint owns its style even when the live object has changed.
     */
    grid->x_color_ = 0x00ff00;
    grid->x_width_ = 3;
    Check(
        renderer.ComposeToImage(view, size).pixels_ == thin.pixels_,
        "Composition used unpainted grid edits");
    const auto thick = renderer.RenderToImage(view, size);
    Check(
        Pixel(thick, 70, 64, 1) > 250 && Pixel(thick, 70, 64, 0) == 0,
        "Changing the axis color did not update the shader");

    /*
     * Sum coverage down one column so a doubled raster ratio is measurable
     * independently of exact subpixel placement or the selected graphics API.
     */
    const auto width = [](const Image& image) {
        int sum = 0;
        for (int y = 0; y < image.size_.height_; ++y) {
            sum += Pixel(image, 70, y);
        }
        return sum / 255.0f;
    };
    Check(std::abs(width(thick) - 3) < 0.1f, "Independent axis width was ignored");
    Check(
        std::abs(width(renderer.RenderToImage(view, size, 2)) - 6) < 0.1f,
        "Raster ratio did not scale line width");

    /*
     * Slide a half-pixel axis through an entire row. The integrated energy
     * must be stable even on exact sample centers and shared pixel borders.
     */
    grid->x_width_ = 0.5f;
    for (int phase = 0; phase <= 8; ++phase) {
        grid->position_.y_ = (phase * 0.25f) / 129.0f;
        Check(
            std::abs(width(renderer.RenderToImage(view, size)) - 0.5f) < 0.02f,
            "A moving hairline changed opacity at a pixel boundary");
    }
    grid->x_width_ = 0.1f;
    Check(
        std::abs(width(renderer.RenderToImage(view, size)) - 0.1f) < 0.02f,
        "The thinnest enabled stroke disappeared");

    /*
     * The paint and compose paths must retire both old style and depth
     * when the last plane goes away.
     */
    grid->SetPlanes(false, false, false);
    renderer.UpdateView(view, size);
    Check(width(renderer.ComposeToImage(view, size)) == 0, "An empty selection retained ink");
    grid->SetPlanes(true, false, false);
    grid->scale_.x_ = 0;
    Check(width(renderer.RenderToImage(view, size)) == 0, "A collapsed grid wrote coverage");
}

/**
 * @brief Integrate stroke coverage across its normal in screen space.
 * @param stroke Image with the requested width, centered on the probe row.
 * @param solid Same camera and style with the central rows fully covered.
 * @param along Probe column for a horizontal stroke, or row for a vertical stroke.
 * @param vertical Sample a vertical stroke across its width.
 * @return Width in raster pixels, independent of distance and grazing-angle fades.
 */
float ScreenWidth(const Image& stroke, const Image& solid, int along, bool vertical = false) {
    /*
     * A coincident wide stroke supplies the local opacity on every row. This
     * separates geometry from the intentional fade near the horizon.
     */
    float     sum    = 0;
    const int center = (vertical ? stroke.size_.width_ : stroke.size_.height_) / 2;
    for (int across = center - 2; across <= center + 2; ++across) {
        const int x         = vertical ? across : along;
        const int y         = vertical ? along : across;
        const int reference = Pixel(solid, x, y);
        Check(reference > 40, "The width probe missed its reference stroke");
        sum += float(Pixel(stroke, x, y)) / float(reference);
    }
    return sum;
}

/**
 * @brief Compare an axis and an ordinary grid division at multiple scales in both projections.
 * @param renderer Hardware device under test, with transparent linear output.
 */
void CheckScreenWidth(Isolated& renderer) {
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto guide   = scene.CreateChild<Coordinate>();
    guide->y_width_    = 0;
    guide->axis_alpha_ = 1;
    guide->grid_alpha_ = 0;
    PerspectiveCamera   perspective{80, 0.01f, 2000};
    OrthographicCamera  orthographic{-0.25f, 0.25f, 0.25f, -0.25f, 0.01f, 2000};
    constexpr PixelSize size{129, 129};

    /*
     * Keep the axis horizontal while tilting the construction plane. The
     * perspective depth gradient is steepest at the shallowest angle.
     */
    float worst = 0;
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &orthographic}) {
        for (const float cosine : {1.0f, 0.2f}) {
            const float sine = std::sqrt(1 - cosine * cosine);
            for (const float distance : {0.125f, 8.0f, 512.0f}) {
                camera->position_.Set(0, -distance * sine, distance * cosine);
                camera->LookAt(0, 0, 0);
                for (const float zoom : {0.75f, 3.0f}) {
                    camera->SetZoom(zoom);
                    guide->x_width_  = 8;
                    const auto solid = renderer.RenderToImage(scene, *camera, size);
                    for (const float width : {0.5f, 0.9f, 2.0f, 3.0f}) {
                        guide->x_width_    = width;
                        const auto  stroke = renderer.RenderToImage(scene, *camera, size);
                        const float actual = ScreenWidth(stroke, solid, 64);
                        worst              = std::max(worst, std::abs(actual - width));
                    }
                }
            }
        }
    }

    /*
     * Probe the same receding stroke at the near end, center and far end
     * in a single image. This catches apparent taper along a perspective ray.
     */
    guide->x_width_ = 0;
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &orthographic}) {
        camera->position_.Set(0, -4, 3);
        camera->LookAt(0, 0, 0);
        camera->SetZoom(1.5f);
        guide->y_width_  = 8;
        const auto solid = renderer.RenderToImage(scene, *camera, size);
        for (const float width : {0.5f, 0.9f, 2.0f, 3.0f}) {
            guide->y_width_   = width;
            const auto stroke = renderer.RenderToImage(scene, *camera, size);
            for (const int row : {20, 64, 108}) {
                const float actual = ScreenWidth(stroke, solid, row, true);
                worst              = std::max(worst, std::abs(actual - width));
            }
        }
    }
    std::cout << "Maximum axis width error: " << worst << " raster pixels\n";
    Check(worst < 0.025f, "A camera change altered the axis width");

    /*
     * Focus on a nonzero division. An isolated cell edge must follow the
     * same width contract as the axes even as the visible decade changes.
     */
    guide->axis_alpha_ = 0;
    guide->grid_alpha_ = 1;
    worst              = 0;
    for (Camera* camera : std::array<Camera*, 2>{&perspective, &orthographic}) {
        for (const float scale : {0.1f, 1.0f, 10.0f}) {
            camera->SetZoom(camera->IsOrthographic() ? 0.125f / scale : 1.5f);
            camera->position_.Set(0, -1.4f * scale, 1.8f * scale);
            camera->LookAt(0, scale, 0);
            guide->grid_width_ = 8;
            const auto solid   = renderer.RenderToImage(scene, *camera, size);
            for (const float width : {0.5f, 0.9f, 2.0f}) {
                guide->grid_width_ = width;
                const auto  stroke = renderer.RenderToImage(scene, *camera, size);
                const float actual = ScreenWidth(stroke, solid, 76);
                worst              = std::max(worst, std::abs(actual - width));
            }
        }
    }
    std::cout << "Maximum grid width error: " << worst << " raster pixels\n";
    Check(worst < 0.025f, "A camera change altered the grid width");
}

/**
 * @brief Verify opacity inheritance and keep grid crossings within the authored alpha.
 * @param renderer Device configured for linear premultiplied readback.
 */
void CheckOpacity(Isolated& renderer) {
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto         parent = scene.CreateChild<Object3D>();
    const auto         grid   = parent->CreateChild<Coordinate>();
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 20};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    constexpr PixelSize size{129, 129};
    grid->SetLineWidth(1);
    grid->axis_alpha_ = 0.5f;
    grid->grid_alpha_ = 0;
    parent->SetOpacity(0.5f);
    grid->SetOpacity(0.5f);
    const auto axis = renderer.RenderToImage(scene, camera, size);
    Check(
        std::abs(Pixel(axis, 64, 64) - 32) <= 1, "Parent, guide and axis opacity did not multiply");

    /*
     * A fully hidden axis should expose the lattice beneath. A pure green
     * grid also checks that the color and opacity paths remain independent.
     */
    grid->grid_alpha_  = 1;
    grid->axis_alpha_  = 0;
    grid->grid_color_  = 0x00ff00;
    const auto lattice = renderer.RenderToImage(scene, camera, size);
    Check(
        std::abs(Pixel(lattice, 64, 64) - 64) <= 1 &&
            Pixel(lattice, 64, 64, 1) == Pixel(lattice, 64, 64) && Pixel(lattice, 64, 64, 0) == 0,
        "Grid opacity or authored color was lost");

    /*
     * Every plane can contribute at the origin. The combined result cannot
     * exceed the opacity of a single stroke, regardless of submission order.
     */
    parent->SetOpacity(1);
    grid->axis_alpha_ = 1;
    grid->SetLineWidth(2);
    camera.position_.Set(3, 3, 3);
    camera.LookAt(0, 0, 0);
    for (unsigned mask = 0; mask < 8; ++mask) {
        grid->SetPlanes(mask & 1, mask & 2, mask & 4);
        const auto frame = renderer.RenderToImage(scene, camera, size);
        const auto alpha = Pixel(frame, 64, 64);
        Check(
            mask ? (alpha > 110 && alpha <= 128) : alpha == 0,
            "Unexpected plane intersection alpha");
    }
}

/**
 * @brief Verify that disabled guides do not acquire depth or issue a fullscreen pass.
 */
void CheckPlan() {
    Scene scene;
    scene.SetMsaaSamples(4);
    PerspectiveCamera camera;
    camera.position_.Set(3, 2, 6);
    camera.LookAt(0, 0, 0);
    SceneView  view{scene, camera};
    const auto grid = scene.CreateChild<Coordinate>();
    scene.CreateChild<Mesh>(Geometry::Box(), MeshBasicMaterial{});
    Detail::Compositor compositor;
    const auto         verify = [&](bool enabled) {
        const auto& frame = compositor.Build(view, {144, 144}, 1, {0, 0, 0, 0});
        const auto  count =
            std::count_if(frame.passes_.begin(), frame.passes_.end(), [](const auto& pass) {
                return std::holds_alternative<Detail::CoordinatePass>(pass);
            });
        Check(count == int(enabled), "Grid pass count did not match visible guide count");
        const bool sampleDepth =
            std::any_of(frame.targets_.begin(), frame.targets_.end(), [](const auto& target) {
                return target.sample_depth_;
            });
        Check(sampleDepth == enabled, "Grid left a stale depth request on a retained View");
        compositor.Finish(true);
    };

    /*
     * Reuse the same backing to catch stale resources when live settings change.
     */
    grid->SetPlanes(true, true, true);
    verify(true);
    grid->enabled_ = false;
    verify(false);
    grid->enabled_ = true;
    grid->SetOpacity(0);
    verify(false);
    grid->SetOpacity(1);
    verify(true);
    grid->SetLineWidth(0);
    verify(false);
    grid->SetLineWidth(1);
    grid->visible_ = false;
    verify(false);
}

/**
 * @brief Compare an off-center camera tile with its matching full-frame pixels.
 * @param renderer Explicit GPU device.
 * @param camera Camera whose view offset and zoom are restored before returning.
 */
void CheckTile(Isolated& renderer, Camera& camera) {
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto guide   = scene.CreateChild<Coordinate>();
    guide->grid_alpha_ = guide->axis_alpha_ = 1;
    guide->SetPlanes(true, true, true);
    camera.position_.Set(4, 5, 6);
    camera.LookAt(0, 0, 0);
    camera.SetZoom(1.4f);
    const auto full = renderer.RenderToImage(scene, camera, {256, 256});
    camera.SetViewOffset(256, 256, 32, 48, 128, 128);
    const auto tile = renderer.RenderToImage(scene, camera, {128, 128});
    camera.ClearViewOffset();
    camera.SetZoom(1);

    /*
     * Compare coverage as well as a non-empty lower bound. A shader that
     * incorrectly rejects both views must not pass an equality-only check.
     */
    int ink           = 0;
    int absoluteError = 0;
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            const int alpha = Pixel(tile, x, y);
            ink += alpha;
            absoluteError += std::abs(alpha - Pixel(full, x + 32, y + 48));
        }
    }
    Check(
        ink > 128 * 128 && absoluteError < 128 * 128,
        "A camera tile changed grid scale or alignment");
}

/**
 * @brief Verify orthographic camera distance independence and a continuous decimal scale.
 * @param renderer Native device under test.
 */
void CheckZoom(Isolated& renderer) {
    Scene scene;
    scene.SetMsaaSamples(1);
    const auto guide   = scene.CreateChild<Coordinate>();
    guide->axis_alpha_ = 0;
    guide->grid_alpha_ = 1;
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 50};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    constexpr PixelSize size{256, 256};
    const auto          start = renderer.RenderToImage(scene, camera, size);
    camera.position_.z_       = 20;
    Check(
        renderer.RenderToImage(scene, camera, size).pixels_ == start.pixels_,
        "Orthographic dolly changed construction spacing");

    /*
     * A tenfold zoom brings the next decade to the same screen positions.
     * Allow single-byte rounding at edges and in the radial fade.
     */
    camera.SetZoom(10);
    const auto zoom = renderer.RenderToImage(scene, camera, size);
    int        ink  = 0;
    for (std::size_t offset = 3; offset < start.pixels_.size(); offset += 4) {
        ink += start.pixels_[offset];
        Check(
            std::abs(start.pixels_[offset] - zoom.pixels_[offset]) <= 1,
            "Adjacent grid decades do not meet continuously");
    }
    Check(ink > 256 * 256, "Orthographic grid is blank");
}

/**
 * @brief Ensure two adjacent Views retain separate colors, guide lists and depth.
 * @param renderer GPU rendering both Scenes in one submission.
 */
void CheckViews(Isolated& renderer) {
    Scene              left;
    Scene              right;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    const auto red  = left.CreateChild<Coordinate>();
    const auto blue = right.CreateChild<Coordinate>();
    for (const auto& grid : {red, blue}) {
        grid->grid_alpha_ = 0;
        grid->axis_alpha_ = 1;
        grid->SetLineWidth(2);
    }
    red->x_color_ = red->y_color_ = 0xff0000;
    blue->x_color_ = blue->y_color_ = 0x0000ff;
    left.SetSsaa({.samples_ = 4});
    right.SetMsaaSamples(1);

    /*
     * Only the right sibling owns an occluder. Its depth must stay local.
     */
    MeshBasicMaterial black;
    black.color_        = {0, 0, 0, 1};
    const auto block    = right.CreateChild<Mesh>(Geometry::Box(), black);
    block->position_.z_ = 1;
    ViewGroup root;
    root.Add(SceneView{left, camera}).SetBounds({0, 0, 96, 96});
    root.Add(SceneView{right, camera}).SetBounds({96, 0, 96, 96});
    constexpr PixelSize size{192, 96};
    const auto          pair = renderer.RenderToImage(root, size);
    Check(
        Pixel(pair, 48, 48, 0) >= 250 && Pixel(pair, 48, 48, 2) == 0,
        "The neighboring View overwrote a supersampled grid");
    Check(
        Pixel(pair, 144, 48, 2) == 0 && Pixel(pair, 108, 48, 2) >= 250,
        "The neighboring View used the wrong depth or guide color");

    /*
     * A compose-only submission samples the last successful paint of each
     * sibling, including its depth attachment and immutable guide palette.
     */
    red->enabled_   = false;
    block->visible_ = false;
    Check(
        renderer.ComposeToImage(root, size).pixels_ == pair.pixels_,
        "Unpainted sibling edits changed retained guides");
    const auto updated = renderer.RenderToImage(root, size);
    Check(
        Pixel(updated, 48, 48) == 0 && Pixel(updated, 144, 48, 2) >= 250,
        "A repaint did not publish independent guide edits");
}

/**
 * @brief Capture the XY default from a Z-up perspective viewport.
 * @param renderer A device with display encoding enabled.
 * @param directory Destination for the unmodified render.
 */
void Viewport(Isolated& renderer, const std::filesystem::path& directory) {
    /*
     * Match the camera at twelve world units, a 50 mm lens on a 72 mm
     * horizontal viewport, and two physical pixels per logical point.
     */
    Scene scene;
    scene.SetMsaaSamples(1);
    scene.background_ = Color{0.04971f, 0.04971f, 0.04971f, 1};
    scene.CreateChild<Coordinate>();
    PerspectiveCamera camera{56.64271f, 0.01f, 1000};
    camera.up_        = {0, 0, 1};
    const float scale = 12.0f / std::sqrt(125.0f);
    camera.position_.Set(6 * scale, -8 * scale, 5 * scale);
    camera.LookAt(0, 0, 0);
    const auto image = renderer.RenderToImage(scene, camera, {1340, 1003}, 2);
    Detail::WritePng(image, directory / "viewport.png", true);
}

/**
 * @brief Show a shaded mesh crossing the XZ plane and save both one- and three-plane views.
 * @param renderer Selected hardware backend.
 * @param directory Destination for PNG evidence of this device's output.
 */
void Preview(Isolated& renderer, const std::filesystem::path& directory) {
    /*
     * The knot intersects the grid and exposes the occlusion test in the
     * center as well as away from the axes.
     */
    Scene scene;
    scene.background_ = Color{0.011f, 0.017f, 0.031f, 1};
    scene.SetMsaaSamples(1);
    const auto grid = scene.CreateChild<Coordinate>();
    grid->SetPlanes(false, true, false);
    grid->max_distance_ = 54;
    grid->grid_color_   = 0xa8bad1;
    grid->grid_width_   = 0.65f;
    grid->grid_alpha_   = 0.25f;
    grid->axis_alpha_   = 0.95f;
    grid->x_color_      = 0xff6056;
    grid->y_color_      = 0x44ee97;
    grid->z_color_      = 0x539fff;
    MeshStandardMaterial enamel;
    enamel.color_     = {0.69f, 0.79f, 0.97f, 1};
    enamel.roughness_ = 0.28f;
    enamel.metalness_ = 0.17f;
    const auto knot   = scene.CreateChild<Mesh>(Geometry::TorusKnot(1, 0.32f, 300, 48), enamel);
    knot->position_.Set(0, 0.48f, 0);
    scene.CreateChild<AmbientLight>(Color{0.42f, 0.56f, 0.96f}, 0.65f);
    scene.CreateChild<DirectionalLight>(Color{1, 0.93f, 0.85f}, 3.5f)->position_.Set(-4, 6, 3);
    scene.CreateChild<DirectionalLight>(Color{0.31f, 0.72f, 1}, 4.5f)->position_.Set(2, 3, -3);
    PerspectiveCamera camera{40};
    camera.position_.Set(4.6f, 3.6f, 6.7f);
    camera.LookAt(0, 0.45f, 0);
    constexpr PixelSize size{960, 600};
    renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = true});
    std::filesystem::create_directories(directory);
    Viewport(renderer, directory);
    Detail::WritePng(renderer.RenderToImage(scene, camera, size), directory / "xz.png", true);
    grid->SetPlanes(true, true, true);
    grid->grid_alpha_ = 0.12f;
    Detail::WritePng(renderer.RenderToImage(scene, camera, size), directory / "xyz.png", true);
}

}  // namespace

/**
 * @brief Run all checks with the requested device, rejecting any backend substitution.
 * @param argc Number of command-line arguments.
 * @param argv Backend, optional PNG output directory and optional ANGLE directory.
 * @return Zero only when every device check succeeded.
 */
int main(int argc, char** argv) try {
    using namespace XOS::Nerion;
    Check(argc >= 2 && argc <= 4, "Expected BACKEND [OUTPUT_DIRECTORY] [ANGLE_DIRECTORY]");

    /*
     * Each invocation checks a single explicitly selected native device.
     */
    IsolatedOptions        options;
    const std::string_view name{argv[1]};
    if (name == "metal") {
        options.backend_ = Backend::METAL;
    } else if (name == "gles") {
        options.backend_ = Backend::GLES;
    } else if (name == "vulkan") {
        options.backend_ = Backend::VULKAN;
    } else if (name == "d3d12") {
        options.backend_ = Backend::D3D12;
    } else {
        throw std::invalid_argument("Unknown raster backend");
    }
    if (argc == 4) {
        options.angle_library_directory_ = argv[3];
    }
    Isolated renderer{options};
    Check(renderer.GetBackend() == options.backend_, "Unexpected renderer backend");
    renderer.SetOutputTransform({});
    renderer.SetClearColor({0, 0, 0, 0});
    PerspectiveCamera  perspective{45, 0.1f, 20};
    OrthographicCamera orthographic{-2, 2, 2, -2, 0.1f, 20};
    CheckDepth(renderer, perspective);
    CheckDepth(renderer, orthographic);
    CheckPlan();
    CheckCoverage(renderer);
    CheckScreenWidth(renderer);
    CheckOpacity(renderer);
    CheckTile(renderer, perspective);
    CheckTile(renderer, orthographic);
    CheckZoom(renderer);
    CheckViews(renderer);

    /*
     * The image export is optional so build agents can run without a writable
     * repository checkout.
     */
    if (argc >= 3) {
        Preview(renderer, argv[2]);
    }
    std::cout << name << " coordinate checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
