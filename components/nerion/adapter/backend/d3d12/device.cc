/**
 * @file device.cc
 * @brief Run native Direct3D 12 frames for headless, exclusive and embedded rendering.
 */

#include "../../device.h"
#include "encoder.h"
#include "window.h"

#include <cstring>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Own the native queue and execute Nerion's frames on the Isolated submission thread.
 */
class D3D12Device final : public Device {
public:

    /**
     * @brief Open the requested graphics stream and prepare its root binding layout.
     * @param options Device, host queue and pipeline cache policy.
     */
    explicit D3D12Device(const IsolatedOptions& options)
        : stream_(options.host_, options.enable_gpu_timing_),
          encoder_(stream_.device_.Get(), options.forward_pipeline_cache_capacity_) {
    }

    /**
     * @brief Drain native work before releasing drawable ownership.
     */
    ~D3D12Device() override {
        try {
            stream_.Drain();
        } catch (...) {
            /*
             * Device removal has invalidated outstanding graphics operations.
             */
        }
    }

    /**
     * @brief Identify this backend without probing the graphics system again.
     * @return Native Direct3D 12 backend enumeration.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::D3D12;
    }

    /**
     * @brief Report the corresponding Direct3D 12 texture dimension limit.
     * @return Maximum number of texels along either dimension.
     */
    [[nodiscard]] int MaxSampledTextureExtent() const noexcept override {
        return D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    }

    /**
     * @brief Advertise linear HDR color attachments for transform and View composition.
     * @return True for the required RGBA16F capability of this device.
     */
    [[nodiscard]] bool SupportsHdrComposition() const noexcept override {
        return true;
    }

    /**
     * @brief Advertise support for drawing geometry buffers for screen-space occlusion.
     * @return False until the depth reconstruction and occlusion passes are implemented.
     */
    [[nodiscard]] bool SupportsScreenSpaceAmbientOcclusion() const noexcept override {
        return false;
    }

    /**
     * @brief Identify the selected DXGI adapter.
     * @return UTF-8 adapter description valid through renderer destruction.
     */
    [[nodiscard]] std::string_view GetDriverName() const noexcept override {
        return stream_.driver_;
    }

    /**
     * @brief Report successfully created native mesh pipelines.
     * @return Device-wide lifetime count, including evicted entries.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept override {
        return encoder_.pipelines_.mesh_builds_;
    }

    /**
     * @brief Report residency of recently used native mesh pipelines.
     * @return Count of cached mesh PSOs.
     */
    [[nodiscard]] std::size_t ForwardPipelineCacheSize() const noexcept override {
        return encoder_.pipelines_.MeshCount();
    }

    /**
     * @brief Poll GPU durations for work that has already completed.
     * @return Direct queue durations in submission order.
     */
    [[nodiscard]] std::vector<float> TakeGpuFrameTimes() override {
        return stream_.TakeTimes();
    }

    /**
     * @brief Attach a live HWND and defer native buffers until its physical extent is supplied.
     * @param surface Win32 surface, optionally requiring per-pixel composition.
     */
    void Attach(const Surface& surface) override {
        auto window = std::make_unique<D3D::Window>(surface);
        stream_.Drain();
        window_   = std::move(window);
        occluded_ = false;
    }

    /**
     * @brief Release native presentation after all outstanding backbuffer copies finish.
     */
    void Detach() override {
        stream_.Drain();
        window_.reset();
    }

    /**
     * @brief Allocate swap-chain buffers when the physical client rectangle changes.
     * @param size Requested drawable extent in physical pixels.
     * @param pixelRatio Logical-to-physical scale already reflected in size.
     */
    void Resize(PixelSize size, [[maybe_unused]] float pixelRatio) override {
        if (window_) {
            window_->Resize(stream_, size);
        }
    }

    /**
     * @brief Copy the composited color to the current flip buffer and present it.
     * @param frame Frame using the swap-chain dimensions.
     * @return Presentation status for Isolated's retained writes.
     */
    [[nodiscard]] PresentResult Present(const Frame& frame) override {
        if (!window_) {
            return {FrameStatus::SKIPPED, false};
        }
        if (!window_->IsAlive()) {
            return {FrameStatus::SURFACE_LOST, false};
        }
        auto* buffer = window_->Acquire();
        if (!buffer) {
            return {FrameStatus::SKIPPED, false};
        }
        if (occluded_) {
            const auto probe = window_->chain_->Present(0, DXGI_PRESENT_TEST);
            if (probe == DXGI_STATUS_OCCLUDED) {
                return {FrameStatus::SKIPPED, false};
            }
            if (probe == DXGI_ERROR_INVALID_CALL || probe == DXGI_ERROR_ACCESS_LOST) {
                return {FrameStatus::SURFACE_LOST, false};
            }
            D3D::Check(probe, "test swap-chain visibility");
            occluded_ = false;
        }
        Submit(frame, [&](D3D::FrameSlot& slot, D3D::Target& output) {
            CopyOutput(slot, output, buffer);
        });
        const auto result = window_->chain_->Present(0, 0);
        if (result == DXGI_STATUS_OCCLUDED) {
            occluded_ = true;
            return {FrameStatus::SKIPPED, true};
        }
        if (result == DXGI_ERROR_INVALID_CALL || result == DXGI_ERROR_ACCESS_LOST) {
            return {FrameStatus::SURFACE_LOST, true};
        }
        D3D::Check(result, "present swap chain");
        return {FrameStatus::RENDERED, false};
    }

