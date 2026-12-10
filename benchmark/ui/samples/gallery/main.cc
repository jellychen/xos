/**
 * @file main.cc
 * @brief Opens the native workbench or verifies its component examples.
 */

#include "catalog.h"
#include "gallery.h"

#include "../design/png-proof.h"
#include "../sample-assets.h"

#include "ui/platform/application.h"
#include "ui/i18n/localization-manager.h"

#include "include/core/SkSurface.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <utility>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Provides an in-memory viewport for actual popup rendering in PNG proofs.
 */
class PreviewWindow final : public Window {
public:

    /**
     * @brief Create a CPU-only, in-memory host for the workbench.
     */
    PreviewWindow() : Window({.render_mode_ = RenderMode::CPU}) {
    }

private:

    /**
     * @brief Ignore caption changes in the offscreen surface.
     * @param title Unused native caption.
     */
    void SetNativeTitle(std::string_view title) override {
        static_cast<void>(title);
    }

    /**
     * @brief Supply the gallery's standard logical viewport to popup placement.
     * @return Drawable dimensions and scale for the PNG.
     */
    [[nodiscard]] WindowMetrics GetNativeMetrics() const noexcept override {
        return {kGalleryWidth * 2, kGalleryHeight * 2, 2, 0};
    }

    /**
     * @brief Accept a completed frame without posting it to a desktop.
     * @param canvasPixels Unused native pixel view.
     * @return True because the caller owns the final surface.
     */
    bool Present(const SkPixmap& canvasPixels) override {
        static_cast<void>(canvasPixels);
        return true;
    }

    /**
     * @brief Release the fixture, which owns no native handles.
     */
    void DestroyNative() noexcept override {
    }
};

/**
 * @brief Read a material role accepted by the native workbench.
 * @param name CLI role name.
 * @return Material role, or no value for an unknown name.
 */
