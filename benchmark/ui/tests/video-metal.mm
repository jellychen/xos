/**
 * @file video-metal.mm
 * @brief Checks GPU sampling and device changes using the production Metal video bridge.
 */

#include "../../../components/ui/backend/platform/macos/video/metal-video-importer.h"
#include "../../../components/ui/view/controller/basic/video-view.h"

#include "../../../components/ui/renderer/paint-device-transform.h"
#include "../../../components/ui/renderer/video/video-presenter.h"
#include "../../../components/av/video/video-reader.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPicture.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendContext.h"
#include "include/gpu/ganesh/mtl/GrMtlDirectContext.h"

#include <stdexcept>
#include <thread>
#include <vector>

namespace {
/** @brief Simulate a single busy fence on a real GPU, without changing its device identity. */
class BusyImporter final : public XOS::UI::Detail::VideoImporter {
public:

    using VideoImporter::VideoImporter;

    sk_sp<SkImage> Import(const std::shared_ptr<const XOS::AV::VideoSurface>&, const SkYUVAInfo&)
        override {
        busy_ = true;
        return {};
    }
};
}  // namespace

/**
 * @brief Submit recorded video after destroying the reader, then check every texture retires.
 * @param path H.264 clip containing red and blue pictures.
 */
void CheckMetalRetirement(const std::filesystem::path& path) {
    @autoreleasepool {
        using namespace XOS::UI;
        using namespace std::chrono_literals;
        auto device = MTLCreateSystemDefaultDevice();
        auto queue  = [device newCommandQueue];
        if (!queue) {
            throw std::runtime_error("Cannot create Metal queue");
        }
        GrMtlBackendContext native;
        native.fDevice.retain((__bridge const void*)device);
        native.fQueue.retain((__bridge const void*)queue);
        auto context = GrDirectContexts::MakeMetal(native);
        if (!context) {
            throw std::runtime_error("Cannot create Metal context");
        }
        auto target = SkSurfaces::RenderTarget(
            context.get(), skgpu::Budgeted::kNo, SkImageInfo::MakeN32Premul(128, 64));
        if (!target) {
            throw std::runtime_error("Cannot create delayed video target");
        }
        std::vector<std::weak_ptr<const XOS::AV::VideoSurface>> retained;
        SkPictureRecorder                                       recorder;
        auto* recording = recorder.beginRecording(128, 64);
        {
            Detail::MetalVideoImporter importer(*context, device);
            auto                       opened = XOS::AV::VideoReader::Open(
                path,
                {.acceleration_ = XOS::AV::Acceleration::REQUIRED,
                                       .output_       = XOS::AV::FrameOutput::PRESENTATION});
            if (!opened) {
                throw std::runtime_error(opened.GetError().message_);
            }
            Detail::VideoPresenter presenter;
            VideoPlaybackStatus    status;
            for (int i = 0; i < 2; ++i) {
                auto frame = opened.GetValue()->FrameAt(i ? 1300ms : 200ms);
                if (!frame || !frame.GetValue() || !frame.GetValue()->surface_) {
                    throw std::runtime_error("Missing delayed video picture");
                }
                retained.emplace_back(frame.GetValue()->surface_);
                presenter.SetFrame(frame.GetValue());
                auto image = presenter.Image(*target->getCanvas(), status);
                if (!image ||
                    status.presentation_ != VideoPlaybackStatus::Presentation::SHARED_TEXTURE) {
                    throw std::runtime_error("Could not retain a shared texture");
                }
                recording->drawImage(image.GetValue(), i * 64, 0);
            }
        }
        auto picture = recorder.finishRecordingAsPicture();
        for (const auto& frame : retained) {
            if (frame.expired()) {
                throw std::runtime_error("Decoder surface released before picture playback");
            }
        }
        target->getCanvas()->drawPicture(picture);
        picture.reset();
        context->flushAndSubmit();
        SkBitmap pixels;
        pixels.allocN32Pixels(128, 64);
        if (!target->readPixels(pixels, 0, 0) || SkColorGetR(pixels.getColor(32, 32)) < 130 ||
            SkColorGetB(pixels.getColor(96, 32)) < 130) {
            throw std::runtime_error("Retired decoder changed a delayed frame");
        }
        target.reset();
        context->flushAndSubmit(GrSyncCpu::kYes);
        context->releaseResourcesAndAbandonContext();
        for (const auto& frame : retained) {
            if (!frame.expired()) {
                throw std::runtime_error("Abandoned device kept a decoder surface alive");
            }
        }
    }
}

