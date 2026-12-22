/**
 * @file main.cc
 * @brief Opens the native workbench or verifies its component examples.
 */

#include "catalog.h"
#include "common/format/format.h"
#include "gallery.h"

#include "../design/png-proof.h"
#include "../sample-assets.h"
#include "../../frame-interval.h"
#include "ui/view/x/window-controls.h"

#include "ui/backend/application.h"
#include "ui/intl/localization-manager.h"

#include "include/core/SkSurface.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <set>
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

// Inspect the same clipped semantic tree used by the native adapters, including
// composite controls whose editable children are generated during layout.
bool CheckAccessibleSamples(Gallery& gallery) {
    auto window = std::make_shared<PreviewWindow>();
    auto host = ElementHost::Attach(window, gallery.GetRoot());
    auto probe = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1, 1));
    auto stage = gallery.GetRoot()->FindViewById("stage");
    if (!host || !probe || !stage) return false;
    bool valid = true;
    for (bool dark : {false, true}) {
        if (!gallery.SetAppearance(dark)) return false;
        std::size_t exposed = 0, controls = 0;
        for (const auto& sample : GetGalleryCatalog()) {
            std::string error;
            if (!gallery.SelectByName(sample.title_, error)) {
                std::cerr << error << '\n';
                return false;
            }
            host->Draw(*probe->getCanvas(), {kGalleryWidth * 2, kGalleryHeight * 2, 2, 0});
            bool found = false;
            for (const auto& element : window->GetAccessibleElements()) {
                auto* parent = element->GetParent();
                while (parent && parent != stage.get()) parent = parent->GetParent();
                if (!parent) continue;
                found = true;
                const auto node = window->QueryAccessibilityNode(*element, AccessibilityQuery::METADATA);
                if (!node || node->bounds_.isEmpty()) return false;
                if (node->role_ == AccessibilityRole::LABEL || node->role_ == AccessibilityRole::ROW) continue;
                ++controls;
                if (node->name_.empty()) {
                    std::cerr << "Missing accessible name in " << sample.title_ << " #" << element->GetId()
                              << " role " << static_cast<int>(node->role_) << '\n';
                    valid = false;
                }
            }
            if (found) ++exposed;
            else if (sample.title_ != "Element" && sample.title_ != "ElementGroup") {
                std::cerr << "Missing semantic tree in " << sample.title_ << '\n';
                valid = false;
            }
        }
        std::cout << (dark ? "Dark" : "Light") << " semantic trees " << exposed << "/"
                  << GetGalleryCatalog().size() << ", checked nodes " << controls << '\n';
    }
    return valid;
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
    bool                  metricsVisible = false;
    bool                  glassDemo = false;
    bool                  smoke   = false;
    bool                  check   = false;
    bool                  dark    = false;
    bool                  open    = false;
    std::string_view      component;
    std::string_view      themeVariant;
    std::filesystem::path png;
    std::filesystem::path stateDirectory, stateReference;
    for (int index = 1; index < argc; ++index) {
        const std::string_view flag(argv[index]);
        if (flag == "--metrics") {
            metricsVisible = true;
        } else if (flag == "--glass-demo") {
            glassDemo = true;
            backdrop = WindowBackdrop::GLASS;
        } else if (flag == "--smoke") {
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
            const auto role = ParseWindowBackdrop(argv[++index]);
            if (!role) {
                std::cerr << "Expected --backdrop none|window|sidebar|transient|tabbed|glass\n";
                return 1;
            }
            backdrop = *role;
        } else if (flag == "--cpu") {
            mode = RenderMode::CPU;
        } else if (flag == "--state-dir" && index + 1 < argc) {
            stateDirectory = argv[++index];
        } else if (flag == "--state-reference" && index + 1 < argc) {
            stateReference = argv[++index];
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
                         "[--metrics] [--glass-demo] [--backdrop none|window|sidebar|transient|tabbed|glass] "
                         "[--component NAME] [--theme-variant paper|ink] [--locale en|zh-CN] "
                         "[--smoke|--check|--png FILE|--state-dir DIR [--state-reference DIR]]\n";
            return 1;
        }
    }

    if (!stateReference.empty() && (stateDirectory.empty() || check ||
        !std::filesystem::is_directory(stateReference) ||
        (std::filesystem::exists(stateDirectory) && !std::filesystem::is_empty(stateDirectory)))) {
        std::cerr << "Comparison requires an existing reference and a new or empty output directory.\n";
        return 1;
    }
    Gallery     gallery;
    std::string error;
    const auto assets = ResolveSampleAssets(argv[0], "gallery", NXR_UI_GALLERY_DIRECTORY);
    if (!gallery.Load(assets, error) || (check && !gallery.Check(error))) {
        std::cerr << error << '\n';
        return 1;
    }
    if (check) {
        if (!CheckAccessibleSamples(gallery)) return 1;
        std::cout << GetGalleryCatalog().size() << " component fixtures passed on both themes\n";
        return 0;
    }
    if ((dark || !stateDirectory.empty()) && !gallery.SetAppearance(dark)) {
        std::cerr << "Could not apply gallery palette.\n";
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
    if (!stateDirectory.empty()) {
        // Export the same stage as the inspector without navigation or window chrome.
        auto stage = gallery.GetRoot()->FindViewById("stage");
        auto* parent = stage ? dynamic_cast<ElementGroup*>(stage->GetParent()) : nullptr;
        if (!parent || !parent->RemoveChild(*stage)) return 1;
        std::filesystem::create_directories(stateDirectory);
        const bool compare = !stateReference.empty();
        std::set<std::filesystem::path> names;
        int differences = 0, errors = 0;
        for (const auto& entry : GetGalleryCatalog()) {
            if (!gallery.SelectByName(entry.title_, error)) {
                std::cerr << error << '\n';
                return 1;
            }
            for (int state = 1; state <= 5; ++state) {
                gallery.PreviewState(state);
                const auto name = std::string(entry.title_) + "-" + std::to_string(state) + ".png";
                if (!names.insert(name).second) {
                    std::cerr << "Duplicate fixture " << name << '\n';
                    return 1;
                }
                const auto reference = compare ? stateReference / name : std::filesystem::path{};
                const auto diff = stateDirectory / ("diff-" + name);
                const int result = WriteProof(*stage, 660, 480, 1.5f, stateDirectory / name,
                                              reference, diff, 0, nullptr, compare);
                if (result == 2) {
                    std::cerr << "Visual difference " << name << '\n';
                    ++differences;
                } else if (result != 0) {
                    std::cerr << "Invalid fixture or reference " << name << '\n';
                    ++errors;
                }
            }
        }
        if (compare) {
            for (const auto& file : std::filesystem::directory_iterator(stateReference)) {
                if (file.path().extension() == ".png" && !names.contains(file.path().filename())) {
                    std::cerr << "Unexpected reference " << file.path() << '\n';
                    ++errors;
                }
            }
        }
        std::cout << (dark ? "Dark" : "Light") << " fixtures " << names.size()
                  << ", differences " << differences << ", errors " << errors << '\n';
        return errors ? 1 : differences ? 2 : 0;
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
    // An independent window gives the compositor sharp, colourful edges to blur.
    // Move the workbench across it to compare the real background and its glass.
    std::shared_ptr<ElementHost> reference;
    if (glassDemo && !smoke) {
        auto pattern = std::make_shared<CanvasView>();
        pattern->SetDrawHandler([](SkCanvas& canvas, const SkRect& bounds) {
            constexpr SkColor colors[]{0xff184da2, 0xff3298ea, 0xff7556d5, 0xffca5089,
                                       0xffef7754, 0xfff8b16b, 0xff30b7b4, 0xff00638b};
            SkPaint paint;
            paint.setAntiAlias(true);
            canvas.clear(0xff183663);
            for (int i = -5; i < 15; ++i) {
                paint.setColor(colors[(i + 8) % 8]);
                const auto x = bounds.width() * (i + .5f) / 10;
                paint.setStrokeWidth(bounds.width() / 9);
                canvas.drawLine(x, 0, x - bounds.width() * .28f, bounds.height(), paint);
            }
            paint.setColor(0x9affffff);
            paint.setStrokeWidth(2);
            for (float y = 20; y < bounds.height(); y += 24) {
                canvas.drawLine(0, y, bounds.width(), y, paint);
            }
        });
        reference = ElementHost::OpenWindow(*app, {.title_ = "Glass reference",
            .width_ = 1220, .height_ = 750, .render_mode_ = RenderMode::CPU}, pattern);
        if (reference) {
            static_cast<void>(reference->GetWindow()->Maximize());
            // Let the compositor place the reference before activating the foreground.
            static_cast<void>(app->Pump(30ms));
        }
    }
    auto window = app->OpenWindow(
        {.title_       = "NXR Component Workbench",
         .width_       = kGalleryWidth,
         .height_      = kGalleryHeight,
         .min_width_   = 900,
         .min_height_  = 540,
         .render_mode_ = mode,
         .backdrop_    = backdrop,
         .titlebar_button_center_ = 28,
         .custom_title_bar_ = true});
    if (!window) {
        std::cerr << "Could not create the workbench window.\n";
        return 1;
    }
    if (reference) {
        window->SetCloseHandler([other = reference->GetWindow()] {
            if (!other->IsClosed()) other->Close();
            return true;
        });
    }
    if (backdrop == WindowBackdrop::GLASS) {
        const auto state = window->GetBackdropState();
        std::cout << "Glass provider " << static_cast<int>(state.provider_)
                  << ", fallback " << state.IsFallback() << std::endl;
    }
    gallery.BindWindow(*app, window);
    WindowControls controls;
    controls.Attach(gallery.GetRoot());
    controls.Sync(*window, gallery.IsDark());
    auto host = ElementHost::Attach(window, gallery.GetRoot());
    if (!host) {
        std::cerr << "Could not attach the workbench.\n";
        return 1;
    }
    auto metricsToggle = std::dynamic_pointer_cast<Switch>(gallery.GetRoot()->FindViewById("metrics-toggle"));
    auto metricsOutput = std::dynamic_pointer_cast<Label>(gallery.GetRoot()->FindViewById("metrics-output"));
    if (!metricsToggle || !metricsOutput) return 1;
    Window::Clock::time_point lastSample{}, lastPaced{};
    struct Metrics {
        int intervals = 0;
        int resizes = 0;
        double intervalMs = 0;
        double maxGap = 0;
        std::optional<FrameInterval> worst;
        double maxAcquire = 0;
        double maxSubmit = 0;
    } metrics;
    metricsToggle->SetOnCheckedChanged([&](bool enabled) {
        host->SetDrawTimingEnabled(enabled);
        metricsOutput->SetVisible(enabled);
        lastSample = lastPaced = {};
        metrics = {};
    });
    if (metricsVisible) {
        metricsToggle->SetChecked(true);
        metricsOutput->SetVisible(true);
        host->SetDrawTimingEnabled(true);
    }
    auto glassToggle = std::dynamic_pointer_cast<Switch>(gallery.GetRoot()->FindViewById("glass-toggle"));
    auto glassRow = gallery.GetRoot()->FindViewById("glass-row");
    if (!glassToggle || !glassRow) return 1;
    if (backdrop == WindowBackdrop::GLASS) {
        glassRow->SetVisible(true);
        glassToggle->SetChecked(true);
        glassToggle->SetOnCheckedChanged([&](bool enabled) {
            auto glass = window->GetGlassOptions();
            glass.enabled_ = enabled;
            window->SetGlassOptions(glass);
        });
    }
    bool submitted       = false;
    const char* pending = "native keyboard focus";
    bool actionChecked   = false;
    bool layoutChecked   = false;
    bool rendererChecked = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        controls.Sync(*window, gallery.IsDark());
        gallery.RefreshGeometry(frame.metrics_.scale_);
        gallery.RecordBackend(frame.render_mode_);
        if (backdrop == WindowBackdrop::GLASS) {
            const auto state = window->GetBackdropState();
            glassToggle->SetEnabled(!state.IsFallback() && !window->GetAppearance().reduced_transparency_ &&
                                    !window->GetAppearance().increased_contrast_);
        }
        if (const auto* draw = host->GetLastDrawTiming()) {
            const auto ms = [](auto elapsed) { return std::chrono::duration<double, std::milli>(elapsed).count(); };
            // Extra geometry paints are useful work but are not display ticks.
            if (frame.geometry_changed_) ++metrics.resizes;
            metrics.maxAcquire = std::max(metrics.maxAcquire, ms(frame.surface_ready_ - frame.draw_started_));
            metrics.maxSubmit = std::max(metrics.maxSubmit, ms(frame.submitted_ - frame.draw_finished_));
            if (frame.display_paced_) {
                const auto delta = frame.submitted_ - lastPaced;
                // A new request after a pause starts a new run. Keep genuine stalls
                // when the preceding frame had already armed the next display wait.
                const bool continuous = frame.display_tick_ &&
                    frame.display_tick_->requested_ <= lastPaced + 10ms;
                if (lastPaced != Window::Clock::time_point{} && delta > 0ms &&
                    (continuous || delta < 250ms)) {
                    metrics.intervalMs += ms(delta);
                    if (ms(delta) > metrics.maxGap) {
                        metrics.maxGap = ms(delta);
                        metrics.worst = FrameInterval::Measure(lastPaced, frame);
                    }
                    ++metrics.intervals;
                } else {
                    metrics.intervals = 0;
                    metrics.intervalMs = metrics.maxGap = 0;
                    metrics.worst.reset();
                }
                lastPaced = frame.submitted_;
            }
            // Sample only submitted frames. No timer or animation runs to drive this panel.
            if (frame.submitted_ - lastSample >= 500ms) {
                const auto& m = frame.metrics_;
                const auto area = double(frame.paint_bounds_.width()) * frame.paint_bounds_.height();
                const auto paint = area * 100 / (double(m.pixel_width_) * m.pixel_height_);
                const auto total = ms(frame.submitted_ - frame.draw_started_);
                const auto budget = m.refresh_hz_ > 0 ? 1000.0 / m.refresh_hz_ : 0.0;
                const auto fps = metrics.intervals ? Common::Format("{:.1f} FPS", metrics.intervals * 1000.0 / metrics.intervalMs)
                                           : std::string("No cadence");
                const auto tiles = draw->visible_tiles_ ? Common::Format("{:.0f}%", 100.0 * draw->reused_tiles_ / draw->visible_tiles_) : std::string("N/A");
                const auto gpu = draw->gpu_cache_bytes_ ? Common::Format("{:.1f} MiB", *draw->gpu_cache_bytes_ / 1048576.0) : std::string("N/A");
                const auto budgetText = budget ? Common::Format("{:.2f} ms{}", budget, total > budget ? " (over)" : "") : std::string("N/A");
                const auto& worst = metrics.worst;
                const auto breakdown = worst ? Common::Format(
                    "Before request  {:.2f} ms\nTick wait  {:.2f} ms\nDelivery  {}\nUI to draw  {:.2f} ms\nDraw + submit  {:.2f} ms",
                    ms(worst->before_request), ms(worst->wait),
                    worst->delivery ? Common::Format("{:.2f} ms", ms(*worst->delivery)) : std::string("N/A"),
                    ms(worst->dispatch), ms(worst->draw)) : std::string("No timed interval");
                metricsOutput->SetText(Common::Format(
                    "{}   {:.2f} ms\nBudget  {}\nLayout  {:.2f} ms\nPaint  {:.2f} ms\nSubmit  {:.2f} ms\nRedrawn  {:.1f}%\nTile reuse  {}\nTile backing  {:.2f} MiB\nRecycled tiles  {}\nGPU cache  {}\nPeak gap  {}\nGap breakdown\n{}\nPeak acquire  {:.2f} ms\nPeak submit  {:.2f} ms\nResize frames  {}",
                    fps, total, budgetText, ms(draw->layout_), ms(draw->paint_),
                    ms(frame.submitted_ - frame.draw_finished_), paint, tiles,
                    draw->tile_backing_bytes_ / 1048576., draw->recycled_tiles_, gpu,
                    metrics.intervals ? Common::Format("{:.2f} ms", metrics.maxGap) : std::string("N/A"),
                    breakdown, metrics.maxAcquire, metrics.maxSubmit, metrics.resizes));
                lastSample = frame.submitted_;
                metrics = {};
            }
        }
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
            pending = "preview interaction and opening the theme menu";
            if (gallery.BeginInteractionCheck(*host)) {
                pending = "theme selection and applying the requested size";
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
    glassToggle->SetOnCheckedChanged({});
    metricsToggle->SetOnCheckedChanged({});
    if (smoke && metricsVisible) {
        const auto report = metricsOutput->GetText();
        for (auto field : {"Peak gap", "Gap breakdown", "Peak acquire", "Peak submit", "Resize frames", "Tile backing", "Recycled tiles"}) {
            if (report.find(field) == std::string_view::npos) {
                std::cerr << "Missing frame metric: " << field << '\n';
                return 1;
            }
        }
    }
    window->SetFrameSubmissionCallback({});
    if (smoke && !rendererChecked) {
        std::cerr << "Native workbench did not keep the requested renderer without readback.\n";
        return 1;
    }
    if (smoke && !layoutChecked) {
        std::cerr << "Native workbench timed out waiting for "
                  << (!submitted ? "first frame" : actionChecked ? "resized frame" : pending) << '\n';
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
