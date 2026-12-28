/**
 * @file nerion-d3d12-host.cc
 * @brief Validate native HWND presentation and an application-owned Direct3D resource handoff.
 */

#include "../../components/nerion/adapter/backend/d3d12/blend-state.h"
#include "../../components/nerion/adapter/backend/d3d12/graphics.h"
#include "../../components/nerion/adapter/backend/d3d12/mip-chain.h"
#include "../../components/nerion/adapter/backend/d3d12/pipelines.h"
#include "../../components/nerion/adapter/backend/d3d12/pose-uploads.h"
#include "../../components/nerion/adapter/backend/d3d12/window.h"
#include "../../components/nerion/adapter/backend/d3d12/world-light-uploads.h"
#include "../../components/nerion/adapter/compact-raster-instance.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/postprocess/fullscreen-shader.h"
#include "../../components/nerion/postprocess/pass/emissive-lighting.h"
#include "../../components/nerion/postprocess/pass/world-occluder-partitions.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/renderable/sprite.h"
#include "../../components/nerion/scene/camera/cube.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/rect-area.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../common/functional/scope-exit.h"

#if defined(NXR_HAS_SKIA)
#include "include/core/SkCanvas.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <numeric>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using namespace XOS::Nerion;
using XOS::Common::ScopeExit;
using XOS::Nerion::Detail::D3D::Allocate;
using XOS::Nerion::Detail::D3D::BufferDescription;
using XOS::Nerion::Detail::D3D::Check;
using XOS::Nerion::Detail::D3D::ComPtr;

/**
 * @brief Measure staging writes through the frame's native upload pages.
 * @param slot Active slot whose page cursors include the tested transfers.
 * @return Byte count in the pooled upload pages.
 */
[[nodiscard]] std::size_t UsedUploadBytes(const Detail::D3D::FrameSlot& slot) {
    return std::accumulate(
        slot.uploads_.begin(),
        slot.uploads_.end(),
        std::size_t{},
        [](std::size_t total, const auto& page) { return total + page.used_; });
}

/**
 * @brief Verify that alternating shadow and beauty poses share their frame-slot uploads.
 */
void VerifyPoseUploads() {
    using Detail::Matrix;
    using Detail::D3D::FrameSlot;
    using Detail::D3D::PoseUploads;

    /*
     * The override owns new Morph weights while borrowing the first rig's palette.
     * A different rig between draws must leave both earlier arrays available.
     */
    const auto rig = Detail::DrawPose::Make(
        std::vector<Matrix>(32, Matrix{1}), Detail::MorphInfluences{glm::uvec4{1}});
    const auto other = Detail::DrawPose::Make(
        std::vector<Matrix>(48, Matrix{1}), Detail::MorphInfluences{glm::uvec4{2}});
    const auto overridePose = Detail::DrawPose::WithMorph(
        rig, Detail::MorphInfluences{glm::uvec4{3}, glm::uvec4{4}}, false);
    Detail::D3D::Stream stream{{}, false};
    PoseUploads         palettes;
    PoseUploads         morphs;

    const auto stage = [&](FrameSlot& slot, const Detail::DrawPose& pose) {
        const auto palette =
            palettes.Stage(stream.device_.Get(), slot, std::as_bytes(pose.Palette()));
        const auto morph =
            morphs.Stage(stream.device_.Get(), slot, std::as_bytes(std::span{pose.morph_}));
        return std::pair{palette, morph};
    };

    auto&      slot     = stream.Begin();
    const auto first    = stage(slot, *rig);
    const auto separate = stage(slot, *other);
    const auto edited   = stage(slot, *overridePose);
    if (first.first == separate.first || first.second == separate.second ||
        edited.first != first.first || edited.second == first.second ||
        edited.second == separate.second) {
        throw std::runtime_error("D3D12 pose reuse did not preserve the independent arrays");
    }
    const auto expected =
        rig->Palette().size_bytes() + other->Palette().size_bytes() +
        (rig->morph_.size() + other->morph_.size() + overridePose->morph_.size()) *
            sizeof(glm::uvec4);
    constexpr unsigned kPasses = 13;
    for (unsigned pass = 1; pass < kPasses; ++pass) {
        /*
         * Repeat a different draw order as a light atlas and camera would do.
         */
        if (stage(slot, *other) != separate || stage(slot, *overridePose) != edited ||
            stage(slot, *rig) != first || UsedUploadBytes(slot) != expected) {
            throw std::runtime_error("D3D12 uploaded an already staged pose again");
        }
    }
    /*
     * Hold the previous list in flight. The next list needs its own upload
     * storage even when it refers to the same immutable CPU arrays.
     */
    ComPtr<ID3D12Fence> gate;
    Check(
        stream.device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)),
        "create pose upload test gate");
    const ScopeExit releaseGate([&]() noexcept { static_cast<void>(gate->Signal(1)); });
    Check(stream.queue_->Wait(gate.Get(), 1), "hold the first pose recording");
    static_cast<void>(stream.Submit());

    auto& next = stream.Begin();
    palettes.Reset();
    morphs.Reset();
    const auto used     = UsedUploadBytes(next);
    const auto nextPose = stage(next, *rig);
    if (nextPose.first == first.first || nextPose.second == first.second ||
        UsedUploadBytes(next) - used != rig->Palette().size_bytes() + sizeof(glm::uvec4)) {
        throw std::runtime_error("D3D12 reused a pose upload from another frame slot");
    }
    const auto complete = stream.Submit();
    Check(gate->Signal(1), "release the pose recordings");
    stream.Wait(complete);
    std::cout << "D3D12 kept alternating poses within " << expected << " upload bytes across "
              << kPasses << " passes\n";
}

/**
 * @brief Verify world-light reuse across Views and the lifetime of evicted or canceled entries.
 */
