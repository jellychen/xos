/**
 * @file samba.cc
 * @brief Checks the animated Michelle asset after the embedded view has been composited by Skia.
 */

#include "viewport.h"

#include "../../../samples/samba/scene.h"
#include "../../../../components/ui/view/controller/ext/nerion-view.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/encode/SkPngEncoder.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <vector>

/**
 * @brief Invalidate the embedded scene for each pose and sample only the verification frames.
 * @param surface Final host GPU surface used by the UI test.
 * @param model Three.js Michelle GLB. An empty path omits the optional asset workload.
 */
void VerifySambaViewport(SkSurface& surface, const std::filesystem::path& model) {
    if (model.empty()) {
        return;
    }
    using namespace XOS;
    /*
     * Reference captures use the same aspect, resolution and color space on every host.
     * Leave the small regression surface in place when no images were requested.
     */
    const char*      directory = std::getenv("NXR_SAMBA_CAPTURE_DIR");
    sk_sp<SkSurface> capture;
    if (directory && *directory) {
        std::filesystem::create_directories(directory);
        capture = surface.makeSurface(surface.imageInfo().makeWH(960, 800));
        if (!capture) {
            throw std::runtime_error("Could not create the Samba UI comparison surface");
        }
    }
    SkSurface&             target = capture ? *capture : surface;
    auto                   scene  = std::make_shared<Nerion::Scene>();
    Nerion::AnimationMixer mixer;
    auto                   camera = std::make_shared<Nerion::PerspectiveCamera>(
        Nerion::sample::ConfigureSamba(*scene, mixer, model));
    auto         view = std::make_shared<UI::NerionView>();
    const SkSize size = SkSize::Make(target.width(), target.height());
    view->SetSize(size);
    view->SetScene(scene, camera);
    view->Layout(size);

    /*
     * Read the destination after UI composition to detect a stale or missing borrowed texture.
     * Intermediate animation frames never need a readback.
     */
    const auto paint = [&](double time) {
        mixer.SetTime(time);
        view->Invalidate();
        target.getCanvas()->clear(SK_ColorTRANSPARENT);
        view->Paint(*target.getCanvas());
        if (!view->GetLastError().empty()) {
            throw std::runtime_error(view->GetLastError());
        }
    };
    const auto read = [&](const char* file) {
        SkBitmap pixels;
        pixels.allocN32Pixels(target.width(), target.height());
        if (!target.readPixels(pixels, 0, 0)) {
            throw std::runtime_error("Could not read the final Samba UI target");
        }
        if (capture && file) {
            const auto    name = std::filesystem::path(directory) / file;
            const auto    utf8 = name.u8string();
            SkFILEWStream stream(reinterpret_cast<const char*>(utf8.c_str()));
            if (!stream.isValid() || !SkPngEncoder::Encode(&stream, pixels.pixmap(), {})) {
                throw std::runtime_error("Failed to export Samba UI comparison frame");
            }
        }
        return pixels;
    };

    /*
     * Arbitrary intervening updates must not alter the result of seeking back to the same pose.
     */
    std::vector<SkColor> first;
    for (int sample = 0; sample <= 60; ++sample) {
        paint(sample == 60 ? 0.25 : 0.25 + sample / 30.0);
        if (sample != 0 && sample != 30 && sample != 60) {
            continue;
        }
        const auto pixels =
            read(sample == 0 ? "pose-0.png" : sample == 30 ? "pose-1.png" : nullptr);
        std::vector<SkColor> colors;
        colors.reserve(static_cast<std::size_t>(pixels.width()) * pixels.height());
        for (int y = 0; y < pixels.height(); ++y) {
            for (int x = 0; x < pixels.width(); ++x) {
                colors.push_back(pixels.getColor(x, y));
            }
        }
        if (sample == 0) {
            auto visible = std::ranges::count_if(colors, [](SkColor color) {
                return SkColorGetA(color) > 128 && SkColorGetR(color) > 32;
            });
            if (visible < 40) {
                throw std::runtime_error("The Samba character is missing from the embedded view");
            }
            first = std::move(colors);
        } else {
            std::size_t changed = 0;
            for (std::size_t index = 0; index < colors.size(); ++index) {
                changed += first[index] != colors[index];
            }
            if ((sample == 30 && changed < 40) || (sample == 60 && changed != 0)) {
                throw std::runtime_error("Embedded Samba pose did not advance or repeat correctly");
            }
        }
    }

    /*
     * Only the environment changes here. A retained image or a stale lighting uniform
     * would leave this control frame identical to the first capture.
     */
    if (capture) {
        scene->environment_intensity_ = 0;
        paint(0.25);
        read("ibl-off.png");
    }
}
