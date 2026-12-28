/**
 * @file trace-reuse-tests.cc
 * @brief Exercise synchronous hierarchy reuse across frame, material and geometry edits.
 */

#include "trace-edit-tests.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/scene/group.h"
#include "../../components/nerion-render/tracer/trace-frame-cache.h"
#include "../../components/nerion-render/tracer/trace-scene-update.h"

#include <array>
#include <bit>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Reassemble a device image from borrowed dirty ranges and check every byte.
 * @throws std::runtime_error For an invalid offset, alignment, section length or payload.
 */
void CheckTraceWrites() {
    Detail::TraceDeviceScene base;
    base.film_.Prepare(1, false);
    base.vertices_.resize(512);
    base.faces_.resize(32);
    base.materials_.resize(96);
    base.lighting_.resize(16);
    base.environment_cdf_ = std::make_shared<const std::vector<float>>(139);
    const TraceOptions options;
    auto               next = base;
    if (Detail::TraceSceneUpdate{base, next, options}.HasUploads()) {
        throw std::runtime_error("An unchanged device scene scheduled an upload");
    }

    /*
     * Equal-length film tables can encode different sampling modes. Test signed zero,
     * a packed integer with a NaN payload and an unaligned final cache line as well.
     */
    next.film_.Prepare(0, false);
    next.view_[2].w       = -0.f;
    next.vertices_[201].y = 1.0f;
    next.faces_[13].x     = 17;
    next.materials_[91].x = std::bit_cast<float>(0xffc01234u);
    next.lighting_[1].w   = 3.5f;
    auto weights          = std::make_shared<std::vector<float>>(139);
    weights->back()       = 1.f;
    next.environment_cdf_ = std::move(weights);
    const Detail::TraceSceneUpdate delta{base, next, options};
    if (delta.repack_ || !delta.HasUploads() || delta.vertices_.data_.size() > 64 ||
        delta.film_.data_.empty() || delta.view_.data_.empty()) {
        throw std::runtime_error("Unexpected fixed-layout trace upload volume");
    }
    std::vector<std::byte> actual(Detail::PackTraceDeviceStorage(base));
    std::vector<std::byte> expected(Detail::PackTraceDeviceStorage(next));
    Detail::PackTraceDeviceStorage(base, actual);
    Detail::PackTraceDeviceStorage(next, expected);
    std::size_t end{};
    for (const auto& [offset, data] : delta.PackedWrites()) {
        if (data.empty() || offset < end || offset % 4 || data.size() % 4 ||
            offset > actual.size() || data.size() > actual.size() - offset) {
            throw std::runtime_error("Misaligned, missing or overlapping trace patch");
        }
        std::memcpy(actual.data() + offset, data.data(), data.size());
        end = offset + data.size();
    }
    if (actual != expected) {
        throw std::runtime_error("Partial upload differs from complete trace packing");
    }
    next.lighting_.clear();
    if (!Detail::TraceSceneUpdate{base, next, options}.repack_) {
        throw std::runtime_error("Removed trace section did not invalidate the packed layout");
    }
}

/**
 * @brief Verify a positive gain preserves the sampler while rotation and removal invalidate it.
 * @param capture Nonuniform textured lighting in a private scene snapshot.
 * @throws std::runtime_error If the wrong distribution is shared or a removed one survives.
 */
void CheckEnvironmentReuse(Detail::TraceScene capture) {
    Detail::TraceFrameCache cache;
    cache.PrepareEnvironment(capture);
    const auto first = capture.environment_cdf_;
    if (!first || first->empty()) {
        throw std::runtime_error("Missing environment distribution for a directional HDR image");
    }
    capture.environment_intensity_ *= 0.5f;
    cache.PrepareEnvironment(capture);
    if (capture.environment_cdf_ != first) {
        throw std::runtime_error("An exposure change regenerated environment sampling weights");
    }
    capture.environment_rotation_ = {0, 1, 0, 0};
    cache.PrepareEnvironment(capture);
    if (!capture.environment_cdf_ || capture.environment_cdf_ == first ||
        *capture.environment_cdf_ == *first) {
        throw std::runtime_error("A rotated atlas kept the old environment sampling weights");
    }
    capture.environment_intensity_ = 0;
    cache.PrepareEnvironment(capture);
    if (capture.environment_cdf_ || cache.environment_cdf_) {
        throw std::runtime_error("Disabled environment retained its sampling weights");
    }
}

/**
 * @brief Ensure an interrupted refresh never leaves a partially updated worker available.
 * @throws std::runtime_error If a failed worker or its resources survive checkout.
 */
