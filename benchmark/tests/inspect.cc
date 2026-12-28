/**
 * @file inspect.cc
 * @brief Verify studio shading and compare matched camera renders with Blender Workbench.
 * @details Run nerion_inspect_tests BACKEND [OUTPUT_DIRECTORY [FIXTURE_DIRECTORY
 * [ANGLE_DIRECTORY]]].
 */

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/coordinate.h"
#include "../../components/nerion/renderable/cursor.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/material/inspect.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/utils/write-png.h"

#ifndef NXR_DISABLE_OBJ
#include "../../components/nerion/asset/obj/obj-loader.h"
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Nerion;
namespace fs = std::filesystem;

/**
 * @brief Keep checks active in optimized builds.
 * @param condition Expected invariant.
 * @param reason Diagnostic identifying the failed check.
 * @throws std::runtime_error If the condition is false.
 */
void Check(bool condition, const char* reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Check a single pixel of a linear, single-sample surface at the optical axis.
 * @param frame Captured RGBA8 pixels.
 * @param channel Zero-based component.
 * @return Center pixel component in byte units.
 */
int Center(const Image& frame, int channel) {
    const auto size = frame.size_;
    return frame.pixels_.at(4 * ((size.height_ / 2) * size.width_ + size.width_ / 2) + channel);
}

/**
 * @brief Exercise the view-space lighting path with no reference assets or external lights.
 * @param renderer Explicit raster backend.
 */
void CheckStudio(Isolated& renderer) {
    /*
     * With highlights off, a front-facing plane receives the key and upper fill only.
     * These linear byte values independently check light direction and wrap normalization.
     */
    constexpr PixelSize size{129, 129};
    Scene               scene;
    scene.SetMsaaSamples(1);
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    Inspect material;
    material.specular_highlights_ = false;
    const auto mesh               = scene.CreateChild<Mesh>(Geometry::Plane(), material);
    const auto render             = [&] { return renderer.RenderToImage(scene, camera, size); };
    const auto neutral            = render();
    Check(
        std::abs(Center(neutral, 0) - 86) <= 1 && std::abs(Center(neutral, 1) - 89) <= 1 &&
            std::abs(Center(neutral, 2) - 90) <= 1 && Center(neutral, 3) == 255,
        "Unexpected studio diffuse response");

    /*
     * The material must not depend on the direction, energy or number of scene emitters.
     */
    scene.CreateChild<AmbientLight>(Color{0, 0, 1, 1}, 30);
    scene.CreateChild<DirectionalLight>(Color{1, 0, 0, 1}, 100)->position_.Set(1, 3, 1);
    scene.environment_ = Environment::Studio();
    Check(render().pixels_ == neutral.pixels_, "Scene lighting leaked into Inspect");
    mesh->scale_.x_ = -1;
    Check(render().pixels_ == neutral.pixels_, "Mirroring reversed studio lighting");
    mesh->scale_.x_ = 1;

    /*
     * Looking at the reverse side changes the world normal. A double-sided,
     * camera-relative material should keep exactly the same face-on response.
     */
    camera.position_.z_ = -4;
    Check(render().pixels_ == neutral.pixels_, "Studio lights did not follow the camera");
    camera.position_.z_ = 4;

    /*
     * Test the mapped draw with a saturated green image, then bend its normal
     * away from the key light. Neither edit should require scene irradiance.
     */
    material.map_ = std::make_shared<Texture>(Image{
        {1, 1},
        {0, 255, 0, 255}
    });
    mesh->SetMaterial(material);
    const auto mapped = render();
    Check(
        Center(mapped, 0) == 0 && Center(mapped, 1) == Center(neutral, 1) && Center(mapped, 2) == 0,
        "Inspect ignored base texture");
    material.normal_map_space_ = NormalMapSpace::OBJECT;
    material.normal_map_       = std::make_shared<Texture>(Image{
              {1, 1},
              {255, 128, 128, 255}
    });
    mesh->SetMaterial(material);
    Check(Center(render(), 1) < Center(mapped, 1), "Inspect ignored the object normal map");
    material.map_.reset();
    material.normal_map_.reset();
    mesh->SetMaterial(material);

    /*
     * Screen-space lighting reads auxiliary material attachments. Studio shading
     * must stay independent of the indirect diffuse and reflection passes.
     */
    scene.SetHighQualityRendering();
    const auto high = render();
    Check(std::abs(Center(high, 1) - Center(neutral, 1)) <= 2, "High quality relit Inspect");
    scene.SetHighQualityRendering(false);

    /*
     * Freeze the current publication, then toggle reflection and change tint.
     * No scene rebuild should be needed, and Matcap must retain its own response.
     */
    auto& authored = mesh->GetMaterial();
    Check(authored.Inspect() && !authored.Lit() && !authored.Matcap(), "Wrong shading model");
    authored.MarkNeedsUpdate();
    authored.Inspect()->specular_highlights_ = true;
    authored.Inspect()->metalness_           = 1;
    authored.color_                          = {0.7f, 0.1f, 0, 1};
    Check(render().pixels_ == neutral.pixels_, "Unpublished change reached the GPU");
    authored.MarkNeedsUpdate();
    const auto metal = render();
    Check(Center(metal, 0) > Center(metal, 1) && Center(metal, 2) < 3, "Missing metal tint");
    scene.SetOverrideMaterial(MeshMatcapMaterial{});
    const auto baked = render();
    Check(std::abs(Center(baked, 0) - 128) <= 1, "Matcap did not retain its gray gradient");
    scene.SetOverrideMaterial(material);
    Check(render().pixels_ == neutral.pixels_, "Scene override differs from mesh assignment");
    scene.ClearOverrideMaterial();
    Check(render().pixels_ == metal.pixels_, "Override changed the mesh material");

    /*
     * Read alpha independently of the base map. A discarded fragment must not cover
     * the background, and a later blended draw must still use premultiplied RGB.
     */
    material.alpha_map_  = std::make_shared<Texture>(Image{
         {1, 1},
         {255, 0, 255, 255}
    });
    material.alpha_test_ = 0.5f;
    mesh->SetMaterial(material);
    Check(Center(render(), 3) == 0, "Inspect ignored a green-channel cutout");
    material.alpha_map_.reset();
    material.opacity_    = 0.5f;
    material.alpha_test_ = 0;
    mesh->SetMaterial(material);
    const auto half = render();
    Check(
        std::abs(Center(half, 3) - 128) <= 1 && std::abs(Center(half, 0) - 43) <= 1,
        "Inspect lost blend coverage");
}

/**
 * @brief Render curved surfaces to check the face-normal and highlight switches.
 * @param renderer Selected device.
 * @param directory Optional capture directory.
 */
void CheckNormals(Isolated& renderer, const fs::path& directory) {
    constexpr PixelSize size{640, 320};
    Scene               scene;
    scene.SetMsaaSamples(1);
    PerspectiveCamera camera{33};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    const auto sphere     = Geometry::Sphere(0.86f, 20, 14);
    const auto left       = scene.CreateChild<Mesh>(sphere, Inspect{});
    left->position_.x_    = -1;
    const auto right      = scene.CreateChild<Mesh>(sphere, Inspect{});
    right->position_.x_   = 1;
    const auto render     = [&] { return renderer.RenderToImage(scene, camera, size); };
    const auto flat       = render();
    auto*      surface    = right->GetMaterial().Inspect();
    surface->flat_shaded_ = false;
    const auto smooth     = render();
    Check(flat.pixels_ != smooth.pixels_, "Interpolated normals were ignored");
    if (!directory.empty()) {
        Detail::WritePng(smooth, directory / "normals.png", true);
    }
    surface->roughness_ = 0.12f;
    const auto glossy   = render();
    Check(glossy.pixels_ != smooth.pixels_, "Roughness did not change the highlight");
    surface->specular_highlights_ = false;
    const auto diffuse            = render();
    surface->roughness_           = 1;
    surface->metalness_           = 1;
    Check(
        diffuse.pixels_ == render().pixels_ && glossy.pixels_ != diffuse.pixels_,
        "Diffuse mode still evaluated reflection controls");
}

#ifndef NXR_DISABLE_OBJ
/**
 * @brief Compare only visible object samples while separately checking silhouette coverage.
 * @param capture Rendered image before any editor overlay.
 * @param path Matching sRGB Workbench image.
 */
void CheckReference(const Image& capture, const fs::path& path) {
    const auto  texture   = Texture::Load(path);
    const auto& reference = texture->GetImage();
    Check(
        reference.size_.width_ == capture.size_.width_ &&
            reference.size_.height_ == capture.size_.height_,
        "Reference size mismatch");
    std::size_t changed = 0;
    std::size_t samples = 0;
    double      error   = 0;
    /*
     * Transparent margins must not dilute the measured shading error. A silhouette
     * mismatch is counted separately, so missing or misplaced geometry cannot pass.
     */
    for (std::size_t i = 0; i < capture.pixels_.size(); i += 4) {
        const bool source = reference.pixels_[i + 3] > 127;
        const bool target = capture.pixels_[i + 3] > 127;
        changed += source != target;
        if (source && target) {
            ++samples;
            for (int channel = 0; channel < 3; ++channel) {
                error += std::abs(reference.pixels_[i + channel] - capture.pixels_[i + channel]);
            }
        }
    }
    Check(samples > 100000, "Empty or incomplete studio fixture");
    const double mae = error / (3 * samples);
    std::cout << path.filename() << " visible=" << samples << " coverage_delta=" << changed
              << " rgb_mae=" << mae << std::endl;
    Check(changed < 128 && mae < 0.25, "Studio lighting differs from Blender Workbench");
}

/**
 * @brief Match inspect-reference.py before adding the procedural grid and cursor.
 * @param renderer Explicit native device.
 * @param directory Output location for this backend.
 * @param fixture OBJ and PNG directory exported by Blender.
 */
void Preview(Isolated& renderer, const fs::path& directory, const fs::path& fixture) {
    constexpr PixelSize size{768, 880};
    constexpr float     halfWidth = 3.3f * 768.0f / 880.0f;
    Scene               scene;
    scene.SetMsaaSamples(1);
    scene.Add(OBJLoader{}.Load(fixture / "cube.obj"));
    scene.Add(OBJLoader{}.Load(fixture / "suzanne.obj"));
    PerspectiveCamera camera{35};
    camera.position_.Set(8.5f, -4.15f, 5.15f);
    camera.up_.Set(0, 0, 1);
    camera.LookAt(0, 0, 0.45f);
    OrthographicCamera ortho{-halfWidth, halfWidth, 3.3f, -3.3f};
    ortho.position_ = camera.position_;
    ortho.up_       = camera.up_;
    ortho.LookAt(0, 0, 0.45f);
    Inspect material;
    scene.SetOverrideMaterial(material);
    const auto save = [&](const Camera& view, const char* name) {
        const auto image = renderer.RenderToImage(scene, view, size);
        Detail::WritePng(image, directory / name, true);
        CheckReference(image, fixture / name);
    };
    save(camera, "perspective.png");
    save(ortho, "orthographic.png");
    material.flat_shaded_ = false;
    scene.SetOverrideMaterial(material);
    save(camera, "smooth.png");

    /*
     * A colored metal distinguishes reflection from a tinted diffuse ramp. The same
     * metal with highlights disabled must recover the full unattenuated diffuse tint.
     */
    material.color_     = {0.72f, 0.30f, 0.08f, 1};
    material.metalness_ = 0.85f;
    material.roughness_ = 0.18f;
    scene.SetOverrideMaterial(material);
    save(camera, "metallic.png");
    material.specular_highlights_ = false;
    material.flat_shaded_         = true;
    scene.SetOverrideMaterial(material);
    save(camera, "diffuse.png");

    /*
     * Keep overlays out of the material comparison. In the editor they must remain
     * independent of the solid override and respect the existing depth buffer.
     */
    scene.SetOverrideMaterial(Inspect{});

    /*
     * Use the existing optional object contour for the wider editor view. It has
     * its own enable switch and does not add a mask when only Inspect is used.
     */
    const auto outline = [](auto&& visit, Object3D& object) -> void {
        object.outline_ = ObjectOutline{
            .width_ = 1.1f, .color_ = {0.007f, 0.007f, 0.007f, 0.65f}
        };
        for (const auto& child : object.Children()) {
            visit(visit, *child);
        }
    };
    outline(outline, scene);
    camera.position_.Set(11.5f, -5.62f, 6.7f);
    camera.LookAt(0, 0, 0.28f);
    scene.background_   = Color{0.0467f, 0.0467f, 0.0467f, 1};
    const auto grid     = scene.CreateChild<Coordinate>();
    grid->grid_alpha_   = 0.86f;
    grid->grid_width_   = 1.2f;
    grid->axis_alpha_   = 0.96f;
    grid->max_distance_ = 95;
    grid->x_width_ = grid->y_width_      = 1.5f;
    scene.CreateChild<Cursor>()->radius_ = 15;
    scene.SetSsaa({.samples_ = 4});
    Detail::WritePng(renderer.RenderToImage(scene, camera, size), directory / "editor.png", true);
}
#endif

}  // namespace

/**
 * @brief Run studio checks on one device without backend substitution.
 * @param argc Number of supplied arguments.
 * @param argv Backend, optional output and fixture paths, and optional ANGLE directory.
 * @return Zero when every requested check succeeded.
 */
int main(int argc, char** argv) try {
    Check(argc >= 2 && argc <= 5, "Expected BACKEND [OUTPUT [FIXTURE [ANGLE_DIRECTORY]]]");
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
    if (argc == 5) {
        options.angle_library_directory_ = argv[4];
    }
    Isolated renderer{options};
    Check(renderer.GetBackend() == options.backend_, "Unexpected renderer backend");
    renderer.SetClearColor({0, 0, 0, 0});
    renderer.SetOutputTransform({});
    CheckStudio(renderer);
    renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = true});
    const fs::path directory = argc >= 3 ? argv[2] : "";
    if (!directory.empty()) {
        fs::create_directories(directory);
    }
    CheckNormals(renderer, directory);
    if (argc >= 4 && *argv[3]) {
#ifndef NXR_DISABLE_OBJ
        Preview(renderer, directory, argv[3]);
#else
        throw std::runtime_error("Workbench fixtures require OBJ support");
#endif
    }
    std::cout << name << " inspect checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