void VerifyWorldLightUploads() {
    using Detail::D3D::FrameSlot;
    using Detail::D3D::Transition;

    /*
     * Build independent snapshots of the same emitter geometry and vary its radiance.
     * Rebuilding an unchanged View produces a different owner with identical bytes.
     */
    Detail::WorldOccluderPartitions       partitions;
    const auto                            plane = Geometry::Plane(1, 1);
    const ScreenSpaceIndirectLightOptions options;
    const auto                            makeLighting = [&](float intensity) {
        MeshStandardMaterial material;
        material.emissive_ = {intensity, 0.5f, 0.25f, 1};
        const Detail::Draw draw{
                                       .geometry_  = plane,
                                       .material_  = Detail::DrawMaterial{material},
                                       .transform_ = Detail::Matrix{1},
                                       .model_     = Detail::Matrix{1},
                                       .range_     = plane->GetDrawRange()};
        return std::make_shared<const Detail::EmissiveLighting>(
            std::span{&draw, 1},
            partitions,
            &options,
            Detail::WorldReflectionLighting{.include_emitters_ = true});
    };
    const auto first  = makeLighting(1);
    const auto second = makeLighting(2);
    const auto repeat = makeLighting(1);
    if (!first->HasDiffuse() || !first->HasReflections() ||
        !Detail::SameWorldLighting(first.get(), repeat.get()) ||
        Detail::SameWorldLighting(first.get(), second.get())) {
        throw std::runtime_error("World-light cache fixture did not produce two emitters");
    }

    Detail::D3D::Stream            stream{{}, false};
    Detail::D3D::WorldLightUploads uploads;
    auto* const                    device = stream.device_.Get();
    const auto                     stage  = [&](FrameSlot& slot, const auto& lighting) {
        return uploads.Stage(device, slot, lighting);
    };
    auto&      slot    = stream.Begin();
    const auto initial = stage(slot, first);
    const auto other   = stage(slot, second);
    const auto zero    = uploads.Stage(device, slot, {});
    const auto bytes   = first->Packed().size_bytes() + second->Packed().size_bytes();

    /*
     * Alternate Views as if each ran both the GI and SSR traces, with a screen-only View
     * interleaved. Neither owner changes nor the zero stream may replace a live entry.
     */
    constexpr unsigned kRounds = 12;
    for (unsigned round = 0; round < kRounds; ++round) {
        if (initial == other || stage(slot, first) != initial || stage(slot, repeat) != initial ||
            stage(slot, second) != other || uploads.Stage(device, slot, {}) != zero ||
            UsedUploadBytes(slot) != bytes + sizeof(glm::vec4)) {
            throw std::runtime_error("D3D12 uploaded matching world-light records more than once");
        }
    }

    /*
     * A fifth distinct snapshot evicts the least recent View. The old GPU allocation
     * still has a read lease in this recording and cannot be overwritten or recycled.
     */
    for (const float intensity : {3.0f, 4.0f, 5.0f}) {
        if (stage(slot, makeLighting(intensity)) == initial) {
            throw std::runtime_error("D3D12 recycled a leased world-light buffer");
        }
    }
    const auto prior    = UsedUploadBytes(slot);
    const auto restored = stage(slot, first);
    if (restored == initial || UsedUploadBytes(slot) - prior != first->Packed().size_bytes() ||
        !std::ranges::any_of(
            slot.references_, [&](const auto& lease) { return lease.Get() == initial; })) {
        throw std::runtime_error("D3D12 world-light LRU lost a lease or retained an evicted entry");
    }

    /*
     * Make the second list read the first list's upload while both are queued behind
     * a fence. Clearing the cache must leave the exact bytes alive in both slots.
     */
    ComPtr<ID3D12Fence> gate;
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)), "create light gate");
    const ScopeExit releaseGate([&]() noexcept { static_cast<void>(gate->Signal(1)); });
    Check(stream.queue_->Wait(gate.Get(), 1), "hold world-light uploads");
    static_cast<void>(stream.Submit());
    auto& next = stream.Begin();
    if (stage(next, repeat) != restored || UsedUploadBytes(next) != 0) {
        throw std::runtime_error("D3D12 restaged an unchanged world buffer between two slots");
    }
    const auto expected = first->Packed();
    const auto readback = Allocate(
        device,
        BufferDescription(expected.size_bytes()),
        D3D12_HEAP_TYPE_READBACK,
        D3D12_RESOURCE_STATE_COPY_DEST);
    auto* const commands = next.list_.Get();
    Transition(
        commands,
        restored,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    commands->CopyBufferRegion(readback.Get(), 0, restored, 0, expected.size_bytes());
    Transition(
        commands,
        restored,
        D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    uploads.Reset();
    const auto complete = stream.Submit();
    Check(gate->Signal(1), "release world-light uploads");
    stream.Wait(complete);

    /*
     * Compare GPU bytes to the source snapshot only after the consumer's fence retires.
     */
    void* mapped{};
    Check(readback->Map(0, nullptr, &mapped), "map world-light records");
    const bool exact = std::memcmp(mapped, expected.data(), expected.size_bytes()) == 0;
    readback->Unmap(0, nullptr);
    if (!exact) {
        throw std::runtime_error("D3D12 world-light eviction changed a queued reader's records");
    }
    std::cout << "D3D12 staged " << bytes << " world-light bytes for " << kRounds
              << " alternating View rounds with GPU-exact records\n";
}

/**
 * @brief Match explicit GPU profiles to the submitted frames and exercise history wraparound.
 */
void VerifyFrameTiming() {
    Scene             scene;
    PerspectiveCamera camera;
    camera.position_.z_ = 4;
    scene.CreateChild<Mesh>(Geometry::Box(), MeshBasicMaterial{Color{0, 1, 0, 1}});
    const SceneView   view{scene, camera};
    for (const bool timing : {false, true}) {
        const auto device =
            Detail::MakeDevice({.backend_ = Backend::D3D12, .enable_gpu_timing_ = timing});
        Detail::Compositor compositor{*device};
        std::vector<float> submitted;
        const auto build = [&]() -> const Detail::Frame& {
            return compositor.Build(view, {37, 29}, 1, {1, 0, 0, 1});
        };

        /*
         * Keep the individual completions while letting the public history wrap.
         * Older timestamps must expire even when the application has never polled it.
         */
        for (int frame = 0; frame < (timing ? 512 : 1) && submitted.size() < 137; ++frame) {
            Detail::OffscreenCompletionProfile profile;
            device->RenderOffscreenAndWait(build(), &profile);
            compositor.Finish(true);
            if (!timing && profile.gpu_render_ms_) {
                throw std::runtime_error("D3D12 recorded GPU time with timing disabled");
            }
            /*
             * The public profile permits a missing time for an invalid query.
             * Only valid intervals belong in the public completion history.
             */
            if (profile.gpu_render_ms_) {
                const auto gpu = *profile.gpu_render_ms_;
                if (!std::isfinite(gpu) || gpu < 0) {
                    throw std::runtime_error("D3D12 completion returned an invalid GPU duration");
                }
                submitted.push_back(static_cast<float>(gpu));
            }
        }
        const auto history = device->TakeGpuFrameTimes();
        if ((timing && submitted.size() < 137) || history.size() != (timing ? 128u : 0u) ||
            !std::equal(history.rbegin(), history.rend(), submitted.rbegin()) ||
            !device->TakeGpuFrameTimes().empty()) {
            throw std::runtime_error(
                "D3D12 GPU history mismatch, valid completions " + std::to_string(submitted.size()) +
                ", retained " + std::to_string(history.size()));
        }

        /*
         * The capture measures through rendering while the history also includes the copy.
         * An unprofiled capture verifies that the optional query preserves the same pixels.
         */
        const auto reference = device->Readback(build());
        compositor.Finish(true);
        static_cast<void>(device->TakeGpuFrameTimes());
        bool captured = false;
        for (unsigned attempt = 0; attempt < 16 && !captured; ++attempt) {
            Detail::ReadbackProfile capture;
            const auto image = device->Readback(build(), &capture);
            compositor.Finish(true);
            const auto sample = device->TakeGpuFrameTimes();
            if (image.pixels_ != reference.pixels_) {
                throw std::runtime_error("D3D12 profiling changed the captured pixels");
            }
            const auto duration = capture.gpu_render_ms_;
            if (sample.size() > (timing ? 1u : 0u) ||
                (duration && (!timing || !std::isfinite(*duration) || *duration < 0 ||
                              (!sample.empty() && static_cast<float>(*duration) > sample.front())))) {
                throw std::runtime_error("D3D12 readback did not isolate its render interval");
            }
            captured = !timing || capture.gpu_render_ms_.has_value();
        }
        if (!captured) {
            throw std::runtime_error("D3D12 capture provided no valid render interval");
        }
    }
}

/**
 * @brief Verify PSO reuse and bounded eviction across lit lobes and coverage modes.
 */
void VerifyPipelineCache() {
    const auto device =
        Detail::MakeDevice({.backend_ = Backend::D3D12, .forward_pipeline_cache_capacity_ = 1});
    Detail::Compositor compositor{*device};
    Scene              scene;
    PerspectiveCamera  camera;
    camera.position_.z_ = 4;
    const auto sun      = scene.CreateChild<DirectionalLight>();
    sun->position_      = {0, 1, 4};
    const auto material = std::make_shared<MeshMaterial>(MeshStandardMaterial{});
    const auto geometry = Geometry::Box();
    material->side_     = MaterialSide::DOUBLE;
    scene.CreateChild<Mesh>(geometry, material);
    const SceneView  view{scene, camera};
    const std::array effects{PostEffect{PostEffect::FXAA}};

    /*
     * A capacity of one deliberately puts pressure on the cache. Output and FXAA must
     * not evict the only forward PSO. All submitted buffers remain leased by their slot.
     */
    const auto draw = [&] {
        const auto& frame = compositor.Build(
            view,
            {51, 35},
            1,
            {0, 0, 0, 1},
            {.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true},
            true,
            effects);
        device->RenderOffscreenAndWait(frame);
        compositor.Finish(true);
    };
    draw();
    auto warm = device->ForwardPipelineBuildCount();
    if (!warm || device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 did not cache the forward PSO");
    }

    /*
     * Give adjacent placements independent materials and edit the live mesh repeatedly.
     * Color, metallic and roughness factors change only the constant buffer.
     */
    for (unsigned i = 0; i < 12; ++i) {
        MeshStandardMaterial next;
        next.side_                       = MaterialSide::DOUBLE;
        next.color_                      = {0.09f + 0.06f * i, 0.3f, 0.7f, 1};
        next.roughness_                  = 0.15f + 0.05f * i;
        next.metalness_                  = 0.04f * i;
        const auto placement             = scene.CreateChild<Mesh>(geometry, next);
        placement->scale_                = {(i % 2 == 0 ? 0.2f : -0.2f), 0.2f, 0.2f};
        placement->position_             = {0.1f * i, 0.9f, 0};
        material->Standard()->roughness_ = next.roughness_;
        material->MarkNeedsUpdate();
        draw();
    }
    if (device->ForwardPipelineBuildCount() != warm) {
        throw std::runtime_error("D3D12 rebuilt a PSO after constant or model winding edits");
    }

    /*
     * The warmed material pipeline must survive first use of the LTC buffer,
     * an edit to the emitter dimensions, and removal of the final rectangle.
     */
    const auto area = scene.CreateChild<RectAreaLight>(Color{1, 0.8f, 0.6f, 1}, 2, 1.5f, 0.5f);
    area->position_ = {0, 1, 3};
    area->LookAt(0, 0, 0);
    draw();
    area->width_ = 0.75f;
    draw();
    scene.Remove(*area);
    draw();
    if (device->ForwardPipelineBuildCount() != warm ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 rectangular lighting changed the forward PSO");
    }

    /*
     * The opaque guides need one MRT variant. Changes to the gather and
     * resolution must share that material shader and fixed-function state.
     */
    scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{});
    draw();
    scene.SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{
        .strength_ = 0.35f, .downsample_ = 4, .horizon_visibility_ = true});
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 1 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 scene AO controls duplicated the opaque guide PSO");
    }

    /*
     * AO and GI use distinct attachment formats. Changing GI resolution
     * or temporal weight must reuse the combined material variant.
     */
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    draw();
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{
        .downsample_ = 4, .history_weight_ = 0.5f});
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 2 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 GI controls duplicated the combined guide PSO");
    }
    /*
     * Temporal and rough-reflection controls change fullscreen work while
     * preserving the same opaque specular response layout and bounded PSO.
     */
    scene.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{});
    draw();
    scene.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{
        .strength_ = 0.5f,
        .downsample_ = 2,
        .history_weight_ = 0.6f,
        .prefilter_rough_reflections_ = true});
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 3 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 SSR controls duplicated the combined guide PSO");
    }
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 4 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 AO and SSR did not select distinct guide layouts");
    }
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 5 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 SSR did not select an independent guide layout");
    }
    scene.SetScreenSpaceReflections(std::nullopt);
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 6 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 screen lighting did not restore the single-target PSO");
    }
    warm = device->ForwardPipelineBuildCount();

    /*
     * A depth comparison changes fixed state, so creating one different native PSO is required.
     * Switching back after eviction rebuilds the original variant.
     */
    const auto setDepth = [&](DepthFunction depth) {
        for (const auto& child : scene.Children()) {
            if (const auto placed = std::dynamic_pointer_cast<Mesh>(child)) {
                placed->GetMaterial().depth_func_ = depth;
                placed->GetMaterial().MarkNeedsUpdate();
            }
        }
    };
    setDepth(DepthFunction::GREATER_EQUAL);
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 1 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 failed to bound its forward pipeline cache");
    }
    setDepth(DepthFunction::LESS_EQUAL);
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 2 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 could not rebuild an evicted forward pipeline");
    }

    /*
     * The active coating changes the shader variant once. Each material may use its own
     * scalar factors and texture bindings while sharing that variant with adjacent draws.
     */
    const auto coatMask = std::make_shared<Texture>(
        Image{
            {1, 1},
            {196, 255, 255, 255}
    },
        TextureColorSpace::LINEAR);
    for (unsigned index = 0; index < scene.Children().size(); ++index) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(scene.Children()[index])) {
            auto& surface                            = mesh->GetMaterial();
            surface.Standard()->clearcoat_           = 0.4f + 0.04f * float(index % 8);
            surface.Standard()->clearcoat_roughness_ = 0.1f + 0.05f * float(index % 6);
            if ((index & 1u) != 0) {
                surface.Standard()->clearcoat_map_ = coatMask;
            }
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 3 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 clearcoat factors or maps created redundant PSOs");
    }
    /*
     * Material identity, strength, and selecting the individual substrate lobes
     * must share the same optional pixel program even under a one-PSO budget.
     */
    for (unsigned index = 0; index < scene.Children().size(); ++index) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(scene.Children()[index])) {
            auto& surface  = mesh->GetMaterial();
            auto& standard = *surface.Standard();
            switch (index % 4) {
            case 0:
                standard.sheen_color_         = {0.5f, 0.25f, 0.16f, 1};
                standard.sheen_roughness_     = 0.15f + 0.03f * float(index);
                standard.sheen_roughness_map_ = coatMask;
                break;
            case 1:
                standard.iridescence_     = 0.3f + 0.04f * float(index);
                standard.iridescence_ior_ = 1.35f;
                break;
            case 2:
                standard.anisotropy_          = 0.6f;
                standard.anisotropy_rotation_ = 0.14f * float(index);
                standard.anisotropy_map_      = coatMask;
                break;
            default:
                standard.diffuse_roughness_     = 0.3f + 0.04f * float(index);
                standard.diffuse_roughness_map_ = coatMask;
                break;
            }
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 4 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 substrate lobes did not share one bounded PSO");
    }
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 4) {
        throw std::runtime_error("D3D12 rebuilt the warmed substrate PSO on an unchanged frame");
    }

    /*
     * Hash interpolation and the native sample mask are separate pipeline
     * choices. Opacity edits must reuse the active shader and fixed state.
     */
    for (const auto& child : scene.Children()) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(child)) {
            auto& surface       = mesh->GetMaterial();
            surface.alpha_hash_ = true;
            surface.opacity_    = 0.55f;
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    material->opacity_ = 0.8f;
    material->MarkNeedsUpdate();
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 5 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 opacity edits rebuilt a hashed PSO");
    }

    scene.SetMsaaSamples(4);
    draw();
    for (const auto& child : scene.Children()) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(child)) {
            auto& surface              = mesh->GetMaterial();
            surface.alpha_to_coverage_ = true;
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 7 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 did not reuse the native multisample coverage PSO");
    }

    /*
     * A mixed constant layout needs one blend variant. Per-material and per-frame changes
     * to the RGB and alpha constants all keep that fixed pipeline, including on MSAA targets.
     */
    for (unsigned i = 0; i < scene.Children().size(); ++i) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(scene.Children()[i])) {
            auto& surface                          = mesh->GetMaterial();
            surface.blending_                      = MaterialBlendMode::CUSTOM;
            surface.force_single_pass_             = true;
            surface.custom_blend_.source_rgb_      = MaterialBlendFactor::CONSTANT_COLOR;
            surface.custom_blend_.destination_rgb_ = MaterialBlendFactor::ONE_MINUS_CONSTANT_ALPHA;
            surface.custom_blend_.constant_        = {0.05f * i, 0.25f, 0.5f, 0.75f};
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    material->custom_blend_.constant_ = {0.75f, 0.5f, 0.25f, 0.125f};
    material->MarkNeedsUpdate();
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 8 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 blend constants rebuilt or duplicated the native PSO");
    }

    /*
     * Displaced lit draws need one vertex variant. Two different height images and
     * subsequent intensity changes must still use that same bounded pipeline.
     */
    const auto height = std::make_shared<Texture>(Image{{1, 1}, {128, 0, 0, 255}});
    const auto mask   = std::make_shared<Texture>(Image{{1, 1}, {0, 255, 0, 255}});
    for (const auto& child : scene.Children()) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(child)) {
            auto& surface = mesh->GetMaterial();
            auto& standard = *surface.Standard();
            standard.alpha_map_ = mask;
            standard.displacement_map_ = height;
            standard.displacement_scale_ = 0.1f;
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    auto& standard = *material->Standard();
    standard.displacement_map_ = std::make_shared<Texture>(Image{{1, 1}, {255, 0, 0, 255}});
    standard.displacement_scale_ = 0.3f;
    material->MarkNeedsUpdate();
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 9 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 height and coverage edits rebuilt the layered PSO");
    }

    /*
     * Independent normal materials share the hashed pipeline. Publishing their opacity and
     * tint edits must leave the single cached PSO warm.
     */
    scene.SetMsaaSamples(1);
    MeshNormalMaterial normal;
    normal.side_       = MaterialSide::DOUBLE;
    normal.alpha_hash_ = true;
    normal.opacity_    = 0.6f;
    for (const auto& child : scene.Children()) {
        if (const auto mesh = std::dynamic_pointer_cast<Mesh>(child)) {
            mesh->GetMaterial() = normal;
        }
    }
    draw();
    const auto normalWarm = device->ForwardPipelineBuildCount();
    material->opacity_    = 0.4f;
    material->color_.a_   = 0.8f;
    material->MarkNeedsUpdate();
    draw();
    if (normalWarm != warm + 10 || device->ForwardPipelineBuildCount() != normalWarm ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 normal coverage edits rebuilt the hashed PSO");
    }
    std::cout
        << "D3D12 PSO reuse passed for rectangles, AO, GI, SSR, lit lobes, height, coverage and blending\n";
}