    /**
     * @brief Submit retained View updates asynchronously on the direct queue.
     * @param frame Frame containing updates required by the View tree.
     */
    void Update(const Frame& frame) override {
        if (frame.passes_.empty() && frame.skia_.empty()) {
            return;
        }
        const auto images = Admit(frame);
        Record([&](D3D::FrameSlot& slot) {
            static_cast<void>(encoder_.Record(frame, slot, images, false));
        });
    }

    /**
     * @brief Copy a resolved image into an application-owned GPU texture.
     * @param frame Plan to render in the host's graphics stream.
     * @param target ID3D12Resource with the specified state on this direct queue.
     */
    void RenderToTexture(const Frame& frame, const HostTexture& target) override {
        auto*                     resource = reinterpret_cast<ID3D12Resource*>(target.handle_);
        D3D::ComPtr<ID3D12Device> owner;
        D3D::Check(resource->GetDevice(IID_PPV_ARGS(&owner)), "query host texture device");
        if (owner.Get() != stream_.device_.Get()) {
            throw std::invalid_argument("D3D12 host texture belongs to another device");
        }
        ValidateOutput(
            resource->GetDesc(), frame.OutputSize(), frame.targets_[frame.output_target_].hdr_);
        Submit(frame, [&](D3D::FrameSlot& slot, D3D::Target& output) {
            slot.host_lease_ = target.lifetime_;
            CopyOutput(
                slot, output, resource, static_cast<D3D12_RESOURCE_STATES>(target.d3d12_state_));
        });
    }

    /**
     * @brief Submit and wait only for an explicit frame-completion measurement.
     * @param frame Headless frame requiring a completion guarantee.
     * @param profile Optional submission interval measurements.
     */
    void RenderOffscreenAndWait(const Frame& frame, OffscreenCompletionProfile* profile) override {
        auto       start = ReadbackProfile::Clock::now();
        const auto value = Submit(frame, [&](D3D::FrameSlot&, D3D::Target&) {
            if (profile) {
                profile->encode_ms_ = OffscreenCompletionProfile::Lap(start);
            }
        });
        if (profile) {
            profile->submit_ms_ = OffscreenCompletionProfile::Lap(start);
        }
        stream_.Wait(value);
        if (profile) {
            profile->wait_ms_ = OffscreenCompletionProfile::Lap(start);
        }
    }

