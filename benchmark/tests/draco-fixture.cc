/**
 * @file draco-fixture.cc
 * @brief Exercise decoded Draco geometry through skinning, Morph, and PBR rendering.
 */

#include "draco-fixture.h"
#include "skin-state-fixture.h"

#include "nerion/animation/mixer.h"
#include "nerion/asset/model/loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Resolve test fixture names independently of the process working directory.
 * @param filename Name of a Draco fixture or its uncompressed reference.
 * @return Local path passed directly to ModelLoader.
 */
std::filesystem::path Fixture(std::string_view filename) {
    return std::filesystem::path{NXR_TEXTURE_FIXTURES} / filename;
}

/**
 * @brief Compare the special data streams before sampling their result in the shader.
 * @param geometry Imported immutable geometry shared by the two nodes.
 */
void VerifyStreams(const Geometry& geometry) {
    const auto vertices = geometry.Vertices();
    const auto colors   = geometry.Colors();
    const auto skin     = geometry.SkinVertices();
    const auto uv       = geometry.SecondaryUvs();
    if (vertices.size() != 6 || geometry.Indices().size() != 12 ||
        colors.size() != vertices.size() || skin.size() != vertices.size() ||
        uv.size() != vertices.size() || geometry.MorphTargets().size() != 1) {
        throw std::runtime_error("Draco lost an indexed, skinned, or independent vertex stream");
    }
    bool anchorFound = false;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        // The uncompressed UV and the compressed weights must follow the same Draco point order.
        const auto& position      = vertices[i].position_;
        const auto& alternateUv   = uv[i][0];
        const float expectedJoint = position.x_ < -0.3f ? 0.0f : 1.0f;
        if (std::abs(alternateUv.x_ - (position.x_ + 1) * 0.5f) > 1e-6f ||
            std::abs(alternateUv.y_ - (position.y_ + 1) * 0.5f) > 1e-6f ||
            vertices[i].normal_.z_ != 1 || skin[i].weights_[0] != 1 ||
            skin[i].joints_[0] != expectedJoint) {
            throw std::runtime_error("Draco disagrees with the independent UV or joint stream");
        }
        if (position.x_ < -0.5f && position.y_ < 0) {
            anchorFound = std::abs(colors[i].r_ - 228.0f / 255) < 1e-6f &&
                          std::abs(colors[i].g_ - 44.0f / 255) < 1e-6f && colors[i].a_ == 1;
        }
    }
    if (!anchorFound) {
        throw std::runtime_error(
            "Draco vertex color lost normalized components or its point mapping");
    }
}

/**
 * @brief Require a malformed Draco asset to fail through the intended validation path.
 * @param filename Fixture whose compressed payload or attribute ID is invalid.
 * @param message Error fragment identifying the decoder or mapping failure.
 */
void VerifyRejected(std::string_view filename, std::string_view message) {
    try {
        static_cast<void>(ModelLoader{}.Load(Fixture(filename)));
    } catch (const std::runtime_error& error) {
        // Unexpected parser or allocation failures do not prove that Draco rejected the data.
        if (std::string_view{error.what()}.find(message) != std::string_view::npos) {
            return;
        }
        throw;
    }
    throw std::runtime_error("An invalid Draco fixture was accepted");
}

/**
 * @brief Sample an authored instant with two distinct joint keys, including after seeking back.
 */
void VerifyRepeatedTimes() {
    const auto asset = ModelLoader{}.Load(Fixture("gltf-draco-repeated-times.gltf"));
    const auto clip  = asset.animations_.at(0);
    const auto joint = clip->tracks_.at(1).node_.lock();
    if (!joint || clip->tracks_.at(1).times_.size() != 5) {
        throw std::runtime_error(
            "Duplicate glTF keys must preserve both values around the instant");
    }
    AnimationMixer mixer;
    mixer.ClipAction(clip).Play();
    using Sample = std::pair<double, float>;
    constexpr std::array kSamples{
        Sample{  0.0,   0.1f},
        Sample{ 0.25,  0.15f},
        Sample{  0.5,   0.4f},
        Sample{ 0.75,   0.5f},
        Sample{0.375, 0.175f}
    };
    for (const auto& [time, expected] : kSamples) {
        // The first equal-time key shapes the incoming segment. The second takes effect on
        // the exact timestamp and supplies the following segment's start.
        mixer.SetTime(time);
        if (std::abs(joint->position_.y_ - expected) > 1e-6f) {
            throw std::runtime_error("glTF duplicate timestamps changed the sampled joint pose");
        }
    }
}

}  // namespace

