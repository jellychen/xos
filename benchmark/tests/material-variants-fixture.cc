/**
 * @file material-variants-fixture.cc
 * @brief Exercise the public material-selection API and its rendered results.
 */

#include "material-variants-fixture.h"
#include "../../components/nerion/asset/gltf/gltf-loader.h"
#include "nerion/asset/model/loader.h"
#include "nerion/isolated.h"
#include "nerion/renderable/line.h"
#include "nerion/renderable/points.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"
#include "nerion/view/scene-view.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Verify derivative-frame conventions for a shared primitive and all its variants.
 * @details The same primitive appears both directly and through GPU instancing. A third
 * node supplies authored tangents, which must survive either loader convention unchanged.
 */
void VerifyInstanceNormalFrames() {
    using Convention = GLTFLoader::TextureTransformConvention;
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-instance-normal-frames.gltf";
    for (const auto convention : {Convention::KHRONOS, Convention::THREE_JS_R187}) {
        const auto asset = convention == Convention::KHRONOS ? GLTFLoader{}.Load(path)
                                                             : GLTFLoader{}.Load(path, convention);
        const auto verify = [&](const char* name, float normal, float coat) {
            const auto* node = asset.scene_->GetObjectByName(name);
            const auto* mesh = node && node->Children().size() == 1
                                   ? dynamic_cast<const Mesh*>(node->Children().front().get())
                                   : nullptr;
            const auto* material = mesh ? mesh->material_.Standard() : nullptr;
            if (!material || !material->normal_map_ || !material->clearcoat_normal_map_ ||
                material->normal_scale_.y_ != normal || material->clearcoat_normal_scale_.y_ != coat ||
                material->normal_scale_.x_ != std::abs(normal) ||
                material->clearcoat_normal_scale_.x_ != std::abs(coat)) {
                throw std::runtime_error(std::string{"Unexpected glTF normal frame on "} + name);
            }
        };
        const auto check = [&](float scale) {
            const bool repeated = convention == Convention::THREE_JS_R187;
            verify("Ordinary", -scale, scale);
            verify("Instanced", repeated ? scale : -scale, repeated ? -scale : scale);
            verify("Authored", scale, scale);
        };

        /*
         * Replacing the material exercises the cached variant table. Restoring it
         * must recover the original signs without applying another conversion.
         */
        check(0.5f);
        if (!asset.SelectMaterialVariant("Alternate")) {
            throw std::runtime_error("Missing normal-frame variant");
        }
        check(0.75f);
        asset.ResetMaterialVariant();
        check(0.5f);
    }
}

}  // namespace

/**
 * @brief Verify table lookup and independently render the unmodified and selected choices.
 * @param renderer Backend for the four authored material states.
 * @param binary Read the GLB form of the same asset when true.
 * @return Images in base, Glaze, Ink and Archive order.
 */
