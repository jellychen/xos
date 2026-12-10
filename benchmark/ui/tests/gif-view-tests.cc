/**
 * @file gif-view-tests.cc
 * @brief Checks GIF input ownership, frame disposal and native playback.
 */

#include "ui/platform/application.h"
#include "ui/builder/layout-builder.h"
#include "ui/view/views.h"
#include "common/files/tempfile/tempfile.h"
#include "common/files/util.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <chrono>
#include <iostream>

namespace XOS::UI {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Four frames with a source loop, restore-previous and restore-background disposal.
 * @details This is the original fixture also installed with the component gallery.
 */
constexpr std::uint8_t kGif[]{
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x04, 0x00, 0x04, 0x00, 0x81, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x21, 0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53,
    0x43, 0x41, 0x50, 0x45, 0x32, 0x2e, 0x30, 0x03, 0x01, 0x01, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x05,
    0x05, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x04, 0x00, 0x00, 0x02, 0x0d,
    0x0c, 0xc3, 0x30, 0x0c, 0xc3, 0x30, 0x0c, 0xc3, 0x30, 0x0c, 0xc3, 0x30, 0x05, 0x00, 0x21, 0xf9,
    0x04, 0x0d, 0x08, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00,
    0x02, 0x04, 0x14, 0x45, 0x51, 0x05, 0x00, 0x21, 0xf9, 0x04, 0x09, 0x0c, 0x00, 0x00, 0x00, 0x2c,
    0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x02, 0x04, 0x1c, 0xc7, 0x71, 0x05, 0x00,
    0x21, 0xf9, 0x04, 0x05, 0x0a, 0x00, 0x00, 0x00, 0x2c, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02,
    0x00, 0x00, 0x02, 0x04, 0x14, 0x45, 0x51, 0x05, 0x00, 0x3b,
};

}

/**
 * @brief Compare decoded pixel colors on CPU or on the destination's device.
 * @param destination Optional target device for surface allocation.
 * @return True when both inputs and frame composition are correct.
 */
bool CheckGifView(SkCanvas* destination) {
    GifView view;
    view.SetAutoplay(false);
    auto bytes = std::vector<std::uint8_t>(std::begin(kGif), std::end(kGif));
    if (!view.LoadMemory(bytes) || view.GetFrameCount() != 4 || view.GetDuration() != 350ms ||
        view.GetState() != GifView::State::STOPPED) {
        std::cerr << "GIF memory load or frame metadata failed.\n";
        return false;
    }
    bytes.clear();
    bytes.shrink_to_fit();
    const auto info    = SkImageInfo::MakeN32Premul(4, 4);
    const auto surface = destination ? destination->makeSurface(info) : SkSurfaces::Raster(info);
    if (!surface) {
        return false;
    }
    view.Layout(SkSize::Make(4, 4));
    const auto check = [&](std::chrono::milliseconds time,
                           int                       frame,
                           SkColor                   topLeft,
                           SkColor                   topRight,
                           SkColor                   bottomRight) {
        if (!view.Seek(time) || view.GetCurrentFrame() != frame || view.GetPosition() != time) {
            std::cerr << "Could not seek to GIF frame " << frame << ".\n";
            return false;
        }
        auto& canvas = *surface->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        view.Paint(canvas);
        std::uint32_t  image[16]{};
        const SkPixmap pixels(info, image, info.minRowBytes());
        const bool valid = surface->readPixels(pixels, 0, 0) && pixels.getColor(0, 0) == topLeft &&
                           pixels.getColor(3, 0) == topRight &&
                           pixels.getColor(3, 3) == bottomRight;
        if (!valid) {
            std::cerr << "Incorrect composed GIF pixels in frame " << frame << ".\n";
        }
        return valid;
    };
    if (!check(0ms, 0, SK_ColorRED, SK_ColorRED, SK_ColorRED) ||
        !check(50ms, 1, SK_ColorGREEN, SK_ColorRED, SK_ColorRED) ||
        !check(130ms, 2, SK_ColorRED, SK_ColorRED, SK_ColorBLUE) ||
        !check(350ms, 3, SK_ColorRED, SK_ColorGREEN, SK_ColorTRANSPARENT) ||
        !check(50ms, 1, SK_ColorGREEN, SK_ColorRED, SK_ColorRED) ||
        view.LoadMemory(std::span(kGif).first(24)) || view.GetCurrentFrame() != 1 || !view.Play()) {
        return false;
    }
    view.Pause();
    if (view.GetState() != GifView::State::PAUSED || !view.Stop() || view.GetCurrentFrame() != 0) {
        return false;
    }
    // Retain the GIF header and first frame, then terminate it as a still image.
    std::vector<std::uint8_t> still(std::begin(kGif), std::begin(kGif) + 78);
    still.push_back(0x3b);
    view.SetAutoplay(true);
    if (!view.LoadData(SkData::MakeWithCopy(still.data(), still.size())) ||
        view.GetFrameCount() != 1 || view.GetState() != GifView::State::STOPPED || view.Play()) {
        std::cerr << "A one-frame GIF must display without starting a playback loop.\n";
        return false;
    }
    if (destination) {
        return true;
    }

    const auto folder = Common::TempFile::TemporaryDirectory({});
    if (!folder) {
        return false;
    }
    const auto file = folder.GetValue().Path() / std::filesystem::path(u8"动画.gif");
    view.SetAutoplay(false);
    if (!Common::WriteFileAtomically(file, kGif) || !view.LoadFile(file) ||
        view.GetDuration() != 350ms || view.GetState() != GifView::State::STOPPED) {
        return false;
    }
    std::string error;
    const auto  xml = std::dynamic_pointer_cast<GifView>(BuildLayoutXml(
        R"(<GifView src="动画.gif" autoplay="false" loop="false" object-fit="cover" />)",
        {.directory_ = folder.GetValue().Path()},
        error));
    if (!xml) {
        std::cerr << error << '\n';
    }
    return xml && xml->GetFrameCount() == 4 && xml->GetState() == GifView::State::STOPPED;
}

/**
 * @brief Let the current desktop's native repaint loop drive an offline GIF to completion.
 * @param kind Desktop backend selected for the release check.
 * @return True when rendering advances through the encoded repeat and finishes once.
 */
bool CheckNativeGifView(BackendKind kind) {
    const auto app = Application::Create(kind);
    if (!app) {
        return false;
    }
    const auto window = app->OpenWindow(
        {.title_       = "GIF playback check",
         .width_       = 240,
         .height_      = 180,
         .render_mode_ = RenderMode::CPU});
    auto view = std::make_shared<GifView>();
    if (!window || !view->LoadMemory(kGif)) {
        return false;
    }
    int finished = 0;
    view->AddEventListener("finished", EventPhase::TARGET, [&](ViewEvent&) { ++finished; });
    const auto host = ElementHost::Attach(window, view);
    if (!host) {
        return false;
    }
    int  last      = 0;
    bool wrapped   = false;
    bool submitted = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        const auto index = view->GetCurrentFrame();
        wrapped |= last > index;
        submitted |= frame.render_mode_ == RenderMode::CPU && index > 0;
        last = index;
    });
    const auto deadline = Window::Clock::now() + 5s;
    while (finished == 0 && Window::Clock::now() < deadline && app->Pump(15ms)) {
    }
    const bool passed = finished == 1 && wrapped && submitted &&
                        view->GetState() == GifView::State::FINISHED &&
                        view->GetCurrentFrame() == 3;
    if (!passed) {
        std::cerr << "GIF playback did not finish a repeated sequence on native redraws.\n";
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    app->Pump(0ms);
    return passed;
}

}
