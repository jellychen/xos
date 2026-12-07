/**
 * @file webp-fixture.cc
 * @brief Compare decoded WebP textures, material bindings, and rendered output.
 */

#include "webp-fixture.h"

#include "nerion/animation/mixer.h"
#include "nerion/asset/model/loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Resolve a checked-in fixture filesystem location.
 * @param filename Name of an input model or texture.
 * @return Local path to the file.
 */
std::filesystem::path Fixture(std::string_view filename) {
    return std::filesystem::path{NXR_TEXTURE_FIXTURES} / filename;
}

/**
 * @brief Read the imported single-primitive mesh beneath a named fixture node.
 * @param scene Imported scene root owning the mesh.
 * @param name Name of the glTF node holding the primitive.
 * @return Borrowed mesh whose lifetime is tied to the scene.
 */
const Mesh& FindCard(const Object3D& scene, std::string_view name) {
    const auto* node = scene.GetObjectByName(name);
    const auto* mesh = node && node->Children().size() == 1
                           ? dynamic_cast<const Mesh*>(node->Children().front().get())
                           : nullptr;
    if (!mesh) {
        throw std::runtime_error("WebP fixture lost a named card");
    }
    return *mesh;
}

/**
 * @brief Use opaque linear output and clear previous compositor effects.
 * @param renderer Device that will capture the fixture.
 */
void SetCaptureOutput(Isolated& renderer) {
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
}

/**
 * @brief Check dimensions, alpha, sampling, and texture source identity on CPU.
 * @param root Imported root containing both unlit cards and a PBR card.
 */
void VerifyWebpBindings(const Object3D& root) {
    const auto& blend  = FindCard(root, "WebpBlend").material_;
    const auto& mask   = FindCard(root, "WebpMask").material_;
    const auto& pbr    = FindCard(root, "WebpPbr").material_;
    const auto* params = pbr.Standard();
    if (!blend.map_ || !mask.map_ || !pbr.map_ || !params || !params->emissive_map_ ||
        !params->metallic_roughness_map_) {
        throw std::runtime_error("A glTF WebP material lost its texture");
    }
    const auto& rgba   = blend.map_->GetImage();
    const auto& lossy  = mask.map_->GetImage();
    const auto& linear = *params->metallic_roughness_map_;
    // Odd dimensions and authored alpha distinguish the WebP data from the 1x1 PNG fallback.
    if (rgba.size_ != PixelSize{13, 9} || lossy.size_ != rgba.size_ || rgba.pixels_[0] != 238 ||
        rgba.pixels_[1] != 54 || rgba.pixels_[2] != 41 || rgba.pixels_[3] != 255 ||
        rgba.pixels_[4 * 13 * 8 + 3] != 151 || rgba.pixels_.back() != 0 ||
        lossy.pixels_[4 * 13 * 8 + 3] != 151 ||
        blend.map_->Sampling().mipmap_ != TextureSampling::Mipmap::NONE) {
        throw std::runtime_error("WebP fallback selection, alpha or sampler state changed");
    }
    // Coordinate views retain one sRGB backing texture. The linear data map needs its own
    // GPU transfer function even when it was decoded from the same WebP bytes.
    if (Texture::ImageSource(blend.map_) != Texture::ImageSource(pbr.map_) ||
        Texture::ImageSource(pbr.map_) != Texture::ImageSource(params->emissive_map_) ||
        params->emissive_map_->Coordinates().channel_ != 1 ||
        params->emissive_map_->Coordinates().scale_.x_ != 0.5f ||
        pbr.map_->ColorSpace() != TextureColorSpace::SRGB ||
        linear.ColorSpace() != TextureColorSpace::LINEAR ||
        linear.GetImage().pixels_ != rgba.pixels_) {
        throw std::runtime_error("WebP texture sharing, transformed UVs or color space changed");
    }
}

/**
 * @brief Verify standalone loading and rejection of a truncated WebP container.
 */