void CheckRejectedUpdates() {
    const TraceDeviceInfo                     device{};
    const TraceOptions                        options;
    const std::vector<Detail::TracePrimitive> geometry(1);
    Detail::TraceFrameCache                   cache;
    Detail::TraceDeviceScene                  changed;
    changed.view_[0].x = 1;
    for (const bool fail : {false, true}) {
        static_cast<void>(cache.Take(device, options, geometry, {}));
        auto                     lifetime = std::make_shared<int>(0);
        const std::weak_ptr<int> observer = lifetime;
        bool                     called   = false;
        cache.Store(
            std::vector{geometry},
            {},
            {.dispatch_ = [hold = std::move(lifetime)](auto&&...) { (void)hold; },
             .update_ =
                 [&](const Detail::TraceSceneUpdate&) {
                     called = true;
                     if (fail) {
                         throw std::logic_error("Simulated scene transfer failure");
                     }
                     return false;
                 }});
        bool threw = false;
        try {
            if (cache.Take(device, options, geometry, changed)) {
                throw std::runtime_error("Rejected trace update returned a worker");
            }
        } catch (const std::logic_error&) {
            threw = true;
        }
        if (!called || threw != fail || !observer.expired() ||
            cache.Take(device, options, geometry, {})) {
            throw std::runtime_error("An interrupted trace upload retained a stale worker");
        }
    }
}

}

/**
 * @brief Compare every live edit with a newly constructed renderer on the same device.
 * @param backend Explicit backend, with device fallback forbidden by the assertions.
 * @throws std::runtime_error On an unexpected reuse decision or a pixel mismatch.
 */
