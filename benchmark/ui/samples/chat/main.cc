/**
 * @file main.cc
 * @brief Runs the desktop chat sample or exports an image of its real Skia view tree.
 */

#include "chat-demo.h"

#include "../sample-assets.h"

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSize.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"

#include <charconv>
#include <iostream>
#include <optional>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Initial chat window width and standard preview width in logical pixels.
 */
constexpr int kWidth = 1200;

/**
 * @brief Initial chat window height and standard preview height in logical pixels.
 */
constexpr int kHeight = 800;

/**
 * @brief Logical row count of each virtual list in the large chat sample.
 */
constexpr std::size_t kStressRows = 200000;

/**
 * @brief Default logical entries per list in the native benchmark.
 */
constexpr std::size_t kNativeRows = 50000;

/**
 * @brief Minimum chat client size in logical pixels.
 */
constexpr auto kMinimumSize = SkISize::Make(900, 610);

/**
 * @brief Default native benchmark client size in logical pixels.
 */
constexpr auto kBenchmarkSize = SkISize::Make(980, 670);

/**
 * @brief Parse the logical client size before asking the platform to create a window.
 * @param value Positive decimal dimensions separated by a lowercase x.
 * @return Valid size with room for the benchmark's shrink sequence, or an empty result.
 */
std::optional<SkISize> ParseBenchmarkSize(std::string_view value) {
    const auto separator = value.find('x');
    if (separator == value.npos) {
        return {};
    }
    int        width  = 0;
    int        height = 0;
    const auto split  = value.data() + separator;
    const auto end    = value.data() + value.size();
    const auto first  = std::from_chars(value.data(), split, width);
    const auto last   = std::from_chars(split + 1, end, height);
    if (first.ec != std::errc{} || first.ptr != split || last.ec != std::errc{} ||
        last.ptr != end || width < kBenchmarkSize.width() || height < kBenchmarkSize.height()) {
        return {};
    }
    return SkISize::Make(width, height);
}

/**
 * @brief Save a rasterized view tree to an explicitly requested local PNG file.
 * @param root The same XML view tree used by the native app.
 * @param filename Output filename supplied by the caller.
 * @param compact True to use the sample's minimum desktop viewport.
 * @param layered True to preserve the transparent outer corners.
 * @return True after encoding and writing the preview.
 */
bool SavePreview(ElementGroup& root, const char* filename, bool compact, bool layered) {
    const auto width  = compact ? 900 : kWidth;
    const auto height = compact ? 610 : kHeight;
    auto       raster =
        SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height, SkColorSpace::MakeSRGB()));
    if (!raster) {
        return false;
    }
    root.Layout(SkSize::Make(width, height));
    raster->getCanvas()->clear(layered ? SK_ColorTRANSPARENT : SK_ColorWHITE);
    root.Paint(*raster->getCanvas());
    SkPixmap      pixels;
    SkFILEWStream output(filename);
    return output.isValid() && raster->peekPixels(&pixels) &&
           SkPngEncoder::Encode(&output, pixels, SkPngEncoder::Options{});
}

/**
 * @brief Open the bound chat interface in a native desktop window.
 * @param demo Chat controller owning the view tree.
 * @param frameless True to draw the caption as view components.
 * @param layered True to use native per-pixel alpha composition.
 * @param renderMode Requested Skia rendering backend.
 * @param benchmarkRows Entries per list for the native benchmark, or zero for an interactive
 * window.
 * @param backend Requested backend, or automatic desktop selection.
 * @param nativeKeyboard True to drive the benchmark with desktop keyboard events.
 * @param verifyPerformance True to exit with a failure when the benchmark exceeds its limits.
 * @param rolling True to append and retire messages while scrolling.
 * @param benchmarkSize Requested starting client size in logical pixels.
 * @return Process exit status.
 */