void VerifyStandaloneWebp() {
    const auto path    = Fixture("webp-lossless.webp");
    const auto texture = Texture::Load(path);
    if (texture->GetImage().size_ != PixelSize{13, 9} ||
        texture->GetImage().pixels_.front() != 238) {
        throw std::runtime_error("Standalone WebP produced unexpected pixels");
    }
    // Keep the RIFF and WebP signatures while omitting the compressed image.
    std::array<std::uint8_t, 16> prefix{};
    std::ifstream                file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(prefix.data()), prefix.size())) {
        throw std::runtime_error("Could not read the standalone WebP fixture");
    }
    try {
        static_cast<void>(Texture::FromEncoded(prefix));
    } catch (const std::runtime_error& error) {
        if (std::string_view{error.what()}.find("WebP") != std::string_view::npos) {
            return;
        }
        throw;
    }
    throw std::runtime_error("Truncated WebP texture was accepted");
}

}  // namespace

/**
 * @brief Render the texture cards with their authored glTF state.
 * @param renderer Device used for the offscreen forward pass.
 * @param filename WebP glTF, WebP GLB, or PNG reference under the fixture directory.
 * @return Readback in linear RGBA8.
 */
Image CaptureWebpTextures(Isolated& renderer, std::string_view filename) {
    const auto asset = ModelLoader{}.Load(Fixture(filename));
    VerifyWebpBindings(*asset.scene_);
    Scene scene;
    scene.Add(asset.scene_);

    // Position the light relative to the pixel-space cards using the same setup in Three.js.
    auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0.15f, 0.3f, 1.5f);
    scene.Add(std::move(light));
    OrthographicCamera camera{0, 144, 96, 0, 0.1f, 16};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);
    SetCaptureOutput(renderer);
    return renderer.RenderToImage(SceneView{scene, camera}, {144, 96});
}

/**
 * @brief Require the two WebP containers and decoded PNG controls to produce identical pixels.
 * @param renderer Device used for the three independent model loads.
 */
void VerifyWebpTextures(Isolated& renderer) {
    const auto png = CaptureWebpTextures(renderer, "gltf-webp-control.gltf");
    for (const auto filename : {"gltf-webp.gltf", "gltf-webp.glb", "gltf-webp-shared-role.gltf"}) {
        if (CaptureWebpTextures(renderer, filename).pixels_ != png.pixels_) {
            throw std::runtime_error("WebP rendering disagrees with its decoded PNG control");
        }
    }
    VerifyStandaloneWebp();
    std::cout << "WebP glTF, GLB, straight alpha, masks, PBR and decoded PNG controls passed\n";
}

/**
 * @brief Capture the Bath Day animation using one camera and local lights.
 * @param renderer Device used for raster, transmission and readback.
 * @param path Local Bath Day GLB asset.
 * @param seconds Time to sample in the original clip.
 * @return Readback in linear RGBA8.
 */
Image CaptureWebpBath(Isolated& renderer, const std::filesystem::path& path, double seconds) {
    const auto asset = ModelLoader{}.Load(path);
    if (asset.animations_.empty() || asset.animations_.front()->tracks_.empty()) {
        throw std::runtime_error("Bath Day lost its authored animation");
    }
    AnimationMixer mixer;
    mixer.ClipAction(asset.animations_.front()).Play();
    mixer.SetTime(seconds);

    Scene scene;
    scene.Add(asset.scene_);
    scene.Add(std::make_shared<AmbientLight>(Color{1, 1, 1, 1}, 0.22f));
    auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2.1f);
    light->position_.Set(-3, 7, 5);
    scene.Add(std::move(light));
    PerspectiveCamera camera{60, 0.1f, 100};
    camera.position_.Set(-6, 5, 6);
    camera.LookAt(0, 2, 0);
    SetCaptureOutput(renderer);
    return renderer.RenderToImage(SceneView{scene, camera}, {480, 360});
}

}  // namespace XOS::Nerion::test