/**
 * @brief Draw two skinned nodes sharing decoded geometry while animating only the first.
 * @param renderer Device used for the offscreen forward PBR draw.
 * @param filename Fixture container with the authored mesh and clip.
 * @param skinStates Optional paths for the rest and posed skin inputs and vertex data.
 * @return Rest and animated images sampled 0.75 seconds apart.
 */
std::array<Image, 2> CaptureDraco(
    Isolated& renderer, std::string_view filename,
    const std::array<std::filesystem::path, 2>& skinStates) {
    const auto asset  = ModelLoader{}.Load(Fixture(filename));
    const auto meshes = asset.MorphMeshes();
    if (meshes.size() != 2 || meshes[0]->GetGeometry() != meshes[1]->GetGeometry() ||
        asset.animations_.size() != 1 || asset.animations_[0]->tracks_.size() != 2) {
        throw std::runtime_error("Draco mesh instances lost shared geometry or animation tracks");
    }
    if (!meshes[0]->skin_ || !meshes[1]->skin_ || meshes[0]->skin_ == meshes[1]->skin_ ||
        !meshes[0]->GetMorphTargetIndex("Lift")) {
        throw std::runtime_error("Draco mesh lost the authored skin or Morph target");
    }
    VerifyStreams(*meshes[0]->GetGeometry());

    Scene scene;
    scene.Add(asset.scene_);
    auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(0.1f, 0.3f, 1.5f);
    scene.Add(std::move(light));
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 20};
    const SceneView    view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});

    // Sample the same animation at the same two times as the pinned Three.js reference.
    constexpr PixelSize kSize{96, 72};
    AnimationMixer      mixer;
    mixer.ClipAction(asset.animations_.front()).Play();
    auto rest = renderer.RenderToImage(view, kSize);
    if (!skinStates[0].empty()) {
        WriteSkinState(scene, camera, kSize, skinStates[0]);
    }
    mixer.SetTime(0.75);
    auto posed = renderer.RenderToImage(view, kSize);
    if (!skinStates[1].empty()) {
        WriteSkinState(scene, camera, kSize, skinStates[1]);
    }
    if (meshes[0]->GetMorphWeights()->Values()[0] != 0.75f ||
        meshes[1]->GetMorphWeights()->Values()[0] != 0 || rest.pixels_ == posed.pixels_) {
        throw std::runtime_error("The Draco animation failed to change the visible Morph pose");
    }
    return {std::move(rest), std::move(posed)};
}

/**
 * @brief Compare each compressed container against the decoded control and reject bad inputs.
 * @param renderer Device used for every pose and container.
 */
void VerifyDraco(Isolated& renderer) {
    const auto reference = CaptureDraco(renderer, "gltf-draco-raw.gltf");
    for (const auto filename : {"gltf-draco.gltf", "gltf-draco.glb", "gltf-draco-strip.glb"}) {
        // These containers share the decoded point order and should produce identical readbacks.
        const auto compressed = CaptureDraco(renderer, filename);
        if (compressed[0].pixels_ != reference[0].pixels_ ||
            compressed[1].pixels_ != reference[1].pixels_) {
            throw std::runtime_error("Draco container differs from its raw geometry reference");
        }
    }
    VerifyRejected("gltf-draco-invalid-id.gltf", "Draco attribute mapping");
    VerifyRejected("gltf-draco-truncated.gltf", "Could not decode glTF Draco mesh");
    VerifyRepeatedTimes();
    std::cout
        << "Draco glTF, GLB, strips, animated fallback, and repeated animation times passed\n";
}

}  // namespace XOS::Nerion::test