int RunWindow(
    ChatDemo&   demo,
    bool        frameless,
    bool        layered,
    RenderMode  renderMode,
    std::size_t benchmarkRows     = 0,
    BackendKind backend           = BackendKind::AUTOMATIC,
    bool        nativeKeyboard    = false,
    bool        verifyPerformance = false,
    bool        rolling           = false,
    SkISize     benchmarkSize     = kBenchmarkSize,
    bool        customFrame       = false) {
    auto app = Application::Create(backend);
    if (!app) {
        std::cerr << "Could not open a desktop session.\n";
        return 1;
    }
    auto window = app->OpenWindow(
        {.title_       = demo.GetTitle(),
         .width_       = benchmarkRows ? benchmarkSize.width() : kWidth,
         .height_      = benchmarkRows ? benchmarkSize.height() : kHeight,
         .borderless_  = frameless,
         .layered_     = layered,
         .min_width_   = kMinimumSize.width(),
         .min_height_  = kMinimumSize.height(),
         .render_mode_ = renderMode,
         .custom_title_bar_ = customFrame});
    if (!window) return 1;
    WindowControls controls;
    if (frameless || customFrame) {
        controls.SetLayout({.width_ = 42, .height_ = 70});
        controls.Attach(demo.GetRoot());
        controls.Sync(*window, true, frameless);
    }
    auto host = ElementHost::Attach(window, demo.GetRoot());
    if (!host) {
        std::cerr << "Could not attach the chat window.\n";
        return 1;
    }
    if (benchmarkRows) {
        return demo.CheckNativePerformance(
                   *app,
                   *window,
                   *host,
                   std::cout,
                   benchmarkRows,
                   nativeKeyboard,
                   renderMode,
                   verifyPerformance,
                   rolling)
                   ? 0
                   : 1;
    }
    app->Run();
    return 0;
}
}
}

