/**
 * @file device.cc
 * @brief Run native Direct3D 12 frames for headless, exclusive and embedded rendering.
 */

#include "../../device.h"
#include "encoder.h"
#include "skia-context.h"
#include "window.h"
#include "../../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Map a host pixel layout to its linear view and byte-compatible copy family.
 * @param format Native resource storage format.
 * @return Linear RGBA8 or BGRA8 format, or UNKNOWN for an unsupported layout.
 */
[[nodiscard]] DXGI_FORMAT OutputFormat(DXGI_FORMAT format) noexcept {
    switch (format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:   return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:   return DXGI_FORMAT_B8G8R8A8_UNORM;
    default:                              return DXGI_FORMAT_UNKNOWN;
    }
}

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
     * @brief Verify support for filtering both scalar formats and transfer colors.
     * @return Maximum 3D texture axis or zero for portable projection.
     */
    [[nodiscard]] int MaxVolumeTextureExtent() const noexcept override {
        for (auto format :
             {DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT}) {
            D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format};
            const auto                        required =
                D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE |
                (format == DXGI_FORMAT_R32G32B32A32_FLOAT ? D3D12_FORMAT_SUPPORT1_TEXTURE2D
                                                          : D3D12_FORMAT_SUPPORT1_TEXTURE3D);
            if (FAILED(stream_.device_->CheckFeatureSupport(
                    D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
                (support.Support1 & required) != required) {
                return 0;
            }
        }
        return D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION;
    }

    /**
     * @brief Advertise linear HDR color attachments for transform and View composition.
     * @return True for the required RGBA16F capability of this device.
     */
    [[nodiscard]] bool SupportsHdrComposition() const noexcept override {
        return true;
    }

    /**
     * @brief Report whether this build includes the native Ganesh Direct3D integration.
     * @return True when retained Skia View colors can be drawn on the shared GPU queue.
     */
    [[nodiscard]] bool SupportsSkia() const noexcept override {
#if defined(NXR_RENDER_HAS_D3D12_SKIA)
        return true;
#else
        return false;
#endif
    }

    /**
     * @brief Advertise support for drawing geometry buffers for screen-space occlusion.
     * @return True for opaque spiral and horizon occlusion using native material guides.
     */
    [[nodiscard]] bool SupportsScreenSpaceAmbientOcclusion() const noexcept override {
        return true;
    }

    /**
     * @brief Report support for opaque diffuse bounce, world emitters and temporal history.
     * @return True when the D3D12 device can run every diffuse pass.
     */
    [[nodiscard]] bool SupportsScreenSpaceIndirectLight() const noexcept override {
        return true;
    }

    /**
     * @brief Advertise native opaque reflections with world visibility and history.
     * @return True when the specular guide and scene resolves are available.
     */
    [[nodiscard]] bool SupportsScreenSpaceReflections() const noexcept override {
        return true;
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
     * @brief Drop cold mesh PSOs while frame slots retain submitted work until fence completion.
     * @param keep Maximum number of cached mesh variants.
     */
    void TrimForwardPipelineCache(std::size_t keep) noexcept override {
        encoder_.pipelines_.TrimMesh(keep);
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
     * @brief Write the composited color to the current flip buffer and present it.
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
        SubmitOutput(frame, buffer, buffer->GetDesc(), D3D12_RESOURCE_STATE_PRESENT);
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
        Record(frame, [&](D3D::FrameSlot& slot) {
            static_cast<void>(encoder_.Record(frame, slot, images, false));
        });
    }

    /**
     * @brief Write the final composition into an application-owned GPU texture.
     * @param frame Plan to render in the host's graphics stream.
     * @param target ID3D12Resource with the specified state on this direct queue.
     * @throws std::invalid_argument When the native texture does not match the frame or device.
     */
    void RenderToTexture(const Frame& frame, const HostTexture& target) override {
        /*
         * Device and layout checks only inspect the host image. If they reject the
         * request, every View can still compose its last published attachment.
         */
        may_have_failed_writes_            = false;
        auto*                     resource = reinterpret_cast<ID3D12Resource*>(target.handle_);
        D3D::ComPtr<ID3D12Device> owner;
        D3D::Check(resource->GetDevice(IID_PPV_ARGS(&owner)), "query host texture device");
        if (owner.Get() != stream_.device_.Get()) {
            throw std::invalid_argument("D3D12 host texture belongs to another device");
        }
        const auto shape = resource->GetDesc();
        ValidateOutput(shape, frame.OutputSize(), frame.targets_[frame.output_target_].hdr_);

        /*
         * Encoding can replace retained attachments and submit Skia painting.
         * From here, use the normal submission failure handling.
         */
        may_have_failed_writes_ = true;
        SubmitOutput(
            frame,
            resource,
            shape,
            static_cast<D3D12_RESOURCE_STATES>(target.d3d12_state_),
            target.lifetime_);
    }

    /**
     * @brief Submit and wait only for an explicit frame-completion measurement.
     * @param frame Headless frame requiring a completion guarantee.
     * @param profile Optional submission interval measurements.
     */
    void RenderOffscreenAndWait(const Frame& frame, OffscreenCompletionProfile* profile) override {
        using Clock = ReadbackProfile::Clock;

        auto       start  = profile ? Clock::now() : Clock::time_point{};
        const auto images = Admit(frame);
        /*
         * The queue may still own the last retained writer. Waiting for its
         * existing signal avoids issuing a new empty list and fence.
         */
        if (frame.passes_.empty() && frame.skia_.empty() && frame.HasRetainedOutput() &&
            frame.targets_[frame.output_target_].initialized_) {
            if (profile) {
                *profile             = {};
                profile->prepare_ms_ = OffscreenCompletionProfile::Lap(start);
            }
            stream_.Drain();
            if (profile) {
                profile->wait_ms_ = OffscreenCompletionProfile::Lap(start);
            }
            return;
        }
        const auto value = Record(
            frame,
            [&](D3D::FrameSlot& slot) {
                if (profile) {
                    profile->prepare_ms_ = OffscreenCompletionProfile::Lap(start);
                }
                static_cast<void>(encoder_.Record(frame, slot, images, true));
            },
            profile,
            &start);
        const auto gpu = stream_.Wait(value);
        if (profile) {
            profile->wait_ms_       = OffscreenCompletionProfile::Lap(start);
            profile->gpu_render_ms_ = gpu;
        }
    }

    /**
     * @brief Transfer the finished RGBA8 image to tightly packed CPU rows on explicit request.
     * @param frame Scene and composition passes for the captured image.
     * @param profile Optional timing measurements.
     * @return Owned top-down premultiplied RGBA8 image.
     */
    [[nodiscard]] Image Readback(const Frame& frame, ReadbackProfile* profile) override {
        using Clock = ReadbackProfile::Clock;

        const auto                         start = profile ? Clock::now() : Clock::time_point{};
        const auto                         size  = frame.OutputSize();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        D3D::ComPtr<ID3D12Resource>        pixels;
        const auto        value     = Submit(frame, [&](D3D::FrameSlot& slot, D3D::Target& output) {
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
            if (profile) {
                stream_.MarkReadbackStart();
            }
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
        const auto        submitted = profile ? Clock::now() : Clock::time_point{};
        const auto        gpu       = stream_.Wait(value);
        const auto        rowBytes  = std::size_t(size.width_) * 4;
        Image             result{size, std::vector<std::uint8_t>(rowBytes * size.height_)};
        const D3D12_RANGE readRange{
            0, layout.Footprint.RowPitch * std::size_t(size.height_ - 1) + rowBytes};
        void* mapped{};
        D3D::Check(pixels->Map(0, &readRange, &mapped), "map captured image");
        const bool bottomUp = frame.targets_[frame.output_target_].bottom_up_readback_;
        for (int y = 0; y < size.height_; ++y) {
            const auto sourceRow = bottomUp ? size.height_ - 1 - y : y;
            std::memcpy(
                result.pixels_.data() + y * rowBytes,
                static_cast<const std::byte*>(mapped) + sourceRow * layout.Footprint.RowPitch,
                rowBytes);
        }
        const D3D12_RANGE noWrite{0, 0};
        pixels->Unmap(0, &noWrite);
        if (profile) {
            profile->encode_ms_ =
                std::chrono::duration<double, std::milli>(submitted - start).count();
            profile->gpu_render_ms_ = gpu;
            profile->complete_ms_   = ReadbackProfile::Elapsed(submitted);
        }
        return result;
    }

private:

    /**
     * @brief Queue composition and return an external image in its original access state.
     * @param frame Shared compositor plan.
     * @param destination Swap-chain buffer or host-owned image on this queue's device.
     * @param shape Native flags and format used to select a compatible render-target view.
     * @param state Incoming and outgoing D3D12 access state.
     * @param lease Optional host owner to keep alive with the native resource until completion.
     */
    void SubmitOutput(
        const Frame&                       frame,
        ID3D12Resource*                    destination,
        const D3D12_RESOURCE_DESC&         shape,
        D3D12_RESOURCE_STATES              state,
        const std::shared_ptr<const void>& lease = {}) {
        const auto  format = OutputFormat(shape.Format);
        const auto& output = frame.targets_[frame.output_target_];
        const bool  bgra   = format == DXGI_FORMAT_B8G8R8A8_UNORM;
        const bool  writable =
            (shape.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0 &&
            (shape.Format == format || shape.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ||
             shape.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS);

        /*
         * Keep the established RGBA sample layout on multisampled frames. Copies
         * within the graph also require that both participating textures retain their
         * original format. Other transient outputs can render straight into BGRA.
         */
        const bool direct = (writable || bgra) && !frame.HasRetainedOutput() && !output.hdr_ &&
                            !output.transmission_backdrop_ &&
                            (!bgra || (output.samples_ == 1 &&
                                       std::ranges::none_of(frame.passes_, [&](const auto& entry) {
                                           const auto* copy = std::get_if<CopyColorPass>(&entry);
                                           return copy && (copy->source_ == frame.output_target_ ||
                                                           copy->target_ == frame.output_target_);
                                       })));
        const bool exportColor = bgra && !direct;
        const auto images      = Admit(frame, direct ? format : DXGI_FORMAT_UNKNOWN, exportColor);
        Record(frame, [&](D3D::FrameSlot& slot) {
            slot.host_lease_ = lease;
            if (!direct && !exportColor) {
                auto* color = encoder_.Record(frame, slot, images, true);
                CopyOutput(slot, *color, destination, state);
                return;
            }

            /*
             * A writable host image supplies the final color. Copy-only and typed sRGB
             * images use a reusable linear BGRA staging target with matching byte order.
             */
            auto* const device = stream_.device_.Get();
            auto& cached = writable ? output_attachments_[frame.output_target_ != 0] : bgra_output_;
            const auto samples     = direct ? output.samples_ : 1u;
            const bool sampleDepth = direct && output.sample_depth_;
            if (!cached || cached->size_ != output.size_ || cached->format_ != format ||
                cached->requested_samples_ != samples || cached->sample_depth_ != sampleDepth) {
                if (writable) {
                    cached.emplace(device, output.size_, samples, sampleDepth, format);
                } else {
                    cached.emplace(device, output.size_, format, samples, 1u, sampleDepth);
                }
            }
            auto&       attachment = *cached;
            auto* const list       = slot.list_.Get();

            /*
             * Lease both the imported and internal allocations through their fence.
             * Only imported color is unbound so the renderer does not retain host memory.
             */
            if (writable) {
                attachment.BindOutputColor(device, destination);
                D3D::Transition(list, destination, state, D3D12_RESOURCE_STATE_COMMON);
            }
            const XOS::Common::ScopeExit unbind([&]() noexcept {
                if (writable) {
                    attachment.color_.Reset();
                }
            });
            slot.references_.emplace_back(attachment.color_);

            /*
             * Retained View color remains in the graph's RGBA texture. Convert its
             * channel layout with one typed output draw, without sampling an sRGB view.
             */
            if (direct) {
                static_cast<void>(encoder_.Record(frame, slot, images, true, &attachment));
            } else {
                auto* color = encoder_.Record(frame, slot, images, true);
                encoder_.TransferOutput(*color, attachment);
            }
            if (writable) {
                D3D::Transition(list, destination, D3D12_RESOURCE_STATE_COMMON, state);
            } else {
                CopyOutput(slot, attachment, destination, state);
            }
        });
    }

    /**
     * @brief Record the graph and any final GPU-only transfer as one asynchronous submission.
     * @param frame Shared compositor plan.
     * @param finish Optional output operation before the list closes.
     * @return Fence tracking this direct-queue submission.
     */
    template <class Finish>
    UINT64 Submit(const Frame& frame, const Finish& finish) {
        const auto images = Admit(frame);
        return Record(frame, [&](D3D::FrameSlot& slot) {
            auto* output = encoder_.Record(frame, slot, images, true);
            finish(slot, *output);
        });
    }

    /**
     * @brief Reject unsupported or malformed stages before touching retained GPU images.
     * @param frame Submission to check and prepare.
     * @param outputFormat Typed native override for the terminal transient target, if any.
     * @param exportColor Whether the output path samples the graph color in an additional draw.
     * @return Required number of image descriptors.
     */
    UINT Admit(
        const Frame& frame,
        DXGI_FORMAT  outputFormat = DXGI_FORMAT_UNKNOWN,
        bool         exportColor  = false) {
        try {
            return encoder_.CheckPlan(frame, outputFormat, exportColor);
        } catch (...) {
            may_have_failed_writes_ = false;
            throw;
        }
    }

    /**
     * @brief Scope one recording transaction and discard unsubmitted uploads on failure.
     * @param frame Plan owning the Skia callbacks and targets for this submission.
     * @param encode Writes all ordered native commands for this frame.
     * @param profile Optional breakdown of encoding and submission, including any Skia painting.
     * @param start Host timestamp at the beginning of encoding when profiling is requested.
     * @return Completion fence of the successfully queued recording.
     */
    template <class Encode>
    UINT64 Record(
        [[maybe_unused]] const Frame&       frame,
        const Encode&                       encode,
        OffscreenCompletionProfile*         profile = nullptr,
        ReadbackProfile::Clock::time_point* start   = nullptr) {
        auto& slot       = stream_.Begin();
        bool  sharedWork = false;
        try {
#if defined(NXR_RENDER_HAS_D3D12_SKIA)
            /*
             * A static HUD may go many frames without repainting. Give Ganesh a
             * chance to recycle completed command lists before clearing old targets.
             */
            if (skia_) {
                skia_->CollectCompleted();
            }
#endif
            encode(slot);
#if defined(NXR_RENDER_HAS_D3D12_SKIA)
            /*
             * Prepare the compositor first so native validation errors precede any
             * Ganesh writes. Queue ordering then places Skia before every texture read.
             */
            if (!frame.skia_.empty()) {
                if (!skia_) {
                    skia_.emplace(stream_);
                }
                sharedWork = true;
                encoder_.PaintSkiaLayers(frame, *skia_);
            }
#endif
            if (profile) {
                profile->encode_ms_ = OffscreenCompletionProfile::Lap(*start);
            }
            const auto value = stream_.Submit();
            if (profile) {
                profile->submit_ms_ = OffscreenCompletionProfile::Lap(*start);
            }
            return value;
        } catch (...) {
            stream_.Cancel(sharedWork);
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
        const bool compatible = !hdr && OutputFormat(shape.Format) != DXGI_FORMAT_UNKNOWN;
        if (shape.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || !compatible ||
            shape.Width != UINT64(size.width_) || shape.Height != UINT(size.height_) ||
            shape.MipLevels != 1 || shape.DepthOrArraySize != 1 || shape.SampleDesc.Count != 1) {
            throw std::invalid_argument(
                "D3D12 output requires a matching resolved RGBA8 or BGRA8 texture");
        }
    }

    /**
     * @brief Copy resolved color and restore the caller's destination state.
     * @param slot Native command list and its lifetime leases.
     * @param output Resolved frame color.
     * @param destination Swap-chain buffer or host image.
     * @param state Handoff and final access state of the native destination.
     */
    static void CopyOutput(
        D3D::FrameSlot&       slot,
        D3D::Target&          output,
        ID3D12Resource*       destination,
        D3D12_RESOURCE_STATES state) {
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
    D3D::Stream stream_;
#if defined(NXR_RENDER_HAS_D3D12_SKIA)
    /**
     * @brief Renderer-owned Ganesh context, destroyed after the encoder's retained wrappers.
     */
    std::optional<D3D::SkiaContext> skia_;
#endif
    D3D::Encoder encoder_;
    /**
     * @brief Reuse terminal compositor and scene attachments without retaining host color.
     */
    std::array<std::optional<D3D::Target>, 2> output_attachments_;
    /**
     * @brief Reusable typed BGRA8 color for host allocations that require a byte copy.
     */
    std::optional<D3D::Target>   bgra_output_;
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