    /**
     * @brief Transfer the finished RGBA8 image to tightly packed CPU rows on explicit request.
     * @param frame Scene and composition passes for the captured image.
     * @param profile Optional timing measurements.
     * @return Owned top-down premultiplied RGBA8 image.
     */
    [[nodiscard]] Image Readback(const Frame& frame, ReadbackProfile* profile) override {
        const auto                         start = ReadbackProfile::Clock::now();
        const auto                         size  = frame.OutputSize();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        D3D::ComPtr<ID3D12Resource>        pixels;
        const auto value     = Submit(frame, [&](D3D::FrameSlot& slot, D3D::Target& output) {
            const auto description = output.color_->GetDesc();
            if (description.Format != DXGI_FORMAT_R8G8B8A8_UNORM) {
                throw std::runtime_error("D3D12 capture requires a resolved RGBA8 output");
            }
            UINT64 bytes;
            stream_.device_->GetCopyableFootprints(
                &description, 0, 1, 0, &layout, nullptr, nullptr, &bytes);
            constexpr UINT64 kMaxCachedBytes = 32 * 1024 * 1024;
            pixels                           = readback_;
            if (!pixels || pixels->GetDesc().Width < bytes) {
                pixels = D3D::Allocate(
                    stream_.device_.Get(),
                    D3D::BufferDescription(bytes),
                    D3D12_HEAP_TYPE_READBACK,
                    D3D12_RESOURCE_STATE_COPY_DEST);
                if (bytes <= kMaxCachedBytes) {
                    readback_ = pixels;
                }
            }
            slot.references_.emplace_back(pixels);
            auto*                       list = slot.list_.Get();
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = output.color_.Get();
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource       = pixels.Get();
            destination.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            destination.PlacedFootprint = layout;
            D3D::Transition(
                list,
                source.pResource,
                D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
            D3D::Transition(
                list,
                source.pResource,
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_COMMON);
        });
        const auto submitted = ReadbackProfile::Clock::now();
        stream_.Wait(value);
        if (profile) {
            profile->encode_ms_ =
                std::chrono::duration<double, std::milli>(submitted - start).count();
            profile->complete_ms_ = ReadbackProfile::Elapsed(submitted);
        }
        const auto        rowBytes = std::size_t(size.width_) * 4;
        Image             result{size, std::vector<std::uint8_t>(rowBytes * size.height_)};
        const D3D12_RANGE readRange{
            0, layout.Footprint.RowPitch * std::size_t(size.height_ - 1) + rowBytes};
        void* mapped{};
        D3D::Check(pixels->Map(0, &readRange, &mapped), "map captured image");
        for (int y = 0; y < size.height_; ++y) {
            std::memcpy(
                result.pixels_.data() + y * rowBytes,
                static_cast<const std::byte*>(mapped) + y * layout.Footprint.RowPitch,
                rowBytes);
        }
        const D3D12_RANGE noWrite{0, 0};
        pixels->Unmap(0, &noWrite);
        return result;
    }

private:

    /**
     * @brief Record the graph and any final GPU-only transfer as one asynchronous submission.
     * @param frame Shared compositor plan.
     * @param finish Optional output operation before the list closes.
     * @return Fence tracking this direct-queue submission.
     */
    template <class Finish>
    UINT64 Submit(const Frame& frame, const Finish& finish) {
        const auto images = Admit(frame);
        return Record([&](D3D::FrameSlot& slot) {
            auto* output = encoder_.Record(frame, slot, images, true);
            finish(slot, *output);
        });
    }

    /**
     * @brief Reject unsupported or malformed stages before touching retained GPU images.
     * @param frame Submission to check and prepare.
     * @return Required number of image descriptors.
     */
    UINT Admit(const Frame& frame) try { return encoder_.CheckPlan(frame); } catch (...) {
        may_have_failed_writes_ = false;
        throw;
    }

    /**
     * @brief Scope one recording transaction and discard unsubmitted uploads on failure.
     * @param encode Writes all ordered native commands for this frame.
     * @return Completion fence of the successfully queued recording.
     */
    template <class Encode>
    UINT64 Record(const Encode& encode) {
        auto& slot = stream_.Begin();
        try {
            encode(slot);
            return stream_.Submit();
        } catch (...) {
            stream_.Cancel();
            encoder_.Cancel();
            throw;
        }
    }

    /**
     * @brief Reject a wrong-format host allocation before encoding retained view updates.
     * @param shape Description of the supplied native texture.
     * @param size Physical extent of the compositor output.
     * @param hdr Whether the output still contains linear floating-point RGB.
     */
    static void ValidateOutput(const D3D12_RESOURCE_DESC& shape, PixelSize size, bool hdr) {
        const bool compatible = !hdr && (shape.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                                         shape.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                                         shape.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS);
        if (shape.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || !compatible ||
            shape.Width != UINT64(size.width_) || shape.Height != UINT(size.height_) ||
            shape.MipLevels != 1 || shape.DepthOrArraySize != 1 || shape.SampleDesc.Count != 1) {
            throw std::invalid_argument("D3D12 output requires a matching resolved RGBA8 texture");
        }
    }

    /**
     * @brief Record a GPU copy between matching resolved textures and return destination to COMMON.
     * @param slot Native command list and its lifetime leases.
     * @param output Resolved frame color.
     * @param destination Swap-chain buffer or host image.
     * @param state Handoff and final access state of the native destination.
     */
    static void CopyOutput(
        D3D::FrameSlot&       slot,
        D3D::Target&          output,
        ID3D12Resource*       destination,
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON) {
        slot.references_.emplace_back(destination);
        auto* list = slot.list_.Get();
        D3D::Transition(
            list,
            output.color_.Get(),
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D::Transition(list, destination, state, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(destination, output.color_.Get());
        D3D::Transition(list, destination, D3D12_RESOURCE_STATE_COPY_DEST, state);
        D3D::Transition(
            list,
            output.color_.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_COMMON);
    }

    /**
     * @brief Device, renderer-local caches, optional HWND and bounded explicit capture buffer.
     */
    D3D::Stream                  stream_;
    D3D::Encoder                 encoder_;
    std::unique_ptr<D3D::Window> window_;
    D3D::ComPtr<ID3D12Resource>  readback_;
    bool                         occluded_{};
};

}  // namespace

/**
 * @brief Open the independent Windows Direct3D 12 backend.
 * @param options Renderer and optional host stream configuration.
 * @return Device for Isolated submissions on the render thread.
 */
std::unique_ptr<Device> MakeD3D12Device(const IsolatedOptions& options) {
    return std::make_unique<D3D12Device>(options);
}

}  // namespace XOS::Nerion::Detail