void CheckTraceReuse(TraceBackend backend) {
    if (backend == TraceBackend::CPU) {
        CheckTraceWrites();
        CheckRejectedUpdates();
    }
    if (backend == TraceBackend::DIRECTX_COMPUTE) {
        return;
    }
    Renderer renderer;
    renderer.SetSize(32, 24);
    renderer.SetSampling(1, 2);
    renderer.options_.backend_ = backend;
    Scene scene;
    scene.background_ = Color{0.1f, 0.17f, 0.21f};
    PhysicalCamera camera{50, 36, 27};
    camera.position_.Set(0, 0, 4);
    ShaderGraph graph;
    const auto  surface = graph.PrincipledNode(Color{0.8f, 0.23f, 0.1f}, 0.25f);
    const auto  mesh    = scene.CreateChild<Mesh>(
        std::make_shared<SphereGeometry>(0.75f, 32, 16), graph.Compile(surface));
    const auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
    light->position_.Set(2, 1, 3);

    /*
     * Vulkan enables buffer addresses at logical device creation. A switch in
     * that capability requires another device even for identical world geometry.
     */
    const bool vulkan =
        backend == TraceBackend::VULKAN_COMPUTE || backend == TraceBackend::VULKAN_RAY_TRACING;
    bool       addressed = false;
    const auto verify    = [&](const std::string& edit, bool reuse = true) {
        auto     actual = renderer.Render(scene, camera);
        Renderer control;
        control.options_    = renderer.options_;
        const auto fresh    = control.Render(scene, camera);
        const bool images   = fresh.bindless_texture_count_ != 0;
        const bool expected = reuse && (!vulkan || images == addressed);
        addressed           = images;
        if (!actual || !fresh || actual.backend_ != backend || fresh.backend_ != backend ||
            actual.gpu_integration_ != (backend != TraceBackend::CPU) ||
            actual.bindless_texture_count_ != fresh.bindless_texture_count_ ||
            actual.linear_pixels_.empty() ||
            actual.linear_pixels_.size() != fresh.linear_pixels_.size()) {
            throw std::runtime_error(
                "Trace submission failed for " + edit + " " + actual.error_ + " " + fresh.error_);
        }
        if (fresh.acceleration_reused_ || actual.acceleration_reused_ != expected) {
            throw std::runtime_error("Unexpected trace hierarchy reuse for " + edit);
        }
        if (actual.image_.pixels_ != fresh.image_.pixels_ ||
            std::memcmp(
                actual.linear_pixels_.data(),
                fresh.linear_pixels_.data(),
                fresh.linear_pixels_.size() * sizeof(Color)) != 0) {
            throw std::runtime_error("Trace reuse changed a pixel for " + edit);
        }
        return std::move(actual.image_.pixels_);
    };
    verify("first frame", false);
    verify("repeat");
    renderer.options_.camera_sampling_ = CameraSampling::PROCEDURAL_SOBOL;
    verify("same-size film");
    renderer.options_.seed_ = 352;
    renderer.SetSampling(3, 3);
    renderer.SetSize(47, 31);
    verify("dispatch constants");
    renderer.options_.camera_sampling_ = CameraSampling::TABULATED_SOBOL;
    camera.SetFocusDistance(3.7f);
    camera.SetAperture(1.4f);
    camera.position_.Set(0.3f, 0, 4);
    verify("aperture and film growth");
    graph.Set(surface, "roughness", 0.7f);
    mesh->SetMaterial(graph.Compile());
    verify("socket");
    light->intensity_ = 0.45f;
    verify("light energy");
    scene.CreateChild<PointLight>(Color{1, 0.6f, 0.1f}, 3.f)->position_.Set(1, 0, 2);
    verify("additional light");
    ShaderGraph glass;
    mesh->SetMaterial(glass.Glass({1, 0.9f, 0.8f}, 0.2f, 1.45f));
    verify("transmission specialization");

    /*
     * Replace same-size images through unrelated graph pools before changing
     * the texture binding policy. Image IDs alone must never identify content.
     */
    const auto setImage = [&](std::uint8_t red) {
        ShaderGraph replacement;
        const auto  texture = std::make_shared<const Texture>(Image{
             {1, 1},
             {red, 64, 97, 255}
        });
        mesh->SetMaterial(replacement.Emission(replacement.ImageTexture(texture)));
    };
    setImage(13);
    verify("image table");
    renderer.SetSampling(1, 2);
    verify("image table relocation");
    setImage(187);
    verify("same-size image");
    renderer.options_.allow_bindless_ = false;
    verify("packed texture");
    setImage(99);
    verify("packed texture bytes");
    mesh->SetMaterial(graph.Compile());
    verify("remove texture");
    const std::array<float, 6> environment{0.25f, 0.0f, 1.0f, 1.0f, 0.1f, 0.3f};
    scene.environment_            = Environment::FromEquirectangular({2, 1}, environment);
    scene.background_environment_ = scene.environment_;
    verify("shared lighting and sky");
    if (backend == TraceBackend::CPU) {
        CheckEnvironmentReuse(Detail::CaptureTraceScene(scene, camera, renderer.options_));
    }
    scene.environment_intensity_ = 0.6f;
    verify("unchanged environment weights");
    scene.environment_rotation_.x_ = 0.37f;
    scene.environment_rotation_.z_ = 0.8f;
    verify("environment rotation");
    const std::array<float, 6> sky{0.65f, 0.2f, 1.0f, 0.1f, 0.7f, 0.3f};
    scene.background_environment_ = Environment::FromEquirectangular({2, 1}, sky);
    verify("split sky");
    scene.environment_.reset();
    scene.background_environment_.reset();
    verify("remove sky and lighting");

    /*
     * A changed transform or blend shape must invalidate traversal even if the
     * number of triangles, material and application scene identity stay fixed.
     */
    mesh->position_.Set(0.4f, 0, 0);
    verify("world transform", false);
    auto        plane = std::make_shared<PlaneGeometry>(1, 1);
    MorphTarget morph;
    morph.relative_ = true;
    morph.positions_.assign(4, Vec3{0.3f, 0, 0.2f});
    mesh->SetGeometry(plane->WithMorphTargets(std::span{&morph, 1}));
    verify("new geometry", false);
    mesh->SetMorphWeight(0, 0.6f);
    verify("morph", false);
    verify("held pose");

    /*
     * Bind only the right edge to the animated joint. Advancing the clip changes
     * the plane's shape without moving the mesh node or replacing the geometry.
     */
    const auto root = scene.CreateChild<Group>();
    const auto tip  = root->CreateChild<Group>();
    auto       skin = std::make_shared<Skin>();
    skin->joints_   = {root, tip};
    skin->inverse_bind_.assign(2, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    const auto              vertices = plane->Vertices();
    const auto              indices  = plane->Indices();
    std::vector<SkinVertex> weights(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        weights[i].joints_[0]  = vertices[i].position_.x_ > 0 ? 1.f : 0.f;
        weights[i].weights_[0] = 1.f;
    }
    const auto skinned = std::make_shared<Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::move(weights));
    mesh->SetGeometry(skinned);
    mesh->skin_ = std::move(skin);

    /*
     * Keep the same vertex color stream layout and graph. Only its payload
     * changes, so the new emission must reach the old triangle hierarchy.
     */
    ShaderGraph paint;
    mesh->SetMaterial(paint.Emission(paint.VertexColor().color_));
    std::array<Color, 4> colors;
    colors.fill({0.9f, 0.1f, 0.1f});
    skinned->SetColors(colors);
    const auto rest = verify("skin binding", false);
    colors.fill({0.1f, 0.9f, 0.1f});
    skinned->SetColors(colors);
    const auto painted = verify("vertex colors");
    if (painted == rest) {
        throw std::runtime_error("Vertex color edit left the emission unchanged");
    }

    /*
     * Hold the sampled half-second pose for another submission. Both the
     * rendered shape and its acceleration structure must survive the pause.
     */
    auto clip       = std::make_shared<AnimationClip>();
    clip->duration_ = 1;
    auto& track     = clip->tracks_.emplace_back();
    track.node_     = tip;
    track.property_ = AnimationTrack::Property::POSITION;
    track.times_    = {0, 1};
    track.keys_     = {
        {   0, 0, 0, 0},
        {0.8f, 0, 0, 0}
    };
    AnimationMixer mixer;
    mixer.ClipAction(clip).Play();
    mixer.Update(0.5);
    const auto posed = verify("animated joint", false);
    if (posed == painted || verify("held joint") != posed) {
        throw std::runtime_error("Skin animation failed to update or retain the sampled pose");
    }
    auto shared = renderer;
    renderer.ClearCache();
    const auto detached = verify("explicit release", false);
    const auto retained = shared.Render(scene, camera);
    if (!retained || !retained.acceleration_reused_ || retained.image_.pixels_ != detached) {
        throw std::runtime_error("Releasing a renderer invalidated another copy's hierarchy");
    }
}
}