/**
 * @brief Check PSO reuse across the two view-space models and independent Toon ramp changes.
 */
void VerifyStylizedPipelineCache() {
    const auto device =
        Detail::MakeDevice({.backend_ = Backend::D3D12, .forward_pipeline_cache_capacity_ = 2});
    Detail::Compositor compositor;
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 8};
    camera.position_.z_ = 2;
    const auto mesh     = scene.CreateChild<Mesh>(Geometry::Plane(), MeshMatcapMaterial{});
    const auto light    = scene.CreateChild<DirectionalLight>();
    light->position_.z_ = 3;
    const SceneView view{scene, camera};

    /*
     * Rebuild the published frame after binding edits while keeping the view, geometry,
     * sample count and color target constant.
     */
    const auto draw = [&] {
        mesh->material_.MarkNeedsUpdate();
        const auto& frame = compositor.Build(view, {32, 32}, 1, {0, 0, 0, 1}, {}, true, {});
        device->RenderOffscreenAndWait(frame);
        compositor.Finish(true);
    };
    const auto image = std::make_shared<Texture>(Image{
        {1, 1},
        {185, 71, 136, 0}
    });
    draw();
    mesh->material_.Matcap()->matcap_ = image;
    draw();

    /*
     * Match the Matcap cull state. Only the uniform data changes when the same
     * forward program selects Inspect or disables its studio highlights.
     */
    Inspect solid;
    solid.double_sided_ = false;
    mesh->material_     = solid;
    draw();
    mesh->material_.Inspect()->specular_highlights_ = false;
    draw();
    mesh->material_ = MeshToonMaterial{};
    draw();
    mesh->material_.Toon()->gradient_map_ = image;
    draw();
    mesh->material_ = MeshMatcapMaterial{};
    draw();
    if (device->ForwardPipelineBuildCount() != 2 || device->ForwardPipelineCacheSize() != 2) {
        throw std::runtime_error("D3D12 rebuilt a view-space or Toon PSO after a material edit");
    }
    std::cout << "D3D12 Matcap, Inspect and Toon changes reused two PSOs\n";
}

/**
 * @brief Detect lost RGB channels when six HDR tiles reuse the same capture attachment.
 * @details Run with --headless. A neutral enclosure must stay neutral after convolution.
 * A second, tinted capture also catches a stale atlas that would pass the neutral check.
 */
void VerifyCapturedSkyChannels() {
    Isolated renderer{{.backend_ = Backend::D3D12}};
    renderer.SetOutputTransform({});
    const auto target = std::make_shared<CubeRenderTarget>(256, true);
    CubeCamera probe{0.1f, 100, target};
    Scene      room;
    Scene      sky;
    const auto box = room.CreateChild<Mesh>(Geometry::Box(4, 4, 4));
    sky.background_environment_ = target->GetEnvironment();
    PerspectiveCamera camera{70, 0.1f, 20};
    camera.position_ = {};
    camera.LookAt(1, 0.3f, 1);
    const SceneView view{sky, camera};

    /*
     * Primary and convolved levels consume different areas of the atlas. The
     * constant input must survive both filters, including across a cube seam.
     */
    constexpr std::array colors{Color{0.5f, 0.5f, 0.5f, 1}, Color{0.25f, 0.5f, 0.75f, 1}};
    for (const auto& color : colors) {
        MeshBasicMaterial walls{color};
        walls.side_ = MaterialSide::BACK;
        box->SetMaterial(walls);
        probe.Update(renderer, room);
        const std::array expected{color.r_, color.g_, color.b_};
        for (const float blur : {0.0f, 1.0f}) {
            sky.background_blurriness_ = blur;
            const auto image = renderer.RenderToImage(view, {48, 32});
            for (std::size_t pixel = 0; pixel < image.pixels_.size(); pixel += 4) {
                for (std::size_t channel = 0; channel < expected.size(); ++channel) {
                    /*
                     * Allow rounding through half-float filtering and the final byte store.
                     * Missing or stale channels differ by at least a quarter of full scale.
                     */
                    const auto actual = image.pixels_[pixel + channel];
                    if (std::abs(actual - expected[channel] * 255.0f) > 2.0f) {
                        throw std::runtime_error(
                            "D3D12 captured sky channel " + std::to_string(channel) +
                            " is " + std::to_string(actual) + " at blur " + std::to_string(blur));
                    }
                }
            }
        }
    }
    std::cout << "D3D12 HDR sky retained RGB across capture, convolution and refresh\n";
}

/**
 * @brief Verify PSO reuse while editing an explicit cube on individual and instanced meshes.
 */
void VerifyMaterialCubeCache() {
    const auto device =
        Detail::MakeDevice({.backend_ = Backend::D3D12, .forward_pipeline_cache_capacity_ = 2});
    Detail::Compositor compositor;
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 8};
    camera.position_.z_ = 2;
    const SceneView      view{scene, camera};
    std::array<Image, 6> faces;
    for (auto& face : faces) {
        face = Image{
            {1, 1},
            {135, 150, 162, 255}
        };
    }
    const auto linear = CubeTexture::FromFaces(faces, TextureColorSpace::LINEAR);
    const auto nearest =
        CubeTexture::FromFaces(faces, TextureColorSpace::SRGB, TextureSampling::Filter::NEAREST);
    MeshPhongMaterial phong;
    phong.env_map_         = linear;
    const auto        mesh = scene.CreateChild<Mesh>(Geometry::Plane(0.5f, 0.5f), phong);
    MeshBasicMaterial basic;
    basic.unlit_.environment_.env_map_ = linear;
    const auto group = scene.CreateChild<InstancedMesh>(Geometry::Plane(0.35f, 0.35f), basic, 2);
    for (std::size_t index = 0; index < group->Count(); ++index) {
        auto model = group->GetMatrixAt(index);
        model[12]  = index == 0 ? -0.5f : 0.5f;
        group->SetMatrixAt(index, model);
    }
    group->visible_ = false;
    const auto draw = [&] {
        const auto& frame = compositor.Build(view, {48, 40}, 1, {0, 0, 0, 1}, {}, true, {});
        device->RenderOffscreenAndWait(frame);
        compositor.Finish(true);
    };

    /*
     * Cube identity, blend mode, rotation and strength are shader data. Changing
     * those values must retain both the classic and the instanced Basic variant.
     */
    draw();
    mesh->material_.Phong()->env_map_      = nearest;
    mesh->material_.Phong()->reflectivity_ = 0;
    mesh->material_.MarkNeedsUpdate();
    draw();
    group->visible_ = true;
    draw();
    auto& settings                = group->material_.unlit_.environment_;
    settings.env_map_             = nearest;
    settings.env_map_mode_        = MeshEnvironmentParameters::Mapping::REFRACTION;
    settings.env_map_rotation_.y_ = 0.4f;
    settings.combine_             = MeshEnvironmentParameters::Combine::ADD;
    group->material_.MarkNeedsUpdate();
    draw();
    if (device->ForwardPipelineBuildCount() != 2 || device->ForwardPipelineCacheSize() != 2) {
        throw std::runtime_error("D3D12 material cube edits rebuilt a forward PSO");
    }
    std::cout << "D3D12 material cube controls and sampler changes reused two PSOs\n";
}

/**
 * @brief Check repeatable PSO reuse while editing native bias across frames.
 */
