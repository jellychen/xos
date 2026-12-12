/**
 * @file component-costs.cc
 * @brief Profiles configured gallery specimens on the CPU raster path.
 */

#include "../samples/gallery/catalog.h"
#include "../samples/gallery/gallery.h"

#include "ui/platform/application.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

/**
 * @brief Ordinary C++ new calls on the UI thread, excluding worker and native allocations.
 */
thread_local std::size_t allocations = 0;

/**
 * @brief Requested payload bytes on the same thread.
 */
thread_local std::size_t allocatedBytes = 0;

constexpr std::size_t kWarmupCount = 4;
constexpr std::size_t kSampleCount = 40;

/**
 * @brief Measure one synchronous operation after warmup and emit one tab-separated record.
 * @param name Component fixture.
 * @param operation Operation performed once per sample.
 * @param run Operation receiving an alternating sample index for resizing.
 */
void Measure(std::string_view name, const char* operation, const auto& run) {
    using Clock = std::chrono::steady_clock;
    std::array<double, kSampleCount> times{};
    for (std::size_t index = 0; index < kWarmupCount; ++index) {
        run(index);
    }
    const auto before = allocations;
    const auto bytes = allocatedBytes;
    for (std::size_t index = 0; index < times.size(); ++index) {
        const auto start = Clock::now();
        run(index);
        times[index] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    const double calls = static_cast<double>(allocations - before) / times.size();
    const double payload = static_cast<double>(allocatedBytes - bytes) / times.size();
    std::sort(times.begin(), times.end());
    std::printf("%.*s\t%s\t%.2f\t%.2f\t%.1f\n", static_cast<int>(name.size()), name.data(),
                operation, times[(times.size() * 95 + 99) / 100 - 1], calls, payload);
}

/**
 * @brief Submit each gallery scene using the requested native GPU window.
 * @param gallery Configured gallery whose selections invalidate the window.
 * @return Success after every selection reached a GPU frame.
 */
bool CheckGpu(XOS::UI::Sample::Gallery& gallery) {
    using namespace XOS::UI;
    using namespace std::chrono_literals;
    auto app = Application::Create();
    if (!app) {
        return false;
    }
    auto window = app->OpenWindow({.title_ = "UI component GPU check", .width_ = 1120,
                                   .height_ = 680, .render_mode_ = RenderMode::GPU});
    if (!window) {
        return false;
    }
    gallery.BindWindow(*app, window);
    auto host = ElementHost::Attach(window, gallery.GetRoot());
    if (!host) {
        return false;
    }
    bool submitted = false;
    bool gpu = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        submitted = true;
        gpu &= frame.render_mode_ == RenderMode::GPU && frame.gpu_readback_ == Window::Clock::duration::zero();
    });
    bool passed = true;
    std::string error;
    for (const auto& fixture : Sample::GetGalleryCatalog()) {
        submitted = false;
        if (!gallery.SelectByName(fixture.title_, error)) {
            passed = false;
        } else {
            host->Invalidate();
            const auto deadline = Window::Clock::now() + 3s;
            while (!submitted && Window::Clock::now() < deadline && app->Pump(10ms)) {
            }
            passed = submitted && gpu;
        }
        if (!passed) {
            std::fprintf(stderr, "GPU fixture failed: %.*s %s\n", static_cast<int>(fixture.title_.size()),
                         fixture.title_.data(), error.c_str());
            break;
        }
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    return passed;
}

}

/**
 * @brief Count ordinary allocations in this standalone benchmark executable.
 * @param size Requested payload bytes.
 * @return Non-null, suitably aligned storage.
 * @throws std::bad_alloc When no new handler can recover.
 */
void* operator new(std::size_t size) {
    for (;;) {
        if (void* storage = std::malloc(size ? size : 1)) {
            ++allocations;
            allocatedBytes += size;
            return storage;
        }
        if (const auto handler = std::get_new_handler()) {
            handler();
        } else {
            throw std::bad_alloc();
        }
    }
}

/**
 * @brief Return ordinary allocation storage to the process allocator.
 * @param storage Previously returned address or null.
 */
void operator delete(void* storage) noexcept {
    std::free(storage);
}

/**
 * @brief Release storage when the compiler supplies its original size.
 * @param storage Previously returned address or null.
 * @param size Original requested size.
 */
void operator delete(void* storage, std::size_t size) noexcept {
    static_cast<void>(size);
    std::free(storage);
}

/**
 * @brief Measure actual configured subtrees without counting unrelated workbench controls.
 * @param argc Process argument count.
 * @param argv Optional --gpu for native presentation checks.
 * @return Zero after every available specimen has been checked.
 */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    using namespace XOS::UI::Sample;
    const std::filesystem::path directory(NXR_UI_GALLERY_DIRECTORY);
    Gallery gallery;
    std::string error;
    if (!gallery.Load(directory, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--gpu") {
        if (!CheckGpu(gallery)) {
            return 1;
        }
        std::printf("%zu gallery scenes submitted on GPU\n", GetGalleryCatalog().size());
        return 0;
    }
    if (argc != 1) {
        std::fputs("Usage: ui_component_costs [--gpu]\n", stderr);
        return 1;
    }
    const auto stage = std::dynamic_pointer_cast<ElementGroup>(gallery.GetRoot()->FindViewById("stage"));
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(800, 600));
    if (!stage || !surface) {
        return 1;
    }
    std::puts("fixture\toperation\tp95_us\tnew_calls/op\tnew_bytes/op");
    for (const auto& fixture : GetGalleryCatalog()) {
        const auto name = fixture.title_;
        if (!gallery.SelectByName(name, error) || stage->GetChildren().size() != 1) {
            std::fprintf(stderr, "%.*s: %s\n", static_cast<int>(name.size()), name.data(), error.c_str());
            return 1;
        }
        auto content = stage->RemoveChild(*stage->GetChildren().front());
        if (name == "ColorPickerWindow") {
            content = ColorPickerWindow::CreateContent(SK_ColorBLUE);
        } else if (name == "FilePickerWindow") {
            FilePickerOptions options;
            options.directory_ = directory;
            content = FilePickerWindow::CreateContent(std::move(options));
        } else if (name == "WebView" || name == "Dialog" || name == "MessageBox" ||
                   name == "Popup" || name == "MenuWindow") {
            std::printf("%.*s\tnative-host-required\t-\t-\t-\n", static_cast<int>(name.size()), name.data());
            continue;
        }
        if (!content) {
            return 1;
        }
        auto root = std::make_shared<ElementGroup>();
        if (!root->AddChild(content)) {
            return 1;
        }
        root->Layout({800, 600});
        auto* canvas = surface->getCanvas();
        Measure(name, "paint", [&](auto) { root->Paint(*canvas); });
        Measure(name, "resize", [&](auto index) {
            root->Layout({(index % 2) == 0 ? 784.f : 800.f, 600});
        });
        std::size_t delivered = 0;
        const auto id = root->AddEventListener("change", EventPhase::BUBBLE, [&](ViewEvent&) {
            ++delivered;
        });
        Measure(name, "bubble", [&](auto) { content->EmitEvent("change"); });
        root->RemoveEventListener(id);
        if (delivered != kWarmupCount + kSampleCount) {
            return 1;
        }
    }
    return 0;
}
