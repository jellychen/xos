/**
 * @file avif-fixture.cc
 * @brief Exercise still AVIF, glTF image overrides, and a compressed reference scene.
 */

#include "avif-fixture.h"
#include "official-frame-sequence.h"

#include "nerion/asset/model/loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"

#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Verify the exact RGBA8 pixels after clean aperture, rotation and mirroring.
 * @param image Decoded image in display orientation.
 */
void VerifyOrientation(const Image& image) {
    if (image.size_ != PixelSize{4, 8} || image.pixels_.size() != 4 * 8 * 4) {
        throw std::runtime_error(
            "AVIF display dimensions did not apply clean aperture and rotation");
    }

    // The authored rectangle starts at (1, 2). Rotation and mirroring make both
    // destination axes run backwards through the transposed source rectangle.
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 4; ++x) {
            const int                sx       = 8 - y;
            const int                sy       = 5 - x;
            const std::array<int, 4> expected = {
                40 + 10 * sx, 25 + 17 * sy, 37 + sx + sy, 64 + 7 * sx + 3 * sy};
            for (int channel = 0; channel < 4; ++channel) {
                if (image.pixels_[(y * 4 + x) * 4 + channel] != expected[channel]) {
                    throw std::runtime_error("AVIF display orientation or straight alpha changed");
                }
            }
        }
    }
}

/**
 * @brief Verify that a container with only its file-type box cannot decode as a texture.
 * @param path Standalone AVIF fixture with a valid file-type box.
 */
void VerifyTruncation(const std::filesystem::path& path) {
    std::array<std::uint8_t, 64> header{};
    std::ifstream                file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(header.data()), header.size())) {
        throw std::runtime_error("Could not read the AVIF fixture header");
    }
    try {
        static_cast<void>(Texture::FromEncoded(header));
    } catch (const std::runtime_error& error) {
        if (std::string_view{error.what()}.find("AVIF") != std::string_view::npos) {
            return;
        }
        throw;
    }
    throw std::runtime_error("Truncated AVIF texture was accepted");
}

/**
 * @brief Reproduce the stock Forest House background, multisampling and camera drag.
 * @param path Original Draco-compressed GLB containing AVIF foliage and building textures.
 * @param render Receives the loaded view and a callable for deterministic camera motion.
 */
auto WithOfficialForest(const std::filesystem::path& path, const auto& render) {
    Scene scene;
    scene.Add(ModelLoader{}.Load(path).scene_);
    // Decode the original 0xf6eedc sRGB background into the scene's linear working space.
    const auto linear = [](double byte) {
        return static_cast<float>(std::pow((byte / 255.0 + 0.055) / 1.055, 2.4));
    };
    scene.background_ = Color{linear(246), linear(238), linear(220), 1};
    scene.SetMsaaSamples(4);
    scene.mirrored_msaa_ = true;
    PerspectiveCamera camera{45, 0.1f, 100};
    const SceneView   view{scene, camera};
    return render(view, [&](unsigned frame) {
        const double angle = (frame - 1) * 0.0025;
        camera.position_.Set(static_cast<float>(1.5 * std::cos(angle) + 9 * std::sin(angle)), 4,
                             static_cast<float>(9 * std::cos(angle) - 1.5 * std::sin(angle)));
        camera.LookAt(0, 2, 0);
    });
}

}  // namespace

/**
 * @brief Check AVIF bytes and imported color and data bindings through public APIs.
 */
void VerifyAvifTextures() {
    const std::filesystem::path fixtures{NXR_TEXTURE_FIXTURES};
    const auto                  orientation = fixtures / "avif-orientation.avif";
    VerifyOrientation(Texture::Load(orientation)->GetImage());
    VerifyTruncation(orientation);

    // The flat 10-bit 4:2:0 sample isolates the limited-range and matrix conversion.
    const std::array<int, 4> expected = {70, 130, 180, 181};
    const auto               limited  = Texture::Load(fixtures / "avif-limited.avif");
    const auto&              image    = limited->GetImage();
    if (image.size_ != PixelSize{12, 8} || image.pixels_.size() != 12 * 8 * 4) {
        throw std::runtime_error("The 10-bit AVIF output has an unexpected extent");
    }
    for (std::size_t i = 0; i < image.pixels_.size(); ++i) {
        if (std::abs(static_cast<int>(image.pixels_[i]) - expected[i % 4]) > 2) {
            throw std::runtime_error("10-bit AVIF lost its coded range, matrix or alpha");
        }
    }

    const auto asset = ModelLoader{}.Load(fixtures / "gltf-avif.gltf");
    for (const auto name : {"External", "DataUri", "BufferView"}) {
        // Each node uses the same encoded pixels for sRGB color and linear PBR data.
        const auto* node = asset.scene_->GetObjectByName(name);
        const auto* mesh = node && node->Children().size() == 1
                               ? dynamic_cast<const Mesh*>(node->Children().front().get())
                               : nullptr;
        const auto* pbr  = mesh ? mesh->material_.Standard() : nullptr;
        if (!pbr || !mesh->material_.map_ || !pbr->metallic_roughness_map_ ||
            mesh->material_.map_->ColorSpace() != TextureColorSpace::SRGB ||
            pbr->metallic_roughness_map_->ColorSpace() != TextureColorSpace::LINEAR) {
            throw std::runtime_error("The glTF AVIF image lost its material color space");
        }
        // The wrong source would be the authored 1x1 PNG fallback.
        VerifyOrientation(mesh->material_.map_->GetImage());
        VerifyOrientation(pbr->metallic_roughness_map_->GetImage());
    }
    std::cout << "AVIF orientation, straight alpha, 10-bit YUV, and glTF image sources passed\n";
}

/**
 * @brief Capture the external reference asset with identical view and output settings.
 * @param renderer Renderer used for the forward pass.
 * @param path Local Forest House GLB path.
 * @return Top-down linear RGBA8 image.
 */
Image CaptureAvifForest(Isolated& renderer, const std::filesystem::path& path) {
    const auto asset = ModelLoader{}.Load(path);
    Scene      scene;
    scene.Add(asset.scene_);
    PerspectiveCamera camera{45, 0.1f, 100};
    camera.position_.Set(1.5f, 4, 9);
    camera.LookAt(0, 2, 0);

    // The asset is unlit. Keep the original material alpha modes and compare linear output.
    renderer.SetTransparentBackground(false);
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetClearColor({245 / 255.0f, 238 / 255.0f, 220 / 255.0f, 1});
    return renderer.RenderToImage(SceneView{scene, camera}, {480, 360});
}

/** @copydoc CaptureOfficialForest */
Image CaptureOfficialForest(Isolated& renderer, const std::filesystem::path& path) {
    return WithOfficialForest(path, [&](const SceneView& view, const auto& pose) {
        return CaptureOfficialFrames(renderer, view, pose, kOfficialCaptureFrames,
                                     OutputTransform::DisplaySrgb(ToneMapping::NONE), true);
    });
}

/** @copydoc BenchmarkOfficialForest */
void BenchmarkOfficialForest(const IsolatedOptions& options, const std::filesystem::path& path) {
    WithOfficialForest(path, [&](const SceneView& view, const auto& pose) {
        BenchmarkOfficialFrames(options, view, pose, OutputTransform::DisplaySrgb(ToneMapping::NONE),
                                {}, true);
    });
}

}  // namespace XOS::Nerion::test