std::array<Image, 4> CaptureGltfMaterialVariants(Isolated& renderer, bool binary) {
    if (!binary) {
        VerifyInstanceNormalFrames();
    }
    // Decode twice to verify that selecting one asset cannot affect a separately loaded instance.
    const auto path = std::filesystem::path{NXR_TEXTURE_FIXTURES} /
        (binary ? "gltf-material-variants.glb" : "gltf-material-variants.gltf");
    const auto asset = ModelLoader{}.Load(path);
    const auto other = ModelLoader{}.Load(path);
    // The dragon is encoded by a JSON surrogate pair in both fixture containers.
    constexpr std::array<std::string_view, 3> kNames{"Glaze \xf0\x9f\x90\x89", "Ink", "Archive"};
    if (!std::ranges::equal(asset.MaterialVariantNames(), kNames)) {
        throw std::runtime_error("glTF variant names did not preserve Unicode or authored order");
    }
    const auto* left  = asset.scene_->GetObjectByName("Left");
    const auto* right = asset.scene_->GetObjectByName("Right");
    if (!left || !right || left->Children().size() != 4 || right->Children().size() != 4) {
        throw std::runtime_error("glTF variants fixture lost its repeated primitive hierarchy");
    }
    const auto* mesh     = dynamic_cast<const Mesh*>(left->Children()[0].get());
    const auto* repeated = dynamic_cast<const Mesh*>(right->Children()[0].get());
    const auto* line     = dynamic_cast<const Line*>(left->Children()[1].get());
    const auto* points   = dynamic_cast<const Points*>(left->Children()[2].get());
    const auto* untouched = dynamic_cast<const Mesh*>(left->Children()[3].get());
    if (!mesh || !repeated || !line || !points || !untouched ||
        mesh->GetGeometry() != repeated->GetGeometry()) {
        throw std::runtime_error("glTF variants fixture lost its original primitive types");
    }
    const auto geometry = mesh->GetGeometry();
    const auto originalId = mesh->Id();

    Scene scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-2, 2, 1.25f, -1.25f, 0.1f, 16};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    constexpr PixelSize kSize{192, 120};
    const auto capture = [&] { return renderer.RenderToImage(view, kSize); };
    std::array<Image, 4> frames;
    frames[0] = capture();

    // Glaze changes both triangle occurrences and the mapped point cloud. The line has no entry.
    if (!asset.SelectMaterialVariant(kNames[0]) || !mesh->material_.Standard() ||
        !repeated->material_.Standard() || mesh->material_.Standard()->roughness_ != 0.25f ||
        mesh->material_.Standard()->metalness_ != 0.75f || !mesh->material_.Transparent() ||
        line->material_.color_.g_ != 1 || points->material_.color_.b_ != 0.875f) {
        throw std::runtime_error("Glaze variant did not apply PBR, blend, and point materials");
    }
    frames[1] = capture();

    // Invalid choices must leave the current selection intact.
    if (asset.SelectMaterialVariant("missing") || asset.SelectMaterialVariant(kNames.size()) ||
        !mesh->material_.Standard()) {
        throw std::runtime_error("Invalid glTF material variant changed the current selection");
    }
    // Ink has no point entry. It restores that primitive's original material immediately.
    if (!asset.SelectMaterialVariant(std::size_t{1}) || mesh->material_.Standard() ||
        mesh->material_.color_.b_ != 0.875f || points->material_.color_.b_ != 0.0625f ||
        line->material_.color_.g_ != 0.625f || untouched->material_.color_.g_ != 0.5f) {
        throw std::runtime_error("Ink variant did not restore unmapped or preserve unbound objects");
    }
    frames[2] = capture();

    // One line mapping serves two variant indices. The triangles return to their base material.
    if (!asset.SelectMaterialVariant(kNames[2]) || mesh->material_.color_.r_ != 0.75f ||
        line->material_.color_.g_ != 0.625f) {
        throw std::runtime_error("Archive lost its shared mapping or the original triangle tint");
    }
    frames[3] = capture();

    // Restore all mapped objects and verify that the separate instance stayed at its defaults.
    asset.ResetMaterialVariant();
    const auto* otherLeft = other.scene_->GetObjectByName("Left");
    const auto* otherMesh = otherLeft && !otherLeft->Children().empty()
        ? dynamic_cast<const Mesh*>(otherLeft->Children().front().get()) : nullptr;
    if (!otherMesh || otherMesh->material_.Standard() || otherMesh->material_.color_.r_ != 0.75f ||
        mesh->GetGeometry() != geometry || mesh->Id() != originalId ||
        capture().pixels_ != frames.front().pixels_) {
        throw std::runtime_error("Reset changed asset identity, instance isolation or base pixels");
    }
    // Each declared choice must produce visible coverage or color changes in the same camera.
    for (std::size_t index = 1; index < frames.size(); ++index) {
        if (std::ranges::any_of(std::span{frames}.first(index), [&](const Image& earlier) {
                return frames[index].pixels_ == earlier.pixels_;
            })) {
            throw std::runtime_error("A material variant did not produce a distinct image");
        }
    }
    return frames;
}

/**
 * @brief Check that text and binary containers produce the same four material states.
 * @param renderer Backend shared by both captures.
 */
void VerifyGltfMaterialVariants(Isolated& renderer) {
    const auto text   = CaptureGltfMaterialVariants(renderer, false);
    const auto binary = CaptureGltfMaterialVariants(renderer, true);
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index].pixels_ != binary[index].pixels_) {
            throw std::runtime_error("glTF and GLB material variant pixels differed");
        }
    }
    std::cout << "KHR_materials_variants GLTF/GLB, repeated nodes, topology and reset passed\n";
}

}  // namespace XOS::Nerion::test