std::optional<WindowBackdrop> ParseBackdrop(std::string_view name) {
    if (name == "window") {
        return WindowBackdrop::WINDOW;
    }
    if (name == "sidebar") {
        return WindowBackdrop::SIDEBAR;
    }
    if (name == "transient") {
        return WindowBackdrop::TRANSIENT;
    }
    if (name == "tabbed") {
        return WindowBackdrop::TABBED;
    }
    return {};
}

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
    auto                  backdrop = WindowBackdrop::NONE;
    bool                  smoke   = false;
    bool                  check   = false;
    bool                  dark    = false;
    bool                  open    = false;
    std::string_view      component;
    std::string_view      themeVariant;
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
        } else if (flag == "--open") {
            open = true;
        } else if (flag == "--dark") {
            dark = true;
        } else if (flag == "--backdrop" && index + 1 < argc) {
            const auto role = ParseBackdrop(argv[++index]);
            if (!role) {
                std::cerr << "Expected --backdrop window|sidebar|transient|tabbed\n";
                return 1;
            }
            backdrop = *role;
        } else if (flag == "--cpu") {
            mode = RenderMode::CPU;
        } else if (flag == "--png" && index + 1 < argc) {
            png = argv[++index];
        } else if (flag == "--locale" && index + 1 < argc) {
            LocalizationManager::GetInstance().Configure(StringCatalog{}, argv[++index]);
        } else if (flag == "--component" && index + 1 < argc) {
            component = argv[++index];
        } else if (flag == "--theme-variant" && index + 1 < argc) {
            themeVariant = argv[++index];
        } else {
            std::cerr << "Usage: ui_gallery [--x11|--wayland] [--cpu] [--dark] [--open] "
                         "[--backdrop window|sidebar|transient|tabbed] "
                         "[--component NAME] [--theme-variant paper|ink] [--locale en|zh-CN] "
                         "[--smoke|--check|--png FILE]\n";
            return 1;
        }
    }

    Gallery     gallery;
    std::string error;
    const auto assets = ResolveSampleAssets(argv[0], "gallery", NXR_UI_GALLERY_DIRECTORY);
    if (!gallery.Load(assets, error) || (check && !gallery.Check(error))) {
        std::cerr << error << '\n';
        return 1;
    }
    if (check) {
        std::cout << GetGalleryCatalog().size() << " component fixtures passed on both themes\n";
        return 0;
    }
    if (dark && !gallery.SetAppearance(true)) {
        std::cerr << "Could not apply dark palette.\n";
        return 1;
    }
    if (!themeVariant.empty() && component.empty()) {
        component = "MarkdownView";
    }
    if (!smoke && !component.empty() && !gallery.SelectByName(component, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    if (!themeVariant.empty() && !gallery.SelectMarkdownThemeVariant(themeVariant, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    if (!png.empty()) {
        if (open && component == "FilePickerWindow") {
            FilePickerOptions options;
            const auto chinese = LocalizationManager::GetInstance().GetLocale() == "zh-CN";
            options.filters_ = {
                {chinese ? "所有文件" : "All files", {}},
                {chinese ? "图像" : "Images", {"png", "jpg", "gif"}}};
            options.directory_ = assets.parent_path() / "chat" / "assets";
            options.filename_ = "coast.jpg";
            options.places_ = std::make_shared<FilePickerPlaces>();
            options.places_->bookmarks_.push_back(options.directory_.parent_path());
            options.places_->recent_.push_back(assets);
            const auto width = options.window_.width_;
            const auto height = options.window_.height_;
            const auto root = FilePickerWindow::CreateContent(
                std::move(options), {}, {.dark_ = dark});
            if (!root) {
                std::cerr << "Could not build file picker content.\n";
                return 1;
            }
            return WriteProof(*root, width, height, 2, png, {}, {}, 0);
        }
        gallery.GetRoot()->Layout(SkSize::Make(kGalleryWidth, kGalleryHeight));
        gallery.RefreshGeometry(2);
        gallery.RecordBackend(RenderMode::CPU);
        auto host = ElementHost::Attach(std::make_shared<PreviewWindow>(), gallery.GetRoot());
        if (!host) {
            return 1;
        }
        if (open) {
            auto layoutProbe = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1, 1));
            if (!layoutProbe) {
                return 1;
            }
            host->Draw(*layoutProbe->getCanvas(), {kGalleryWidth * 2, kGalleryHeight * 2, 2, 0});
            if (!gallery.OpenCurrentPopup(*host)) {
                std::cerr << "Select an in-window popup specimen to open it in a PNG.\n";
                return 1;
            }
        }
        return WriteProof(
            *gallery.GetRoot(), kGalleryWidth, kGalleryHeight, 2, png, {}, {}, 0, host.get());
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
         .render_mode_ = mode,
         .backdrop_    = backdrop});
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
    bool submitted       = false;
    bool actionChecked   = false;
    bool layoutChecked   = false;
    bool rendererChecked = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        gallery.RefreshGeometry(frame.metrics_.scale_);
        gallery.RecordBackend(frame.render_mode_);
        const bool first = !std::exchange(submitted, true);
        if (open && !smoke && first) {
            static_cast<void>(gallery.OpenCurrentPopup(*host));
        }
        if (smoke) {
            rendererChecked &= frame.render_mode_ == mode &&
                               frame.gpu_readback_ == Window::Clock::duration::zero();
            if (first) {
                std::cout << "Native gallery submitted a "
                          << (frame.render_mode_ == RenderMode::GPU ? "GPU" : "CPU") << " frame\n";
            }
            layoutChecked = layoutChecked || (actionChecked && gallery.HasCheckedSize());
        }
    });
    Application::TimerId readiness = 0;
    if (smoke) {
        readiness = app->StartTimer(16ms, true, [&] {
            if (!submitted || !window->HasNativeKeyboardFocus()) {
                return;
            }
            app->CancelTimer(std::exchange(readiness, 0));
            if (gallery.BeginInteractionCheck(*host)) {
                // Give the nonactivating menu time to receive its first native configure.
                static_cast<void>(app->StartTimer(
                    250ms, false, [&] { actionChecked = gallery.CheckInteraction(*host); }));
            }
        });
        if (readiness == 0 || app->StartTimer(2s, false, [window] { window->Close(); }) == 0) {
            return 1;
        }
    }
    app->Run();
    app->CancelTimer(readiness);
    window->SetFrameSubmissionCallback({});
    if (smoke && !rendererChecked) {
        std::cerr << "Native workbench did not keep the requested renderer without readback.\n";
        return 1;
    }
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
