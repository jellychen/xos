/**
 * @file skia-device.h
 * @brief Test-only Skia Graphite reference queue and synchronous readback.
 */

#ifndef XOS_PICASSO_BENCHMARK_XPU_SKIA_DEVICE_H
#define XOS_PICASSO_BENCHMARK_XPU_SKIA_DEVICE_H

#include <memory>
#include <stdexcept>
#include <vector>

#include <dawn/dawn_proc.h>
#include <dawn/native/DawnNative.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkSurface.h>
#include <include/gpu/graphite/Context.h>
#include <include/gpu/graphite/ContextOptions.h>
#include <include/gpu/graphite/Recorder.h>
#include <include/gpu/graphite/Recording.h>
#include <include/gpu/graphite/Surface.h>
#include <include/gpu/graphite/dawn/DawnBackendContext.h>

namespace XOS::Picasso::Benchmark {

namespace Graphite = skgpu::graphite;

/**
 * @brief Use production GPU checks in optimized benchmarks.
 * @param condition Expected invariant.
 * @throws std::runtime_error On a failed setup or submission.
 */
inline void Require(bool condition) {
    if (!condition) {
        throw std::runtime_error("Graphite setup, submission or readback failed");
    }
}

/**
 * @brief Own a single Skia GPU reference surface independent of the tested device.
 */
class SkiaDevice {
public:

    /**
     * @brief Create the Metal reference target using the test SDK.
     * @param width Positive pixel width.
     * @param height Positive pixel height.
     * @throws std::runtime_error When hardware setup fails.
     */
    SkiaDevice(int width, int height) {
        /*
         * Use the native dispatch only in this benchmark executable.
         */
        const auto procs = dawn::native::GetProcs();
        dawnProcSetProcs(&procs);
        constexpr auto           kWait = wgpu::InstanceFeatureName::TimedWaitAny;
        wgpu::InstanceDescriptor instance;
        instance.requiredFeatureCount = 1;
        instance.requiredFeatures     = &kWait;
        native_                       = std::make_unique<dawn::native::Instance>(&instance);

        /*
         * Graphite uses native buffer mapping and optional dual-source blending.
         */
        constexpr const char*       kToggles[] = {"allow_unsafe_apis"};
        wgpu::DawnTogglesDescriptor toggle;
        toggle.enabledToggleCount = 1;
        toggle.enabledToggles     = kToggles;
        wgpu::RequestAdapterOptions request;
        request.backendType = wgpu::BackendType::Metal;
        request.nextInChain = &toggle;
        const auto adapters = native_->EnumerateAdapters(&request);
        Require(!adapters.empty());
        wgpu::Adapter                  adapter(adapters.front().Get());
        std::vector<wgpu::FeatureName> features;
        using Feature = wgpu::FeatureName;
        for (auto feature :
             {Feature::MSAARenderToSingleSampled,
              Feature::TransientAttachments,
              Feature::DualSourceBlending,
              Feature::BufferMapExtendedUsages,
              Feature::DawnLoadResolveTexture,
              Feature::DawnPartialLoadResolveTexture,
              Feature::R8UnormStorage}) {
            if (adapter.HasFeature(feature)) {
                features.push_back(feature);
            }
        }
        wgpu::DeviceDescriptor device;
        device.nextInChain          = &toggle;
        device.requiredFeatures     = features.data();
        device.requiredFeatureCount = features.size();
        Graphite::DawnBackendContext backend;
        backend.fInstance = wgpu::Instance(native_->Get());
        backend.fDevice   = adapter.CreateDevice(&device);
        Require(bool(backend.fDevice));
        backend.fQueue = backend.fDevice.GetQueue();
        context_       = Graphite::ContextFactory::MakeDawn(backend, {});
        Require(bool(context_));
        recorder_ = context_->makeRecorder();
        Require(bool(recorder_));
        surface_ = SkSurfaces::RenderTarget(
            recorder_.get(),
            SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
        Require(bool(surface_));
    }

    /**
     * @brief Borrow the device surface to create matching filtered source targets.
     * @return Graphite surface owned by this queue.
     */
    SkSurface& Surface() {
        return *surface_;
    }

    /**
     * @brief Borrow the comparison canvas.
     * @return Recorder-bound surface canvas.
     */
    SkCanvas& Target() {
        return *surface_->getCanvas();
    }

    /**
     * @brief Submit a recording without waiting for queue completion.
     * @throws std::runtime_error On driver failure.
     */
    void Flush() {
        auto                          recording = recorder_->snap();
        Graphite::InsertRecordingInfo info;
        info.fRecording = recording.get();
        Require(recording && context_->insertRecording(info) && context_->submit());
    }

    /**
     * @brief Wait for previously submitted commands.
     * @throws std::runtime_error On driver failure.
     */
    void Wait() {
        Graphite::SubmitInfo info;
        info.fSync = Graphite::SyncToCpu::kYes;
        Require(context_->submit(info));
    }

    /**
     * @brief Finish drawing and synchronize a native premultiplied pixel copy.
     * @return Owned rows with the stride reported by Graphite.
     * @throws std::runtime_error If submission or readback fails.
     */
    [[nodiscard]] std::unique_ptr<const SkImage::AsyncReadResult> Read() {
        /*
         * The callback owns its result until the synchronized comparison finishes.
         */
        using Result = std::unique_ptr<const SkImage::AsyncReadResult>;
        Result result;
        context_->asyncRescaleAndReadPixels(
            surface_.get(),
            surface_->imageInfo(),
            surface_->imageInfo().bounds(),
            SkImage::RescaleGamma::kSrc,
            SkImage::RescaleMode::kNearest,
            /**
             * @brief Transfer the native readback into the waiting caller.
             * @details The destination points to a Result that survives the synchronous wait.
             * The source owns the returned rows or is null when the read failed.
             */
            [](void* destination, Result source) {
                *static_cast<Result*>(destination) = std::move(source);
            },
            &result);
        Wait();
        Require(bool(result));
        return result;
    }

private:

    /**
     * @brief Test adapter instance retained until all Graphite resources are released.
     */
    std::unique_ptr<dawn::native::Instance> native_;
    /**
     * @brief Device queue and synchronization owner.
     */
    std::unique_ptr<Graphite::Context> context_;
    /**
     * @brief Recorder shared by the comparison surface and its intermediate images.
     */
    std::unique_ptr<Graphite::Recorder> recorder_;
    /**
     * @brief Premultiplied BGRA target for the current comparison.
     */
    sk_sp<SkSurface> surface_;
};

}

#endif