void VerifyDepthBiasCache() {
    const auto device =
        Detail::MakeDevice({.backend_ = Backend::D3D12, .forward_pipeline_cache_capacity_ = 3});
    Detail::Compositor compositor;
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 8};
    camera.position_.z_  = 2;
    const auto      mesh = scene.CreateChild<Mesh>(Geometry::Plane(), MeshBasicMaterial{});
    const SceneView view{scene, camera};
    mesh->material_.polygon_offset_ = true;

    /*
     * Modern drivers can retain one dynamic PSO throughout. A driver using static
     * units and slope may need the three fixed variants, and repeats must hit its LRU.
     */
    const auto draw = [&](float units, float factor) {
        mesh->material_.polygon_offset_units_ = units;
        mesh->material_.polygon_offset_factor_ = factor;
        mesh->material_.MarkNeedsUpdate();
        const auto& frame = compositor.Build(view, {48, 32}, 1, {0, 0, 0, 1}, {}, true, {});
        device->RenderOffscreenAndWait(frame);
        compositor.Finish(true);
    };
    draw(0, 0);
    draw(-4, 0.5f);
    draw(4, -0.5f);
    const auto warmed = device->ForwardPipelineBuildCount();
    draw(-4, 0.5f);
    draw(0, -0.0f);
    if ((warmed != 1 && warmed != 3) || device->ForwardPipelineBuildCount() != warmed ||
        device->ForwardPipelineCacheSize() != warmed) {
        throw std::runtime_error("D3D12 depth bias rebuilt or duplicated a warmed PSO");
    }
    std::cout << "D3D12 repeated depth bias variants reused " << warmed << " PSOs\n";
}

/**
 * @brief Open a direct queue used by a host fixture and its renderer.
 * @return The owning device and queue for interleaved host and renderer submissions.
 */
[[nodiscard]] auto OpenHostQueue() {
    ComPtr<ID3D12Device>       device;
    ComPtr<ID3D12CommandQueue> queue;
    Check(
        D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)),
        "open host device");
    const D3D12_COMMAND_QUEUE_DESC direct{};
    Check(device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue)), "open host queue");
    return std::pair{std::move(device), std::move(queue)};
}

/**
 * @brief Verify that material coverage adds a pixel stage without recompiling vertex stages.
 */
void VerifyCoverageShaderCache() {
    auto [device, queue] = OpenHostQueue();
    using namespace Detail::D3D;
    Pipelines pipelines{device.Get(), 8};
    PipelineKey key{.program_ = Program::LIT_MAPPED, .samples_ = 4};

    /*
     * The two PSOs use different coverage modes. Only their pixel bytecode differs.
     */
    const auto* uniform = pipelines.Get(key);
    key.alpha_coverage_ = true;
    const auto* covered = pipelines.Get(key);
    const auto   ordinaryStages = pipelines.CachedShaderCount();
    const bool   distinctPsos   = uniform != covered && pipelines.MeshCount() == 2;

    /*
     * Skin and Morph need another vertex stage. Both deformed PSOs can still reuse
     * the existing pixel stages and share the same deformation bytecode.
     */
    key.deformed_ = true;
    static_cast<void>(pipelines.Get(key));
    key.alpha_coverage_ = false;
    static_cast<void>(pipelines.Get(key));
    const auto deformedStages = pipelines.CachedShaderCount();
    if (!distinctPsos || pipelines.MeshCount() != 4 || ordinaryStages != 3 || deformedStages != 4) {
        throw std::runtime_error(
            "D3D12 expected three rigid and four total shader stages, got " +
            std::to_string(ordinaryStages) + " and " + std::to_string(deformedStages));
    }
    std::cout << "D3D12 cached four shader stages for four rigid and deformed coverage PSOs\n";
}

/**
 * @brief Exercise both directions of half-byte rounding and linear filtering of sRGB alpha.
 */
void VerifyMipRounding() {
    const TextureSampling sampling{.mipmap_ = TextureSampling::Mipmap::LINEAR};
    /*
     * The two texels straddle even and odd ties. A one-row level repeats the
     * same row twice and must produce exactly the same average as a 2x2 block.
     */
    const Image row{{2, 1}, {126, 127, 254, 128, 127, 128, 255, 129}};
    const auto linear = Detail::D3D::GenerateMipChain(
        Texture{row, TextureColorSpace::LINEAR, sampling});
    if (linear.size() != 1 || linear[0].pixels_ != std::vector<std::uint8_t>{126, 128, 254, 128}) {
        throw std::runtime_error("D3D12 linear mip introduced a half-byte bias");
    }
    /*
     * A half-intensity linear signal encodes to 188 in sRGB. Alpha remains
     * linear, even when color must pass through a transfer function.
     */
    const Image tile{{2, 2}, {0, 0, 0, 128, 255, 255, 255, 129,
                              255, 255, 255, 129, 0, 0, 0, 128}};
    const auto color = Detail::D3D::GenerateMipChain(
        Texture{tile, TextureColorSpace::SRGB, sampling});
    if (color.size() != 1 || color[0].pixels_ != std::vector<std::uint8_t>{188, 188, 188, 128}) {
        throw std::runtime_error("D3D12 sRGB mip changed the linear alpha channel");
    }
    // Cover every byte pair, including sRGB quantization boundaries. Offset the
    // second row's channels so carries or swapped lanes are observable.
    Image pairs{{512, 512}, std::vector<std::uint8_t>(512 * 512 * 4)};
    const auto decode = [](unsigned value) {
        const auto x = float(value) / 255.0f;
        return x < 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
    };
    for (int y = 0; y < 512; ++y) {
        for (int x = 0; x < 512; ++x) {
            for (int channel = 0; channel < 4; ++channel) {
                const int value = (x & 1) ? y / 2 : x / 2;
                pairs.pixels_[(y * 512 + x) * 4 + channel] =
                    std::uint8_t(value + 37 * channel + (y & 1) * channel);
            }
        }
    }
    for (const auto space : {TextureColorSpace::LINEAR, TextureColorSpace::SRGB}) {
        const auto levels = Detail::D3D::GenerateMipChain(Texture{pairs, space, sampling});
        const Image* previous = &pairs;
        for (const auto& level : levels) {
            const auto stride = previous->size_.width_ * 4;
            for (int y = 0; y < level.size_.height_; ++y) {
                for (int x = 0; x < level.size_.width_; ++x) {
                    for (int i = 0; i < 4; ++i) {
                        const auto* p = previous->pixels_.data() + 2 * y * stride + 8 * x + i;
                        unsigned expected{};
                        if (space == TextureColorSpace::SRGB && i < 3) {
                            const auto a = std::lerp(decode(p[0]), decode(p[4]), 0.5f);
                            const auto b = std::lerp(decode(p[stride]), decode(p[stride + 4]), 0.5f);
                            const auto t = std::lerp(a, b, 0.5f);
                            const auto v = t < 0.0031308f ? 12.92f * t
                                : 1.055f * std::pow(t, 1.0f / 2.4f) - 0.055f;
                            expected = unsigned(v * 255.0f + 0.5f);
                        } else {
                            const auto sum = p[0] + p[4] + p[stride] + p[stride + 4];
                            expected = unsigned(std::nearbyint(sum * 0.25));
                        }
                        if (level.pixels_[(y * level.size_.width_ + x) * 4 + i] != expected) {
                            throw std::runtime_error("D3D12 mip byte differs from scalar filtering");
                        }
                    }
                }
            }
            previous = &level;
        }
    }
    std::cout << "D3D12 mip rounding and sRGB alpha passed\n";
}

/**
 * @brief Verify mirrored sample placement and restore the native grid when the View is repainted.
 */
void VerifyMirroredSamples() {
    auto [device, queue] = OpenHostQueue();
    D3D12_FEATURE_DATA_D3D12_OPTIONS2 options{};
    const bool programmable = SUCCEEDED(device->CheckFeatureSupport(
        D3D12_FEATURE_D3D12_OPTIONS2, &options, sizeof(options))) &&
        options.ProgrammableSamplePositionsTier >= D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_1;
    constexpr PixelSize kSize{32, 24};
    Isolated renderer{{.backend_ = Backend::D3D12, .host_ = HostGraphics::D3D12(queue.Get())}};
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({});

    /*
     * This rotated rectangle crosses four probe pixels between the standard and mirrored
     * sample locations. A ViewGroup follows the mesh pass with single-sample composition.
     */
    Scene scene;
    scene.SetMsaaSamples(4);
    OrthographicCamera camera{-1, 1, 0.75f, -0.75f, 0.1f, 10};
    camera.position_.z_ = 3;
    const auto plane    = scene.CreateChild<Mesh>(Geometry::Plane(1.1f, 0.9f));
    plane->rotation_.z_ = 0.37f;
    plane->position_.x_ = 0.04f;
    /*
     * A sprite outside the probe rectangle must leave its neighbor on the
     * same sample grid. Its asymmetric position also detects a double Y flip.
     */
    const auto sprite = scene.CreateChild<Sprite>();
    sprite->position_.Set(-0.8125f, 0.5625f, 0);
    sprite->scale_.Set(0.25f, 0.25f, 1);
    sprite->material_.color_ = {0, 0, 1, 1};
    ViewGroup root;
    root.Add(SceneView{scene, camera});
    const auto native = renderer.RenderToImage(root, kSize);
    scene.mirrored_msaa_ = true;
    const auto mirrored = renderer.RenderToImage(root, kSize);
    constexpr auto kTopBlue    = (3 * kSize.width_ + 3) * 4 + 2;
    constexpr auto kBottomBlue = (20 * kSize.width_ + 3) * 4 + 2;
    if (mirrored.pixels_[kTopBlue] != 255 || mirrored.pixels_[kBottomBlue] != 0) {
        throw std::runtime_error("D3D12 sprite orientation changed during MSAA resolve");
    }

    /*
     * The ordinary mesh path supports both programmable sample offsets and
     * a reflected raster on fixed grids. Each must cover exactly two samples.
     */
    constexpr std::array<unsigned, 4> kProbes{
        6 * kSize.width_ + 10, 13 * kSize.width_ + 26,
        17 * kSize.width_ + 9, 7 * kSize.width_ + 24};
    for (const auto pixel : kProbes) {
        const int red = mirrored.pixels_[pixel * 4];
        if (red < 127 || red > 128 || mirrored.pixels_[pixel * 4 + 3] != 255) {
            throw std::runtime_error("D3D12 mirrored MSAA used unexpected sample locations");
        }
    }

    scene.mirrored_msaa_ = false;
    if (renderer.RenderToImage(root, kSize).pixels_ != native.pixels_) {
        throw std::runtime_error("D3D12 mirrored MSAA changed the next native-grid frame");
    }
    std::cout << "D3D12 MSAA grid and single-sample composition passed"
              << (programmable ? " (programmable)\n" : " (reflected raster)\n");

    /*
     * A plane at depth three is halfway through this fog range. Its linear
     * highlights must survive conversion until the visibility mix is complete.
     * Clamping first would collapse both red and green to byte value 128.
     */
    Scene mist;
    mist.SetMsaaSamples(4);
    mist.mirrored_msaa_ = true;
    mist.fog_           = Fog{.color_ = {0, 0, 0, 1}, .near_ = 2, .far_ = 4};
    MeshStandardMaterial surface;
    surface.color_    = {0, 0, 0, 1};
    surface.emissive_ = {2, 1, 0, 1};
    mist.CreateChild<Mesh>(Geometry::Plane(), surface);
    renderer.SetOutputTransform(OutputTransform::DisplaySrgb());
    const auto     fogged  = renderer.RenderToImage(mist, camera, kSize);
    constexpr auto kCenter = (kSize.height_ / 2 * kSize.width_ + kSize.width_ / 2) * 4;
    const int      red     = fogged.pixels_[kCenter];
    const int      green   = fogged.pixels_[kCenter + 1];
    if (std::abs(red - 173) > 1 || std::abs(green - 128) > 1 || fogged.pixels_[kCenter + 2] > 1) {
        throw std::runtime_error("D3D12 fog lost highlight range, red=" + std::to_string(red) +
                                 ", green=" + std::to_string(green));
    }
    std::cout << "D3D12 fog retained display highlights before sample storage\n";
}

