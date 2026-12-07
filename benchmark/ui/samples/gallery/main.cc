/**
 * @file main.cc
 * @brief Opens the native workbench or verifies its component examples.
 */

#include "catalog.h"
#include "gallery.h"
#include "../design/png-proof.h"

#include "ui/platform/application.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <utility>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Build the workbench and run it on the requested desktop backend.
 * @param argc Number of process arguments.
 * @param argv Process arguments.
 * @return Zero after a successful verification, PNG export or native session.
 */
int Run(int argc, char** argv) {
    using namespace std::chrono_literals;
    auto                  backend = BackendKind::AUTOMATIC;
    auto                  mode    = RenderMode::GPU;
    bool                  smoke   = false;
    bool                  check   = false;
    std::string_view      component;
    std::filesystem::path png;
    for (int index = 1; index < argc; ++index) {
        const std::string_view flag(argv[index]);
        if (flag == "--smoke") {
            smoke = true;
        } else if (flag == "--check") {
            check = true;
        } else if (flag == "--x11") {
            backend = BackendKind::X11;
        } else if (flag == "--wayland") {
            backend = BackendKind::WAYLAND;
        } else if (flag == "--cpu") {
            mode = RenderMode::CPU;
        } else if (flag == "--png" && index + 1 < argc) {
            png = argv[++index];
        } else if (flag == "--component" && index + 1 < argc) {
            component = argv[++index];
        } else {
            std::cerr << "Usage: ui_gallery [--x11|--wayland] [--cpu] [--component NAME] "
                         "[--smoke|--check|--png FILE]\n";
            return 1;
        }
    }

    Gallery     gallery;
    std::string error;
    if (!gallery.Load(NXR_UI_GALLERY_DIRECTORY, error) || (check && !gallery.Check(error))) {
        std::cerr << error << '\n';
        return 1;
    }
    if (check) {
        std::cout << GetGalleryCatalog().size() << " component fixtures passed on both themes\n";
        return 0;
    }
    if (!smoke && !component.empty() && !gallery.SelectByName(component, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    if (!png.empty()) {
        gallery.GetRoot()->Layout(SkSize::Make(kGalleryWidth, kGalleryHeight));
        gallery.RefreshGeometry(2);
        gallery.RecordBackend(RenderMode::CPU);
        return WriteProof(*gallery.GetRoot(), kGalleryWidth, kGalleryHeight, 2, png, {}, {}, 0);
    }
    auto app = Application::Create(backend);
    if (!app) {
        std::cerr << "Could not connect to the desktop session.\n";
        return 1;
    }
    auto window = app->OpenWindow(
        {.title_       = "NXR Component Workbench",
         .width_       = kGalleryWidth,
         .height_      = kGalleryHeight,
         .min_width_   = 900,
         .min_height_  = 540,
         .render_mode_ = mode});
    if (!window) {
        std::cerr << "Could not create the workbench window.\n";
        return 1;
    }
    gallery.BindWindow(*app, window);
    auto host = ElementHost::Attach(window, gallery.GetRoot());
    if (!host) {
        std::cerr << "Could not attach the workbench.\n";
        return 1;
    }
    bool submitted     = false;
    bool actionChecked = false;
    bool layoutChecked = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        gallery.RefreshGeometry(frame.metrics_.scale_);
        gallery.RecordBackend(frame.render_mode_);
        if (smoke) {
            if (!std::exchange(submitted, true)) {
                std::cout << "Native gallery submitted a "
                          << (frame.render_mode_ == RenderMode::GPU ? "GPU" : "CPU") << " frame\n";
                if (gallery.BeginInteractionCheck(*host)) {
                    // Give the native menu time to configure and present its own first frame.
                    static_cast<void>(app->StartTimer(
                        250ms, false, [&] { actionChecked = gallery.CheckInteraction(*host); }));
                }
            } else {
                layoutChecked = layoutChecked || (actionChecked && gallery.HasCheckedSize());
            }
        }
    });
    if (smoke) {
        if (app->StartTimer(1250ms, false, [window] { window->Close(); }) == 0) {
            return 1;
        }
    }
    app->Run();
    window->SetFrameSubmissionCallback({});
    if (smoke && !layoutChecked) {
        std::cerr << "Native workbench did not verify preview, theme and resizing.\n";
        return 1;
    }
    return 0;
}

}
}

/**
 * @brief Start the component workbench.
 * @param argc Count of process arguments.
 * @param argv Command line provided by the process.
 * @return Workbench result.
 */
int main(int argc, char** argv) {
    return XOS::UI::Sample::Run(argc, argv);
}
