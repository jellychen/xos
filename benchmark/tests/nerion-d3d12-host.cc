/**
 * @file nerion-d3d12-host.cc
 * @brief Validate native HWND presentation and an application-owned Direct3D resource handoff.
 */

#include "../../components/nerion/adapter/backend/d3d12/graphics.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/postprocess/fullscreen-shader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../common/functional/scope-exit.h"

#include <cstring>
#include <iostream>
#include <string_view>

namespace {

using namespace XOS::Nerion;
using XOS::Common::ScopeExit;
using XOS::Nerion::Detail::D3D::Allocate;
using XOS::Nerion::Detail::D3D::BufferDescription;
using XOS::Nerion::Detail::D3D::Check;
using XOS::Nerion::Detail::D3D::ComPtr;

/**
 * @brief Verify mesh PSO identity, hot residency with post-processing, and bounded eviction.
 */
void VerifyPipelineCache() {
    const auto device =
        Detail::MakeDevice({.backend_ = Backend::D3D12, .forward_pipeline_cache_capacity_ = 1});
    Detail::Compositor compositor;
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
    const auto warm = device->ForwardPipelineBuildCount();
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
            if (index % 2 == 0) {
                standard.sheen_color_         = {0.5f, 0.25f, 0.16f, 1};
                standard.sheen_roughness_     = 0.15f + 0.03f * float(index);
                standard.sheen_roughness_map_ = coatMask;
            } else {
                standard.iridescence_     = 0.3f + 0.04f * float(index);
                standard.iridescence_ior_ = 1.35f;
            }
            surface.MarkNeedsUpdate();
        }
    }
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 4 ||
        device->ForwardPipelineCacheSize() != 1) {
        throw std::runtime_error("D3D12 sheen and thin film did not share one bounded PSO");
    }
    draw();
    if (device->ForwardPipelineBuildCount() != warm + 4) {
        throw std::runtime_error("D3D12 rebuilt the warmed substrate PSO on an unchanged frame");
    }
    std::cout
        << "D3D12 PSO reuse and eviction passed for core, clearcoat and substrate materials\n";
}

/**
 * @brief Verify host commands can consume GPU-only output even in a non-COMMON state.
 * @param scene Shared fixture with a red center and opaque coverage.
 * @param camera Camera viewing the fixture.
 */
void VerifyHost(const Scene& scene, const PerspectiveCamera& camera) {
    ComPtr<ID3D12Device>       device;
    ComPtr<ID3D12CommandQueue> queue;
    Check(
        D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)),
        "open host device");
    const D3D12_COMMAND_QUEUE_DESC direct{};
    Check(device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue)), "open host queue");

    /*
     * The host owns the texture and starts it in the exact state it intends to use next.
     * RenderToTexture hands it back in that same state on this queue.
     */
    constexpr PixelSize kSize{53, 37};
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.Width            = kSize.width_;
    desc.Height           = kSize.height_;
    desc.SampleDesc.Count = desc.DepthOrArraySize = desc.MipLevels = 1;
    const auto image =
        Allocate(device.Get(), desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Isolated renderer{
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

    /*
     * This fixture deliberately copies the result once to assert its pixels. The production
     * render path returns the native resource directly and shares the application's queue.
     */
    UINT64                             bytes{};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    const auto buffer = Allocate(
        device.Get(),
        BufferDescription(bytes),
        D3D12_HEAP_TYPE_READBACK,
        D3D12_RESOURCE_STATE_COPY_DEST);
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
    source.pResource            = image.Get();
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
    void* mapped{};
    Check(buffer->Map(0, nullptr, &mapped), "map host readback");
    const auto* pixel = static_cast<const std::uint8_t*>(mapped) +
                        footprint.Footprint.RowPitch * (kSize.height_ / 2) + 4 * (kSize.width_ / 2);
    const bool green    = pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0 && pixel[3] == 255;
    const auto expected = renderer.RenderToImage(scene, camera, kSize);
    const auto rowBytes = std::size_t(kSize.width_) * 4;
    bool       equal    = true;
    for (int y = 0; y < kSize.height_; ++y) {
        equal &= std::memcmp(
                     static_cast<const std::uint8_t*>(mapped) + footprint.Footprint.RowPitch * y,
                     expected.pixels_.data() + rowBytes * y,
                     rowBytes) == 0;
    }
    buffer->Unmap(0, nullptr);
    if (!green || !equal) {
        throw std::runtime_error("Host queue did not consume both authored post pipelines");
    }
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
    const ScopeExit cleanup([&]() noexcept { DestroyWindow(window); });
    ShowWindow(window, SW_SHOWNOACTIVATE);
    const auto surface = Surface::BorrowWin32(window);
    Isolated   renderer{
        alpha ? surface.WithCompositorAlpha() : surface,
        {                        96,                               80},
        1,
        {.backend_ = Backend::D3D12, .transparent_background_ = alpha}
    };
    if (renderer.Render(scene, camera) != FrameStatus::RENDERED) {
        throw std::runtime_error("DXGI rejected the first hardware frame");
    }
    SetWindowPos(window, nullptr, 0, 0, 123, 91, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
    renderer.Resize({123, 91});
    if (renderer.Render(scene, camera) != FrameStatus::RENDERED) {
        throw std::runtime_error("DXGI rejected the resized hardware frame");
    }
    renderer.Resize({0, 0});
    if (renderer.Render(scene, camera) != FrameStatus::SKIPPED) {
        throw std::runtime_error("A suspended drawable accepted a frame");
    }
    renderer.Resize({123, 91});
    if (renderer.Render(scene, camera) != FrameStatus::RENDERED) {
        throw std::runtime_error("Window did not resume at its previous size");
    }
    renderer.DetachSurface();
    if (renderer.Render(scene, camera) != FrameStatus::SKIPPED) {
        throw std::runtime_error("Detached renderer reported a window presentation");
    }
    renderer.AttachSurface(alpha ? surface.WithCompositorAlpha() : surface, {123, 91});
    if (renderer.Render(scene, camera) != FrameStatus::RENDERED) {
        throw std::runtime_error("Window did not render after reattachment");
    }
}

}  // namespace

/**
 * @brief Exercise same-queue handoff and choose a native window presentation path.
 * @param argc Argument count.
 * @param argv Optional --alpha or --headless argument.
 * @return Zero after all selected host integration tests pass.
 */
int main(int argc, char** argv) try {
    Scene             scene;
    PerspectiveCamera camera;
    camera.position_.z_ = 4;
    scene.CreateChild<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    });
    VerifyPipelineCache();
    VerifyHost(scene, camera);
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode != "--headless") {
        VerifyWindow(scene, camera, mode == "--alpha");
    }
    std::cout << "D3D12 host texture handoff and selected presentation checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