/**
 * @brief Allocate a host color texture that remains usable for copy after rendering.
 * @param device Device shared by the app and renderer.
 * @param size Requested physical texture extent.
 * @param renderable Allow the compositor to render directly into the image.
 * @param format Typed or typeless RGBA8 or BGRA8 storage for the native image.
 * @return Owned GPU resource in the copy-source state.
 */
[[nodiscard]] auto MakeHostImage(
    ID3D12Device* device,
    PixelSize     size,
    bool          renderable = false,
    DXGI_FORMAT   format     = DXGI_FORMAT_R8G8B8A8_UNORM) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Format           = format;
    desc.Width            = size.width_;
    desc.Height           = size.height_;
    desc.SampleDesc.Count = desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Flags = renderable ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE;
    return Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_SOURCE);
}

/**
 * @brief Wait for test commands to copy the shared texture into tightly packed RGBA8 rows.
 * @param device Borrowed device used to allocate native readback resources.
 * @param queue Host's direct queue that already contains the renderer's writes.
 * @param image Texture handed back in the copy-source state.
 * @return Owned CPU pixels in top-down row order.
 */
[[nodiscard]] Image
ReadHostImage(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* image) {
    const auto                         desc = image->GetDesc();
    UINT64                             bytes{};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    const auto buffer = Allocate(
        device, BufferDescription(bytes), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    ComPtr<ID3D12CommandAllocator>    allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    Check(
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
        "allocate host commands");
    Check(
        device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&commands)),
        "open host commands");
    D3D12_TEXTURE_COPY_LOCATION source{}, destination{};
    source.pResource            = image;
    destination.pResource       = buffer.Get();
    destination.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.PlacedFootprint = footprint;
    commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    Check(commands->Close(), "close host commands");
    ID3D12CommandList* lists[]{commands.Get()};
    queue->ExecuteCommandLists(1, lists);
    ComPtr<ID3D12Fence> fence;
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "create host fence");
    Check(queue->Signal(fence.Get(), 1), "signal test readback");
    Check(fence->SetEventOnCompletion(1, nullptr), "complete test readback");

    /*
     * A native footprint can pad rows. Remove the padding before checking the image.
     */
    const auto rowBytes = std::size_t(desc.Width) * 4;
    Image      result{
             {static_cast<int>(desc.Width), static_cast<int>(desc.Height)},
        std::vector<std::uint8_t>(desc.Height * rowBytes)
    };
    void* mapped{};
    Check(buffer->Map(0, nullptr, &mapped), "map host readback");
    for (UINT y = 0; y < desc.Height; ++y) {
        std::memcpy(
            result.pixels_.data() + rowBytes * y,
            static_cast<const std::uint8_t*>(mapped) + footprint.Footprint.RowPitch * y,
            rowBytes);
    }
    buffer->Unmap(0, nullptr);

    /*
     * Normalize native byte order to Image's RGBA contract before comparing colors.
     */
    const bool bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                      desc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS ||
                      desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if (bgra) {
        for (std::size_t pixel = 0; pixel < result.pixels_.size(); pixel += 4) {
            std::swap(result.pixels_[pixel], result.pixels_[pixel + 2]);
        }
    }
    return result;
}

/**
 * @brief Verify host commands can consume GPU-only output even in a non-COMMON state.
 * @param scene Shared fixture with a red center and opaque coverage.
 * @param camera Camera viewing the fixture.
 */