/**
 * @brief Draw a retained frame twice and check the color on a real Metal render target.
 * @param view View prepared by the transport test.
 * @param blue Whether the source position is in the blue half of the test clip.
 * @param expected Actual storage path required for this paint.
 * @param enableImport Register the platform importer on this device.
 */
void CheckMetalVideo(
    XOS::UI::VideoView&                        view,
    bool                                       blue,
    XOS::UI::VideoPlaybackStatus::Presentation expected,
    bool                                       enableImport) {
    @autoreleasepool {
        using namespace XOS::UI;
        auto device = MTLCreateSystemDefaultDevice();
        auto queue  = [device newCommandQueue];
        if (!queue) {
            throw std::runtime_error("Metal device unavailable");
        }
        GrMtlBackendContext native;
        native.fDevice.retain((__bridge const void*)device);
        native.fQueue.retain((__bridge const void*)queue);
        auto context = GrDirectContexts::MakeMetal(native);
        if (!context) {
            throw std::runtime_error("Could not initialize Ganesh Metal");
        }
        std::optional<Detail::MetalVideoImporter> importer;
        if (enableImport) {
            importer.emplace(*context, device);
        }
        auto surface = SkSurfaces::RenderTarget(
            context.get(), skgpu::Budgeted::kNo, SkImageInfo::MakeN32Premul(128, 96));
        if (!surface) {
            throw std::runtime_error("Could not allocate video render target");
        }
        view.Layout({128, 96});
        using Path = VideoPlaybackStatus::Presentation;
        if (expected == Path::SHARED_TEXTURE) {
            const auto before = view.Status().position_;
            {
                BusyImporter busy(*context);
                view.Paint(*surface->getCanvas());
                if (view.Status().presentation_ != Path::NONE) {
                    throw std::runtime_error("Busy GPU caused an immediate upload");
                }
            }
            // Returning from a CPU-only destination may require re-export on the decoder worker.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            do {
                static_cast<void>(view.PollPlayback());
                view.Paint(*surface->getCanvas());
                if (view.Status().presentation_ != Path::NONE) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            } while (std::chrono::steady_clock::now() < deadline);
            if (view.Status().presentation_ != Path::SHARED_TEXTURE ||
                view.Status().position_ != before) {
                throw std::runtime_error("GPU recovery failed to re-import the paused picture");
            }
        }
        for (int pass = 0; pass < 2; ++pass) {
            surface->getCanvas()->clear(SK_ColorGREEN);
            if (pass == 0) {
                SkPictureRecorder recorder;
                auto*             recording = recorder.beginRecording(128, 96);
                {
                    Detail::PaintDeviceTransform target(
                        *recording, SkMatrix::I(), *surface->getCanvas());
                    view.Paint(*recording);
                }
                surface->getCanvas()->drawPicture(recorder.finishRecordingAsPicture());
            } else {
                view.Paint(*surface->getCanvas());
            }
            if (view.Status().presentation_ != expected) {
                throw std::runtime_error(
                    "Unexpected Metal presentation path " +
                    std::to_string(static_cast<int>(view.Status().presentation_)) + ", expected " +
                    std::to_string(static_cast<int>(expected)));
            }
            if (expected == Path::NONE) {
                // The caller checks for strict failure or a queued software decoder retry.
                return;
            }
            SkBitmap sample;
            sample.allocN32Pixels(1, 1);
            if (!surface->readPixels(sample, 64, 48)) {
                throw std::runtime_error("Cannot read Metal target");
            }
            const auto pixel = sample.getColor(0, 0);
            if (!(blue ? SkColorGetB(pixel) > 130 && SkColorGetR(pixel) < 70
                       : SkColorGetR(pixel) > 130 && SkColorGetB(pixel) < 70)) {
                throw std::runtime_error(
                    std::string("Unexpected Metal video color, expected ") +
                    (blue ? "blue" : "red") + ", got RGB " + std::to_string(SkColorGetR(pixel)) +
                    "," + std::to_string(SkColorGetG(pixel)) + "," +
                    std::to_string(SkColorGetB(pixel)));
            }
        }
        context->releaseResourcesAndAbandonContext();
    }
}