/**
 * @brief Open the chat demo, save screenshots, or run the local interaction check.
 * @param argc Process argument count.
 * @param argv Argument values.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        using namespace XOS::UI::Sample;
        const auto assets = ResolveSampleAssets(argv[0], "chat/assets", NXR_UI_CHAT_ASSETS);
        std::string_view locale = "zh-CN";
        if (argc >= 3 && std::string_view(argv[1]) == "--locale") {
            locale = argv[2];
            argc -= 2;
            argv += 2;
        }
        auto renderMode = XOS::UI::RenderMode::GPU;
        if (argc >= 2 && std::string_view(argv[1]) == "--renderer") {
            const auto mode = argc >= 3 ? std::string_view(argv[2]) : std::string_view{};
            if (mode != "cpu" && mode != "gpu") {
                std::cerr << "Expected --renderer cpu or --renderer gpu.\n";
                return 1;
            }
            renderMode = mode == "cpu" ? XOS::UI::RenderMode::CPU : XOS::UI::RenderMode::GPU;
            argc -= 2;
            argv += 2;
        }
        const auto frameMode = argc >= 2 ? std::string_view(argv[1]) : std::string_view{};
        const bool layered   = frameMode == "--layered";
        const bool frameless = layered || frameMode == "--frameless";
        const bool customFrame = frameMode == "--custom-frame" && argc >= 3 &&
            (std::string_view(argv[2]) == "--benchmark-native" ||
             std::string_view(argv[2]) == "--benchmark-native-input");
        if (frameless || customFrame) {
            --argc;
            ++argv;
        }
        std::string error;
        auto        demo = ChatDemo::Create(assets, error, locale);
        if (!demo) {
            std::cerr << error << '\n';
            return 1;
        }
        if (frameless || customFrame) {
            demo->GetRoot()->FindViewById("chat-titlebar")->SetAttribute("padding-right", "0");
        }
        if (layered) {
            static_cast<void>(demo->GetRoot()->SetCornerRadius(14));
            demo->GetRoot()->SetClipToOutline(true);
        }
        if (argc == 1) {
            return RunWindow(*demo, frameless, layered, renderMode);
        }
        const std::string_view option(argv[1]);
        const bool             nativeKeyboard    = option == "--benchmark-native-input";
        const bool             nativeBenchmark   = nativeKeyboard || option == "--benchmark-native";
        const bool             verifyPerformance = nativeBenchmark && argc >= 3 &&
                                       std::string_view(argv[argc - 1]) == "--verify-performance";
        const auto performanceArgc = argc - static_cast<int>(verifyPerformance);
        const bool rolling         = nativeBenchmark && performanceArgc >= 3 &&
                             std::string_view(argv[performanceArgc - 1]) == "--rolling";
        const auto rollingArgc    = performanceArgc - static_cast<int>(rolling);
        const bool extended       = nativeBenchmark && rollingArgc >= 3 &&
                              std::string_view(argv[rollingArgc - 1]) == "--200k";
        auto benchmarkArgc = rollingArgc - static_cast<int>(extended);
        auto benchmarkSize = kBenchmarkSize;
        if (nativeBenchmark && benchmarkArgc >= 3) {
            constexpr std::string_view kSizePrefix = "--size=";
            const std::string_view     sizeOption(argv[benchmarkArgc - 1]);
            if (sizeOption.starts_with(kSizePrefix)) {
                const auto size = ParseBenchmarkSize(sizeOption.substr(kSizePrefix.size()));
                if (!size) {
                    std::cerr << "Expected --size=WIDTHxHEIGHT at or above "
                              << kBenchmarkSize.width() << 'x' << kBenchmarkSize.height() << ".\n";
                    return 1;
                }
                benchmarkSize = *size;
                --benchmarkArgc;
            }
        }
        if (nativeBenchmark && benchmarkArgc <= 3) {
            using XOS::UI::BackendKind;
            const std::string_view backend = benchmarkArgc == 3 ? argv[2] : "";
            if (benchmarkArgc == 2 || backend == "x11" || backend == "wayland") {
                const auto kind = benchmarkArgc == 2 ? BackendKind::AUTOMATIC
                                  : backend == "x11" ? BackendKind::X11
                                                     : BackendKind::WAYLAND;
                return RunWindow(
                    *demo,
                    frameless,
                    layered,
                    renderMode,
                    extended ? kStressRows : kNativeRows,
                    kind,
                    nativeKeyboard,
                    verifyPerformance,
                    rolling,
                    benchmarkSize, customFrame);
            }
        }
        if (argc == 2 && option == "--check") {
            if (demo->CheckInteractions()) {
                std::cout << "Chat interaction checks passed.\n";
                return 0;
            }
            return 1;
        }
        if (option == "--stress" && argc <= 3) {
            auto count = kStressRows;
            if (argc == 3) {
                const std::string_view value(argv[2]);
                const auto             end    = value.data() + value.size();
                const auto             result = std::from_chars(value.data(), end, count);
                if (result.ec != std::errc{} || result.ptr != end || count == 0 ||
                    count > kStressRows) {
                    std::cerr << "Expected a stress row count from 1 to " << kStressRows << ".\n";
                    return 1;
                }
            }
            demo->PopulateStressData(count);
            return RunWindow(*demo, frameless, layered, renderMode);
        }
        if (option == "--benchmark" || option == "--stress-preview") {
            demo->PopulateStressData(kStressRows);
            if (argc == 2 && option == "--benchmark") {
                return demo->CheckPerformance(std::cout) ? 0 : 1;
            }
        }
        if (argc == 3 && (option == "--preview" || option == "--compact-preview" ||
                          option == "--stress-preview")) {
            if (SavePreview(*demo->GetRoot(), argv[2], option == "--compact-preview", layered)) {
                return 0;
            }
            std::cerr << "Could not save the chat preview.\n";
            return 1;
        }
        std::cerr
            << "Usage: ui_chat_demo [--locale TAG] [--renderer cpu|gpu] [--frameless | --layered] "
               "[--preview FILE | "
               "--compact-preview FILE "
               "| --check | "
               "--stress [COUNT] | --stress-preview FILE | --benchmark | "
               "[--custom-frame] --benchmark-native [x11|wayland] [--size=WIDTHxHEIGHT] [--200k] [--rolling] "
               "[--verify-performance] | "
               "[--custom-frame] --benchmark-native-input [x11|wayland] [--size=WIDTHxHEIGHT] [--200k] [--rolling] "
               "[--verify-performance]]\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