void VerifyHost(Scene& scene, const PerspectiveCamera& camera) {
    auto [device, queue] = OpenHostQueue();

    /*
     * The host owns the texture and starts it in the exact state it intends to use next.
     * RenderToTexture hands it back in that same state on this queue.
     */
    constexpr PixelSize kSize{53, 37};
    const auto          image      = MakeHostImage(device.Get(), kSize);
    const auto          renderable = MakeHostImage(device.Get(), kSize, true);
    const auto          bgra = MakeHostImage(device.Get(), kSize, true, DXGI_FORMAT_B8G8R8A8_UNORM);
    Isolated            renderer{
                   {.backend_                         = Backend::D3D12,
                    .forward_pipeline_cache_capacity_ = 1,
                    .host_                            = HostGraphics::D3D12(queue.Get())}
    };
    /*
     * Two program identities exceed the cache budget in one frame. Both native PSOs
     * must survive eviction until the host queue consumes the intermediate images.
     * The two RGB rotations change the red fixture to green.
     */
    const ShaderSources rotate{.d3d12_ = R"hlsl(
Texture2D image : register(t0);
SamplerState linearClamp : register(s0);
struct Raster { float4 position : SV_Position; float2 uv : TEXCOORD0; };
float4 NxrShaderFragment(Raster input) : SV_Target {
    const float4 color = image.Sample(linearClamp, input.uv);
    return float4(color.gbr, color.a);
}
)hlsl"};
    const auto          first  = std::make_shared<const FullscreenShader>(rotate);
    const auto          second = std::make_shared<const FullscreenShader>(rotate);
    renderer.SetPostEffects(
        {PostEffect::Shader({.program_ = first}), PostEffect::Shader({.program_ = second})});
    renderer.RenderToTexture(
        scene, camera, HostTexture::D3D12(image.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    renderer.RenderToTexture(
        scene, camera,
        HostTexture::D3D12(renderable.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));

    /*
     * This fixture deliberately copies the result once to assert its pixels. The production
     * render path returns the native resource directly and shares the application's queue.
     */
    const auto  rendered = ReadHostImage(device.Get(), queue.Get(), image.Get());
    const auto* pixel =
        rendered.pixels_.data() + 4 * (kSize.width_ * (kSize.height_ / 2) + kSize.width_ / 2);
    const bool green = pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0 && pixel[3] == 255;
    if (!green || rendered.pixels_ != renderer.RenderToImage(scene, camera, kSize).pixels_) {
        throw std::runtime_error("Host queue did not consume both authored post pipelines");
    }
    if (ReadHostImage(device.Get(), queue.Get(), renderable.Get()).pixels_ != rendered.pixels_) {
        throw std::runtime_error("Direct D3D12 host output differed from the copy path");
    }
    renderer.RenderToTexture(
        scene, camera, HostTexture::D3D12(bgra.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    if (ReadHostImage(device.Get(), queue.Get(), bgra.Get()).pixels_ != rendered.pixels_) {
        throw std::runtime_error("The authored terminal pass did not bind the native BGRA pipeline");
    }

    /*
     * Both presets must retain the published SceneView image even when writing to
     * a writable host texture. Switching modes must keep the same host queue and allocations.
     */
    renderer.SetPostEffects({});
    const auto previous = scene.GetRenderQuality();
    const ScopeExit restore([&]() noexcept { scene.SetRenderQuality(previous); });
    const SceneView retained{scene, camera};
    for (const auto quality : {RenderQuality::NORMAL, RenderQuality::HIGH}) {
        scene.SetRenderQuality(quality);
        renderer.RenderToTexture(
            retained, HostTexture::D3D12(renderable.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
        const auto captured = ReadHostImage(device.Get(), queue.Get(), renderable.Get());
        renderer.RenderToTexture(
            retained, HostTexture::D3D12(bgra.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
        if (captured.pixels_ != renderer.ComposeToImage(retained, kSize).pixels_ ||
            ReadHostImage(device.Get(), queue.Get(), bgra.Get()).pixels_ != captured.pixels_) {
            throw std::runtime_error("D3D12 host output did not preserve the retained SceneView");
        }
    }
    std::cout << "D3D12 host output preserved both presets, channel layouts and resource state\n";
}

/**
 * @brief Preserve fixed-function normalized source clamping when a shader emulates a blend factor.
 */
void VerifyBlendSourceRange() {
    using enum MaterialBlendFactor;
    constexpr MaterialCustomBlend kBlend{
        .source_rgb_      = CONSTANT_COLOR,
        .destination_rgb_ = ONE_MINUS_CONSTANT_ALPHA,
        .constant_        = {0.25f, 0.5f, 0.75f, 0.625f}
    };
    const auto rgba = Detail::D3D::ResolveCustomBlend(kBlend, DXGI_FORMAT_R8G8B8A8_UNORM);
    const auto bgra = Detail::D3D::ResolveCustomBlend(kBlend, DXGI_FORMAT_B8G8R8A8_UNORM);
    const auto hdr  = Detail::D3D::ResolveCustomBlend(kBlend, DXGI_FORMAT_R16G16B16A16_FLOAT);

    /*
     * Byte output applies normalized source clamping before the color factor.
     * An HDR attachment must preserve the full source radiance.
     */
    if (rgba.source_scale_ != std::array{0.25f, 0.5f, 0.75f, 1.0f} ||
        bgra.source_scale_ != rgba.source_scale_ ||
        hdr.source_scale_ != std::array{0.25f, 0.5f, 0.75f, 0.0f}) {
        throw std::runtime_error("D3D12 custom RGB blending used the wrong target source range");
    }
}

/**
 * @brief Verify premultiplied overlap and clear pixels in the host's native texture.
 */
void VerifyTransparentHostComposition() {
    /*
     * The two rectangles leave single-layer, overlapping and untouched output pixels.
     * Linear output gives exact expected premultiplied colors for each region.
     */
    constexpr PixelSize kSize{40, 32};
    auto [device, queue]  = OpenHostQueue();
    const auto copyOutput = MakeHostImage(device.Get(), kSize);
    const auto drawOutput = MakeHostImage(device.Get(), kSize, true);
    Isolated   renderer{
          {.backend_                = Backend::D3D12,
           .transparent_background_ = true,
           .host_                   = HostGraphics::D3D12(queue.Get())}
    };
    renderer.SetOutputTransform({});
    Scene red, blue;
    red.background_  = Color{1, 0, 0, 1};
    blue.background_ = Color{0, 0, 1, 1};
    const PerspectiveCamera camera;
    ViewGroup               root;
    auto&                   rear  = root.Add(SceneView{red, camera});
    auto&                   front = root.Add(SceneView{blue, camera});
    rear.SetBounds({2, 4, 20, 20});
    front.SetBounds({12, 4, 20, 20});
    rear.SetFilters({ViewFilter::Opacity(0.5f)});
    front.SetFilters({ViewFilter::Opacity(0.5f)});

    /*
     * The producer hands back both textures in the original copy-source state.
     * Readback commands follow both submissions on the same native queue.
     */
    renderer.RenderToTexture(
        root, HostTexture::D3D12(copyOutput.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    renderer.RenderToTexture(
        root, HostTexture::D3D12(drawOutput.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    const auto captured = ReadHostImage(device.Get(), queue.Get(), drawOutput.Get());
    if (captured.pixels_ != ReadHostImage(device.Get(), queue.Get(), copyOutput.Get()).pixels_) {
        throw std::runtime_error("D3D12 hosted transparent output differed between copy and draw");
    }
    /*
     * Preserve already encoded bytes when a host texture has an sRGB storage
     * tag. The two remaining cases cover the linear RTV and copy-only paths.
     */
    constexpr std::array kBgraFormats{
        DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB};
    for (const auto format : kBgraFormats) {
        for (const bool renderable : {false, true}) {
            const auto output = MakeHostImage(device.Get(), kSize, renderable, format);
            renderer.RenderToTexture(
                root, HostTexture::D3D12(output.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
            if (ReadHostImage(device.Get(), queue.Get(), output.Get()).pixels_ !=
                captured.pixels_) {
                throw std::runtime_error("D3D12 BGRA output changed premultiplied color bytes");
            }
        }
    }

    /*
     * Allow one UNORM rounding step at half coverage, while the untouched clear stays exact.
     */
    const auto pixelMatches = [&](int x, const std::array<int, 4>& rgba, int tolerance = 1) {
        const auto offset = 4 * (10 * kSize.width_ + x);
        for (std::size_t channel = 0; channel < rgba.size(); ++channel) {
            if (std::abs(static_cast<int>(captured.pixels_[offset + channel]) - rgba[channel]) >
                tolerance) {
                return false;
            }
        }
        return true;
    };
    if (!pixelMatches(0, {0, 0, 0, 0}, 0) || !pixelMatches(6, {128, 0, 0, 128}) ||
        !pixelMatches(16, {64, 0, 128, 191}) || !pixelMatches(29, {0, 0, 128, 128})) {
        throw std::runtime_error("D3D12 host composition lost premultiplied color or alpha");
    }
    std::cout
        << "D3D12 RGBA and BGRA output matched, including transparent overlap and clear pixels\n";
}

/**
 * @brief Compare the standalone MSAA resolve into two external images with a copy-only output.
 */
void VerifyDirectSceneOutput() {
    auto [device, queue] = OpenHostQueue();

    /*
     * The private scene resolves its display bytes at a nonzero graph index. Use a
     * rotated colored surface so coverage, sRGB conversion and depth all affect the result.
     */
    constexpr PixelSize       kSize{64, 48};
    constexpr OutputTransform kOutput{.srgb_ = true, .srgb_before_resolve_ = true};
    constexpr Color           kClear{0.05f, 0.08f, 0.11f, 1};
    Scene                     scene;
    OrthographicCamera        camera{-1, 1, 0.75f, -0.75f, 0.1f, 10};
    camera.position_.z_ = 3;
    scene.SetMsaaSamples(4);
    const auto plane = scene.CreateChild<Mesh>(
        Geometry::Plane(1.3f, 0.7f),
        MeshBasicMaterial{
            {0.25f, 0.5f, 0.75f, 1}
    });
    plane->rotation_.z_ = 0.22f;
    Detail::Compositor planner;
    const SceneView    view{scene, camera};
    const auto&        frame =
        planner.Build(view, kSize, 1, kClear, kOutput, true, {}, false, false, true);
    if (frame.output_target_ == 0 || frame.HasRetainedOutput() ||
        frame.targets_[frame.output_target_].samples_ != 4) {
        throw std::runtime_error("D3D12 standalone fixture did not plan a transient MSAA output");
    }
    planner.Finish(false);

    /*
     * The copy-only result preserves the rendering path used before importing
     * the transient output. This is also the fallback for a copy-only application.
     */
    const auto copyOnly = MakeHostImage(device.Get(), kSize);
    const auto typed    = MakeHostImage(device.Get(), kSize, true);
    const auto typeless = MakeHostImage(device.Get(), kSize, true, DXGI_FORMAT_R8G8B8A8_TYPELESS);
    const auto bgra     = MakeHostImage(device.Get(), kSize, true, DXGI_FORMAT_B8G8R8A8_UNORM);
    const auto host     = [&](ID3D12Resource* image) {
        return HostTexture::D3D12(image, kSize, D3D12_RESOURCE_STATE_COPY_SOURCE);
    };
    Isolated renderer{
        {.backend_ = Backend::D3D12, .host_ = HostGraphics::D3D12(queue.Get())}
    };
    renderer.SetOutputTransform(kOutput);
    renderer.SetClearColor(kClear);
    renderer.RenderToTexture(scene, camera, host(copyOnly.Get()));
    const auto expected = ReadHostImage(device.Get(), queue.Get(), copyOnly.Get());

    /*
     * Keep the first resolve in flight while submitting the second one. The shared
     * raster attachments remain ordered, while command lists target different textures.
     */
    ComPtr<ID3D12Fence> gate;
    Check(
        device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)), "create resolve gate");
    auto releaseOnFailure = ScopeExit([&]() noexcept { static_cast<void>(gate->Signal(1)); });
    Check(queue->Wait(gate.Get(), 1), "wait on resolve gate");
    renderer.RenderToTexture(scene, camera, host(typed.Get()));
    renderer.RenderToTexture(scene, camera, host(typeless.Get()));
    Check(gate->Signal(1), "release resolve gate");
    releaseOnFailure.Release();
    renderer.RenderToTexture(scene, camera, host(bgra.Get()));

    /*
     * Readback is confined to the fixture. Check coverage at the center and full
     * byte parity for both imports after the host consumes them in the original state.
     */
    const auto center = 4 * ((kSize.height_ / 2) * kSize.width_ + kSize.width_ / 2);
    if (expected.pixels_[center] != 137 || expected.pixels_[center + 3] != 255 ||
        ReadHostImage(device.Get(), queue.Get(), typed.Get()).pixels_ != expected.pixels_ ||
        ReadHostImage(device.Get(), queue.Get(), typeless.Get()).pixels_ != expected.pixels_ ||
        ReadHostImage(device.Get(), queue.Get(), bgra.Get()).pixels_ != expected.pixels_) {
        throw std::runtime_error(
            "D3D12 imported RGBA/BGRA MSAA output differed from the copy path");
    }
    std::cout << "D3D12 typed, typeless and BGRA standalone MSAA output matched the copy path\n";
}

/**
 * @brief Keep published View images intact when a host sends an incompatible destination.
 */
void VerifyRejectedHostOutput() {
    auto [device, queue] = OpenHostQueue();

    /*
     * Both View images have previously been painted at the same extent as the
     * rejected submission. The second texture deliberately disagrees with its handle metadata.
     */
    constexpr PixelSize kSize{64, 40};
    const auto          output  = MakeHostImage(device.Get(), kSize, true);
    const auto          invalid = MakeHostImage(device.Get(), {kSize.width_ - 1, kSize.height_});
    const auto host = [&](ID3D12Resource* image) {
        return HostTexture::D3D12(image, kSize, D3D12_RESOURCE_STATE_COPY_SOURCE);
    };
    Isolated renderer{{.backend_ = Backend::D3D12, .host_ = HostGraphics::D3D12(queue.Get())}};
    renderer.SetOutputTransform({});
    Scene             scene;
    PerspectiveCamera camera;
    camera.position_.z_ = 4;
    const auto cube = scene.CreateChild<Mesh>(Geometry::Box(), MeshBasicMaterial{{1, 0, 0, 1}});
    ViewGroup root;
    root.Add(SceneView{scene, camera}).SetBounds({0, 0, 32, 40});
    root.Add(SceneView{scene, camera}).SetBounds({32, 0, 32, 40});

    /*
     * A failed repaint must leave the two previously published images available
     * for compose-only use. A subsequent repaint must publish the new material.
     */
    renderer.RenderToTexture(root, host(output.Get()));
    const auto before = ReadHostImage(device.Get(), queue.Get(), output.Get());
    cube->SetMaterial(MeshBasicMaterial{{0, 1, 0, 1}});
    bool rejected = false;
    try {
        renderer.RenderToTexture(root, host(invalid.Get()));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || renderer.ComposeToImage(root, kSize).pixels_ != before.pixels_) {
        throw std::runtime_error("D3D12 host validation discarded the two published View images");
    }

    renderer.RenderToTexture(root, host(output.Get()));
    const auto after = ReadHostImage(device.Get(), queue.Get(), output.Get());

    /*
     * The center of each independently rendered View must show the updated cube.
     */
    for (const int center : {16, 48}) {
        const auto offset = 4 * ((kSize.height_ / 2) * kSize.width_ + center);
        if (before.pixels_[offset] != 255 || after.pixels_[offset] != 0 ||
            after.pixels_[offset + 1] != 255) {
            throw std::runtime_error("D3D12 View repaint did not recover after host validation");
        }
    }
    std::cout << "D3D12 host validation preserved two published View images for retry\n";
}

/**
 * @brief Ensure that editing a retained instance cannot overwrite the bytes of an in-flight draw.
 */
void VerifyInstanceHandoff() {
    auto [device, queue] = OpenHostQueue();
    constexpr PixelSize kSize{96, 64};
    const auto          before = MakeHostImage(device.Get(), kSize);
    const auto          after  = MakeHostImage(device.Get(), kSize);
    Scene               scene;
    OrthographicCamera  camera{-1, 1, 1, -1, 0.1f, 8};
    camera.position_.z_ = 2;
    const auto mesh =
        scene.CreateChild<InstancedMesh>(Geometry::Plane(0.15f, 0.15f), MeshBasicMaterial{}, 8);
    for (unsigned i = 1; i < mesh->Count(); ++i) {
        auto transform = mesh->GetMatrixAt(i);
        transform[12]  = float(i - 1) * 0.22f - 0.66f;
        transform[13]  = -0.6f;
        mesh->SetMatrixAt(i, transform);
    }
    mesh->SetColorAt(0, {1, 0, 0});
    Isolated renderer{
        {.backend_ = Backend::D3D12, .host_ = HostGraphics::D3D12(queue.Get())}
    };

    /*
     * The host fence holds both lists until after the second recording has changed the tint.
     * Once released, the two GPU textures must keep their own submitted instance data.
     */
    ComPtr<ID3D12Fence> gate;
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)), "create upload gate");
    auto openGate = ScopeExit([&]() noexcept { static_cast<void>(gate->Signal(1)); });
    Check(queue->Wait(gate.Get(), 1), "hold instance submissions");

    /*
     * The caller releases its copy of the backing lease immediately. Polling the producer
     * must preserve it until the gate opens and the queue has consumed the first frame.
     */
    auto target      = HostTexture::D3D12(before.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE);
    target.lifetime_ = std::make_shared<ComPtr<ID3D12Resource>>(before);
    const std::weak_ptr<const void> lease = target.lifetime_;
    renderer.RenderToTexture(scene, camera, target);
    target.lifetime_.reset();
    static_cast<void>(renderer.TakeGpuFrameTimes());
    if (lease.expired()) {
        throw std::runtime_error("D3D12 released a host lease while its queue was still blocked");
    }

    const auto initial = renderer.LastMeshInstanceStats();
    mesh->SetColorAt(0, {0, 1, 0});
    renderer.RenderToTexture(
        scene, camera, HostTexture::D3D12(after.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    const auto inFlightEdit = renderer.LastMeshInstanceStats();
    Check(gate->Signal(1), "release instance submissions");
    openGate.Release();

    const auto     red   = ReadHostImage(device.Get(), queue.Get(), before.Get());
    const auto     green = ReadHostImage(device.Get(), queue.Get(), after.Get());
    const auto     pixel = 4 * (kSize.width_ * (kSize.height_ / 2) + kSize.width_ / 2);
    constexpr auto kCompactBytes =
        sizeof(Detail::RasterInstanceBasis) + 8 * sizeof(Detail::CompactRasterInstance);
    if (initial.placements_ != 8 || initial.draw_calls_ != 1 ||
        initial.uploaded_bytes_ != kCompactBytes || inFlightEdit.uploaded_bytes_ != kCompactBytes ||
        red.pixels_[pixel] != 255 || red.pixels_[pixel + 1] != 0 || green.pixels_[pixel] != 0 ||
        green.pixels_[pixel + 1] != 255) {
        throw std::runtime_error("Editing compact instances changed an in-flight texture");
    }
    /*
     * The host's readback waited on the shared queue. Poll at a point when the producer
     * has no new frame to submit, so releasing the lease cannot depend on slot rotation.
     */
    static_cast<void>(renderer.TakeGpuFrameTimes());
    if (!lease.expired()) {
        throw std::runtime_error("D3D12 kept a completed host lease until its slot was reused");
    }

    /*
     * Once prior readers retire, reuse an unchanged page and patch one compact
     * record in place even though the texture is presented through the host.
     */
    const auto capture = [&] {
        renderer.RenderToTexture(
            scene,
            camera,
            HostTexture::D3D12(after.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
        auto image = ReadHostImage(device.Get(), queue.Get(), after.Get());
        static_cast<void>(renderer.TakeGpuFrameTimes());
        return image;
    };
    const auto unchanged = capture();
    const auto reused    = renderer.LastMeshInstanceStats();
    mesh->SetColorAt(0, {0, 0, 1});
    const auto blue    = capture();
    const auto compact = renderer.LastMeshInstanceStats();
    if (unchanged.pixels_ != green.pixels_ || reused.uploaded_bytes_ ||
        reused.reused_bytes_ != kCompactBytes ||
        compact.uploaded_bytes_ != sizeof(Detail::CompactRasterInstance) ||
        blue.pixels_[pixel + 1] != 0 || blue.pixels_[pixel + 2] != 255) {
        throw std::runtime_error("D3D12 compact instance reuse lost a placement or tint");
    }

    /*
     * One different basis switches all placements to full records. A tint edit
     * can then retain their matrix data, and switching back rebuilds the compact layout.
     */
    auto matrix = mesh->GetMatrixAt(0);
    matrix[0]   = 0.75f;
    mesh->SetMatrixAt(0, matrix);
    const auto scaled   = capture();
    const auto full     = renderer.LastMeshInstanceStats();
    const auto fullSize = 8 * sizeof(Detail::RasterInstance);
    mesh->SetColorAt(0, {1, 0, 0});
    const auto tinted = capture();
    const auto single = renderer.LastMeshInstanceStats();
    matrix[0]         = 1;
    mesh->SetMatrixAt(0, matrix);
    const auto restored = capture();
    if (scaled.pixels_[pixel + 2] != 255 || full.uploaded_bytes_ != fullSize ||
        full.draw_calls_ != 1 || single.uploaded_bytes_ != sizeof(Detail::RasterInstance) ||
        tinted.pixels_[pixel] != 255 || tinted.pixels_[pixel + 2] != 0 ||
        renderer.LastMeshInstanceStats().uploaded_bytes_ != kCompactBytes ||
        restored.pixels_ != red.pixels_) {
        throw std::runtime_error("D3D12 instance layout changes kept stale packed records");
    }
    std::cout << "D3D12 retained instances preserved both asynchronous host textures\n";
    std::cout << "D3D12 instance uploads: " << reused.uploaded_bytes_ << " bytes when unchanged, "
              << compact.uploaded_bytes_ << " for a compact edit and " << single.uploaded_bytes_
              << " for a full-record edit\n";
}

/**
 * @brief Cancel an unsubmitted recording and verify a subsequent recording can start cleanly.
 */
void VerifyCanceledStreamLeases() {
    auto [device, queue] = OpenHostQueue();
    Detail::D3D::Stream stream{HostGraphics::D3D12(queue.Get()), false};
    auto& slot = stream.Begin();
    slot.host_lease_ = std::make_shared<ComPtr<ID3D12Device>>(device);
    const std::weak_ptr<const void> aborted = slot.host_lease_;
    stream.Cancel(false);
    if (!aborted.expired()) {
        throw std::runtime_error("D3D12 kept the host lease of an unsubmitted recording");
    }

    /*
     * A native queue submission after rollback must have its own completion point.
     * Waiting for it must retire the leased resources before returning to the host.
     */
    auto& retry = stream.Begin();
    retry.host_lease_ = std::make_shared<ComPtr<ID3D12Device>>(device);
    const std::weak_ptr<const void> completed = retry.host_lease_;
    stream.Wait(stream.Submit());
    if (!completed.expired()) {
        throw std::runtime_error("D3D12 kept a host lease after a synchronous completion wait");
    }

    /*
     * A canceled compositor can still have shared Skia commands ahead of it. Hold
     * that queue prefix to verify cancellation keeps the lease through its fence.
     */
    ComPtr<ID3D12Fence> gate;
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)), "create cancel gate");
    auto openGate = ScopeExit([&]() noexcept { static_cast<void>(gate->Signal(1)); });
    Check(queue->Wait(gate.Get(), 1), "hold shared work during cancel");
    auto& shared = stream.Begin();
    shared.host_lease_ = std::make_shared<ComPtr<ID3D12Device>>(device);
    const std::weak_ptr<const void> awaitingQueue = shared.host_lease_;
    stream.Cancel(true);
    static_cast<void>(stream.TakeTimes());
    if (awaitingQueue.expired()) {
        throw std::runtime_error("D3D12 canceled a host lease before shared queue work retired");
    }
    // A host may hold its queue longer than one device-removal poll interval.
    std::jthread release([gate] {
        Sleep(650);
        static_cast<void>(gate->Signal(1));
    });
    static_cast<void>(stream.Begin());
    stream.Wait(stream.Submit());
    if (gate->GetCompletedValue() < 1 || !awaitingQueue.expired()) {
        throw std::runtime_error("D3D12 kept the canceled shared lease after its fence completed");
    }
    openGate.Release();
    std::cout << "D3D12 canceled and completed recordings released their host leases\n";
}

#if defined(NXR_HAS_SKIA)
/**
 * @brief Verify that queued Skia repaints and 3D composition hand distinct textures to the host.
 * @param scene Shared fixture with an opaque red object at the center.
 * @param camera Camera viewing the scene behind the Skia layer.
 */
void VerifySkiaHandoff(const Scene& scene, const PerspectiveCamera& camera) {
    auto [device, queue] = OpenHostQueue();
    Isolated renderer{{.backend_ = Backend::D3D12, .host_ = HostGraphics::D3D12(queue.Get())}};
    if (!renderer.SupportsSkia()) {
        return;
    }

    constexpr PixelSize kSize{53, 37};
    const auto before = MakeHostImage(device.Get(), kSize);
    const auto after  = MakeHostImage(device.Get(), kSize);
    ViewGroup root;
    root.Add(SceneView{scene, camera});
    SkColor tint = SK_ColorBLUE;
    unsigned paints = 0;
    auto& hud = root.Add(SkiaView{[&](SkCanvas& canvas) {
        ++paints;
        if (!canvas.recordingContext()) {
            throw std::runtime_error("Hosted D3D12 SkiaView received a CPU canvas");
        }
        canvas.drawColor(tint);
    }});
    hud.SetBounds({0, 0, 13, 11});
    hud.SetCacheEnabled(true);

    /*
     * Hold GPU execution while recording two updates to the same retained layer.
     * Both returned host textures must preserve the paint queued before their own composite.
     */
    ComPtr<ID3D12Fence> gate;
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)), "create Skia gate");
    auto openGate = ScopeExit([&]() noexcept { static_cast<void>(gate->Signal(1)); });
    Check(queue->Wait(gate.Get(), 1), "hold Skia and composite submissions");
    renderer.RenderToTexture(root, HostTexture::D3D12(
        before.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    tint = SK_ColorGREEN;
    hud.Invalidate();
    renderer.RenderToTexture(root, HostTexture::D3D12(
        after.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
    Check(gate->Signal(1), "release Skia and composite submissions");
    openGate.Release();

    /*
     * Read the host outputs solely for the assertion. The production path publishes
     * native textures for immediate use by the host on the same graphics queue.
     */
    const auto blue = ReadHostImage(device.Get(), queue.Get(), before.Get());
    const auto green = ReadHostImage(device.Get(), queue.Get(), after.Get());
    constexpr auto kHudPixel = 4 * (5 * kSize.width_ + 5);
    constexpr auto kScenePixel = 4 * (kSize.height_ / 2 * kSize.width_ + kSize.width_ / 2);
    if (blue.pixels_[kHudPixel + 2] != 255 || green.pixels_[kHudPixel + 1] != 255 ||
        blue.pixels_[kHudPixel + 3] != 255 || green.pixels_[kHudPixel + 3] != 255 ||
        blue.pixels_[kScenePixel] != 255 || green.pixels_[kScenePixel] != 255) {
        throw std::runtime_error("Hosted D3D12 Skia repaint changed another submitted texture");
    }
    const auto snapshot = [&] {
        auto output = MakeHostImage(device.Get(), kSize);
        renderer.RenderToTexture(root, HostTexture::D3D12(
            output.Get(), kSize, D3D12_RESOURCE_STATE_COPY_SOURCE));
        return ReadHostImage(device.Get(), queue.Get(), output.Get());
    };
    tint = SK_ColorBLUE;
    if (snapshot().pixels_ != green.pixels_ || paints != 2) {
        throw std::runtime_error("Cached SkiaView did not retain its last submitted image");
    }
    hud.Invalidate();
    if (snapshot().pixels_ != blue.pixels_ || paints != 3) {
        throw std::runtime_error("Invalidated SkiaView did not refresh the host texture");
    }
    std::cout << "D3D12 GPU Skia layers preserved asynchronous textures and cached paints\n";
}
#endif

/**
 * @brief Recover the original drawable while a client still retains one of its backbuffers.
 * @param surface Live HWND with no swap chain attached yet.
 */
void VerifyResizeRetry(const Surface& surface) {
    constexpr PixelSize kInitial{96, 80};
    constexpr PixelSize kLarger{123, 91};
    Detail::D3D::Stream stream{{}, false};
    Detail::D3D::Window drawable{surface};
    drawable.Resize(stream, kInitial);
    ComPtr<ID3D12Resource> lease{drawable.Acquire()};
    if (!lease) {
        throw std::runtime_error("D3D12 resize fixture did not obtain a backbuffer");
    }

    /*
     * DXGI rejects a resize while an outside reference keeps any backbuffer alive.
     * The failed request must leave the previous native allocation recoverable.
     */
    bool rejected = false;
    try {
        drawable.Resize(stream, kLarger);
    } catch (const std::runtime_error& failure) {
        if (!std::string_view{failure.what()}.starts_with("D3D12 resize swap chain failed")) {
            throw;
        }
        rejected = true;
    }
    if (!rejected || drawable.Acquire()) {
        throw std::runtime_error("D3D12 exposed a drawable during a rejected resize");
    }

    /*
     * Cancel the resize by requesting the old extent while the lease remains active.
     * The swap chain can reissue its existing buffer references at that size.
     */
    drawable.Resize(stream, kInitial);
    auto* restored = drawable.Acquire();
    if (!restored || restored->GetDesc().Width != UINT64(kInitial.width_) ||
        restored->GetDesc().Height != UINT(kInitial.height_)) {
        throw std::runtime_error("D3D12 did not restore the previous swap-chain allocation");
    }

    /*
     * The exact previously rejected resize must now complete once the lease retires.
     */
    lease.Reset();
    drawable.Resize(stream, kLarger);
    auto* resized = drawable.Acquire();
    if (!resized || resized->GetDesc().Width != UINT64(kLarger.width_) ||
        resized->GetDesc().Height != UINT(kLarger.height_)) {
        throw std::runtime_error("D3D12 could not retry the rejected swap-chain resize");
    }
    std::cout << "D3D12 swap-chain resize recovered a leased allocation and retried successfully\n";
}

/**
 * @brief Retry a rejected HWND attachment without changing the last framebuffer extent.
 * @param owner Renderer currently presenting to the fixture window.
 * @param surface The same HWND used to provoke a swap-chain ownership conflict.
 * @param root Scene and any retained layers repeatedly submitted by the fixture.
 * @param size Physical framebuffer extent shared by both renderers.
 */
void VerifyAttachmentRetry(Isolated& owner, const Surface& surface, ViewGroup& root, PixelSize size) {
    Isolated next{size.width_, size.height_, {.backend_ = Backend::D3D12}};

    /*
     * Native DXGI allows one flip swap chain per HWND. Some compatibility layers
     * accept both, so those layers exercise the rejected-resize fixture instead.
     */
    const auto rejected = [&] {
        try {
            next.AttachSurface(surface, size);
        } catch (const std::runtime_error& failure) {
            if (!std::string_view{failure.what()}.starts_with("D3D12 create window swap chain failed")) {
                throw;
            }
            return true;
        }
        return false;
    };
    if (!rejected()) {
        return;
    }
    if (next.Render(root) != FrameStatus::SKIPPED || !rejected()) {
        throw std::runtime_error("D3D12 treated an unconfigured HWND as attached at its last size");
    }

    /*
     * Repeating Resize at the original size must provision the drawable once the old
     * renderer has released the HWND, even though the recorded layout values agree.
     */
    owner.DetachSurface();
    next.Resize(size);
    if (next.Render(root) != FrameStatus::RENDERED) {
        throw std::runtime_error("D3D12 could not retry a same-size HWND attachment");
    }
    std::cout << "D3D12 same-size HWND attachment recovered after swap-chain release\n";
}

/**
 * @brief Exercise flip presentation, resize and detach before the native window is reclaimed.
 * @param scene Shared scene under test.
 * @param camera Camera for the submitted frame.
 * @param alpha Request a DirectComposition visual rather than HWND presentation.
 */
void VerifyWindow(const Scene& scene, const PerspectiveCamera& camera, bool alpha) {
    const HWND window = CreateWindowExW(
        alpha ? WS_EX_NOREDIRECTIONBITMAP : 0,
        L"STATIC",
        L"Nerion D3D12 test",
        WS_POPUP,
        0,
        0,
        96,
        80,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr);
    if (!window) {
        throw std::runtime_error("Could not create the D3D12 presentation fixture");
    }
    ScopeExit cleanup([&]() noexcept { DestroyWindow(window); });
    ShowWindow(window, SW_SHOWNOACTIVATE);
    const auto surface = Surface::BorrowWin32(window);
    if (!alpha) {
        VerifyResizeRetry(surface);
    }
    Isolated   renderer{
        alpha ? surface.WithCompositorAlpha() : surface,
        {                        96,                               80},
        1,
        {.backend_ = Backend::D3D12, .transparent_background_ = alpha}
    };
    ViewGroup root;
    root.Add(SceneView{scene, camera});
#if defined(NXR_HAS_SKIA)
    unsigned paints = 0;
    if (renderer.SupportsSkia()) {
        root.Add(SkiaView{[&](SkCanvas& canvas) {
            ++paints;
            canvas.drawColor(0x8080ff00);
        }}).SetBounds({1, 2, 12, 8});
    }
#endif
    if (renderer.Render(root) != FrameStatus::RENDERED) {
        throw std::runtime_error("DXGI rejected the first hardware frame");
    }
    SetWindowPos(window, nullptr, 0, 0, 123, 91, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
    renderer.Resize({123, 91});
    if (renderer.Render(root) != FrameStatus::RENDERED) {
        throw std::runtime_error("DXGI rejected the resized hardware frame");
    }
    renderer.Resize({0, 0});
    if (renderer.Render(root) != FrameStatus::SKIPPED) {
        throw std::runtime_error("A suspended drawable accepted a frame");
    }
    renderer.Resize({123, 91});
    if (renderer.Render(root) != FrameStatus::RENDERED) {
        throw std::runtime_error("Window did not resume at its previous size");
    }
    renderer.DetachSurface();
    if (renderer.Render(root) != FrameStatus::SKIPPED) {
        throw std::runtime_error("Detached renderer reported a window presentation");
    }
    renderer.AttachSurface(alpha ? surface.WithCompositorAlpha() : surface, {123, 91});
    if (renderer.Render(root) != FrameStatus::RENDERED) {
        throw std::runtime_error("Window did not render after reattachment");
    }
#if defined(NXR_HAS_SKIA)
    if (renderer.SupportsSkia() && paints != 4) {
        throw std::runtime_error("D3D12 window Skia painters did not follow drawable submissions");
    }
#endif
    if (!alpha) {
        VerifyAttachmentRetry(renderer, surface, root, {123, 91});
        renderer.AttachSurface(surface, {123, 91});

        /*
         * Render a private scene directly into the flip buffer after reattachment.
         * Its multisample image resolves into the same kind of single-sample drawable.
         */
        Scene display;
        display.SetMsaaSamples(4);
        display.CreateChild<Mesh>(
            Geometry::Box(),
            MeshBasicMaterial{
                {0.3f, 0.6f, 0.9f, 1}
        });
        renderer.SetOutputTransform({.srgb_ = true, .srgb_before_resolve_ = true});
        if (renderer.Render(display, camera) != FrameStatus::RENDERED) {
            throw std::runtime_error(
                "D3D12 standalone MSAA could not resolve into the flip buffer");
        }
        renderer.UseAutomaticOutput();
    }
    if (!renderer.GetOutputTransform().srgb_) {
        throw std::runtime_error("D3D12 did not restore display RGB on the active HWND");
    }

    /*
     * A borrowed HWND can disappear before its renderer. Report the loss once and
     * retire the swap chain before any subsequent submission can use the handle.
     */
    if (!DestroyWindow(window)) {
        throw std::runtime_error("Could not retire the D3D12 presentation fixture");
    }
    cleanup.Release();
    if (renderer.Render(root) != FrameStatus::SURFACE_LOST ||
        renderer.Render(root) != FrameStatus::SKIPPED) {
        throw std::runtime_error("D3D12 reused a destroyed HWND or repeated its loss status");
    }
    if (renderer.GetOutputTransform().srgb_) {
        throw std::runtime_error("D3D12 left display encoding active after surface loss");
    }
}

}  // namespace

/**
 * @brief Exercise same-queue handoff and choose a native window presentation path.
 * @param argc Argument count.
 * @param argv Optional --alpha, --headless, --direct-scene or --frame-timing argument.
 * @return Zero after all selected host integration tests pass.
 */
int main(int argc, char** argv) try {
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "--frame-timing") {
        VerifyFrameTiming();
        return 0;
    }
    VerifyDirectSceneOutput();

    /*
     * Isolate this fixture when capturing the native resolve and copy commands.
     */
    if (mode == "--direct-scene") {
        return 0;
    }
    Scene             scene;
    PerspectiveCamera camera;
    camera.position_.z_ = 4;
    scene.CreateChild<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    });
    VerifyPoseUploads();
    VerifyFrameTiming();
    VerifyWorldLightUploads();
    VerifyRejectedHostOutput();
    VerifyCoverageShaderCache();
    VerifyPipelineCache();
    VerifyStylizedPipelineCache();
    VerifyMaterialCubeCache();
    VerifyCapturedSkyChannels();
    VerifyDepthBiasCache();
    VerifyMipRounding();
    VerifyMirroredSamples();
    VerifyHost(scene, camera);
    VerifyBlendSourceRange();
    VerifyTransparentHostComposition();
    VerifyInstanceHandoff();
    VerifyCanceledStreamLeases();
#if defined(NXR_HAS_SKIA)
    VerifySkiaHandoff(scene, camera);
#endif
    if (mode != "--headless") {
        VerifyWindow(scene, camera, mode == "--alpha");
    }
    std::cout << "D3D12 host texture handoff and selected presentation checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
