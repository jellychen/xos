/**
 * @file main.cc
 * @brief Opens an XML design in a native window or compares it to a reference screenshot.
 */

#include "png-proof.h"

#include "dashboard/dashboard.h"

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/unicode.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <charconv>
#include <chrono>
#include <cmath>
#include <iostream>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Command-line inputs for a native or a headless design preview.
 */
struct PreviewOptions {
    /**
     * @brief Optional XML fixture supplied by the design implementer.
     */
    std::filesystem::path layout_;

    /**
     * @brief Optional XML theme for the selected layout.
     */
    std::filesystem::path theme_;

    /**
     * @brief Destination for a headless PNG, or empty to open a native window.
     */
    std::filesystem::path output_;

    /**
     * @brief Reference PNG at the requested physical size, or empty for export only.
     */
    std::filesystem::path reference_;

    /**
     * @brief Heat map destination for the screenshot comparison.
     */
    std::filesystem::path difference_;

    /**
     * @brief Logical client width.
     */
    int width_ = 1040;

    /**
     * @brief Logical client height.
     */
    int height_ = 620;

    /**
     * @brief Export pixels per logical pixel.
     */
    float scale_ = 1;

    /**
     * @brief Maximum allowed delta per 8-bit pixel channel.
     */
    int tolerance_ = 0;

    /**
     * @brief Verify an actual frame submission and close the sample automatically.
     */
    bool smoke_ = false;

    /**
     * @brief Open the independently designed dashboard fixture.
     */
    bool dashboard_ = false;
};

/**
 * @brief Parse one numeric command-line argument without partial or locale-dependent conversions.
 * @tparam Number Destination arithmetic type.
 * @param value Complete numeric argument.
 * @param result Receives a parsed number on success.
 * @return True when the argument was consumed in full.
 */
template <class Number>
bool ParseValue(std::string_view value, Number& result) {
    const auto* end    = value.data() + value.size();
    const auto  parsed = std::from_chars(value.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

/**
 * @brief Check flag arity, raster limits and compatible output modes.
 * @param argc Argument count, including the program name.
 * @param argv Native argument vector.
 * @param options Receives supplied flags and validated defaults.
 * @return True when flags unambiguously describe a preview.
 */
bool ParseArguments(int argc, char** argv, PreviewOptions& options) {
    bool sized = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view flag(argv[index]);
        if (flag == "--smoke") {
            options.smoke_ = true;
        } else if (flag == "--dashboard") {
            options.dashboard_ = true;
        } else if (flag == "--size" && index + 2 < argc) {
            if (!ParseValue(argv[++index], options.width_) ||
                !ParseValue(argv[++index], options.height_)) {
                return false;
            }
            sized = true;
        } else if (flag == "--compare" && index + 2 < argc) {
            options.reference_  = std::filesystem::path(argv[++index]);
            options.difference_ = std::filesystem::path(argv[++index]);
            if (options.reference_.empty() || options.difference_.empty()) {
                return false;
            }
        } else if (index + 1 < argc) {
            const std::string_view value(argv[++index]);
            if (value.empty() || value.starts_with("--")) {
                return false;
            }
            if (flag == "--layout") {
                options.layout_ = std::filesystem::path(value);
            } else if (flag == "--theme") {
                options.theme_ = std::filesystem::path(value);
            } else if (flag == "--png") {
                options.output_ = std::filesystem::path(value);
            } else if (flag == "--scale" && ParseValue(value, options.scale_)) {
                continue;
            } else if (flag == "--tolerance" && ParseValue(value, options.tolerance_)) {
                continue;
            } else {
                return false;
            }
        } else {
            return false;
        }
    }

    if (options.dashboard_) {
        if (!options.layout_.empty()) {
            return false;
        }
        if (!sized) {
            options.width_  = 1280;
            options.height_ = 880;
        }
    }
    // Bound the allocation for each raster before any image is decoded or drawn.
    if (options.width_ < 1 || options.width_ > 8192 || options.height_ < 1 ||
        options.height_ > 8192 || !std::isfinite(options.scale_) || options.scale_ < 1 ||
        options.scale_ > 4 || options.tolerance_ < 0 || options.tolerance_ > 255) {
        return false;
    }
    const auto pixelWidth  = std::lround(options.width_ * options.scale_);
    const auto pixelHeight = std::lround(options.height_ * options.scale_);
    return pixelWidth * static_cast<long long>(pixelHeight) <= 32'000'000 &&
           (options.output_.empty()
                ? options.reference_.empty() && options.scale_ == 1 && options.tolerance_ == 0
                : !options.smoke_ && (!options.reference_.empty() || options.tolerance_ == 0));
}

/**
 * @brief Reject output paths that would overwrite an input asset or the other output.
 * @param options Resolved inputs and output paths, including default XML assets.
 * @return True when each output has a distinct resolved path and file identity.
 */
bool HasDistinctOutputs(const PreviewOptions& options) {
    if (options.output_.empty()) {
        return true;
    }
    for (const auto* output : {&options.output_, &options.difference_}) {
        if (output->empty()) {
            continue;
        }
        for (const auto* input :
             {&options.layout_, &options.theme_, &options.reference_, &options.output_}) {
            if (input == output || input->empty()) {
                continue;
            }
            std::error_code equivalentError;
            if (std::filesystem::equivalent(*input, *output, equivalentError) ||
                std::filesystem::weakly_canonical(*input) ==
                    std::filesystem::weakly_canonical(*output)) {
                std::cerr << "An output overlaps another path: " << *output << '\n';
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Update the built-in export specification and copy it on request.
 * @param root Original Proof Desk view tree with its known XML IDs.
 * @param window Native clipboard owner, or null in an offline preview.
 * @param action Name supplied by the bound XML event.
 */
void UpdateSpecification(ElementGroup& root, Window* window, std::string_view action) {
    const auto file    = std::dynamic_pointer_cast<TextField>(root.FindViewById("file"));
    const auto density = std::dynamic_pointer_cast<ComboBox>(root.FindViewById("density"));
    const auto label   = std::dynamic_pointer_cast<Label>(root.FindViewById("dimensions"));
    const auto status  = std::dynamic_pointer_cast<Label>(root.FindViewById("status"));
    const auto copy    = std::dynamic_pointer_cast<Button>(root.FindViewById("copy"));
    if (!file || !density || !label || !status || !copy) {
        return;
    }
    const auto factor = density->GetSelectedIndex().value_or(0) + 1;
    const auto size   = std::to_string(640 * factor) + " × " + std::to_string(480 * factor) + " px";
    const auto name   = file->GetText();
    const bool valid  = name.find_first_not_of(" \t") != std::string::npos;
    label->SetText(size);
    copy->SetEnabled(valid);
    if (action == "copy" && valid && window) {
        const bool copied = window->SetClipboardText(Detail::ToUtf16(name + "\n" + size));
        status->SetText(copied ? "Specification copied" : "Could not copy the specification");
    } else {
        status->SetText(valid ? "Ready to copy" : "Enter a file name to copy");
    }
}

/**
 * @brief Load the selected XML and run the headless export or native window.
 * @param options Validated preview arguments.
 * @return Zero on success or the screenshot comparison's status when exporting.
 */
int RunPreview(PreviewOptions options) {
    const bool                  builtIn = options.layout_.empty();
    const std::filesystem::path dashboard(NXR_UI_FIGMA_DASHBOARD);
    const auto                  dashboardAssets = dashboard / "assets";
    if (builtIn) {
        const auto assets =
            options.dashboard_ ? dashboard : std::filesystem::path(NXR_UI_DESIGN_ASSETS);
        options.layout_ = assets / "layout.xml";
        if (options.theme_.empty()) {
            options.theme_ = assets / "theme.xml";
        }
    }
    if (!HasDistinctOutputs(options)) {
        return 1;
    }
    if (options.dashboard_ && !ConfigureDashboardFonts(dashboardAssets)) {
        std::cerr << "Could not load the dashboard's Inter typefaces.\n";
        return 1;
    }
    std::string error;
    const auto theme = options.theme_.empty() ? std::nullopt : LoadThemeFile(options.theme_, error);
    if (!theme && !options.theme_.empty()) {
        std::cerr << error << '\n';
        return 1;
    }

    std::shared_ptr<Window>     window;
    std::weak_ptr<ElementGroup> fixture;
    LayoutOptions               layoutOptions{
                      .theme_ = theme ? &*theme : nullptr,
                      .on_event_ =
            [&](std::string_view action, ViewEvent& event) {
                if (auto root = fixture.lock()) {
                    if (options.dashboard_) {
                        HandleDashboardAction(*root, dashboardAssets, action, event);
                    } else {
                        UpdateSpecification(*root, window.get(), action);
                    }
                }
            },
    };
    const auto root = BuildLayoutFile(options.layout_, layoutOptions, error);
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    if (builtIn) {
        fixture = std::dynamic_pointer_cast<ElementGroup>(root);
    }
    if (!options.output_.empty()) {
        return WriteProof(
            *root,
            options.width_,
            options.height_,
            options.scale_,
            options.output_,
            options.reference_,
            options.difference_,
            options.tolerance_);
    }

    auto app = Application::Create();
    if (!app) {
        std::cerr << "Could not open a desktop session.\n";
        return 1;
    }
    window = app->OpenWindow(
        {.title_      = options.dashboard_ ? "Sales Overview"
                        : builtIn          ? "Proof Desk"
                                           : "XML Design Preview",
         .width_      = options.width_,
         .height_     = options.height_,
         .min_width_  = options.dashboard_ ? 1080
                        : builtIn          ? 760
                                           : 0,
         .min_height_ = options.dashboard_ ? 680
                        : builtIn          ? 544
                                           : 0});
    auto host = ElementHost::Attach(window, root);
    if (!host) {
        std::cerr << "Could not attach the preview to a native window.\n";
        return 1;
    }
    bool submitted = false;
    bool checked   = !options.dashboard_;
    if (options.smoke_) {
        using namespace std::chrono_literals;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            if (!submitted) {
                submitted = true;
                std::cout << "Native preview submitted a "
                          << (frame.render_mode_ == RenderMode::GPU ? "GPU" : "CPU") << " frame.\n";
                if (options.dashboard_) {
                    if (auto dashboardRoot = fixture.lock()) {
                        checked = CheckDashboardInteractions(*dashboardRoot, *host);
                    }
                }
            }
        });
        if (app->StartTimer(750ms, false, [&] { window->Close(); }) == 0) {
            return 1;
        }
    }
    app->Run();
    return !options.smoke_ || (submitted && checked) ? 0 : 1;
}

}
}

/**
 * @brief Run the design preview with optional XML and PNG inputs.
 * @param argc Count of command-line arguments.
 * @param argv Arguments passed by the caller.
 * @return Preview, comparison, or argument-error status.
 */
int main(int argc, char** argv) {
    try {
        XOS::UI::Sample::PreviewOptions options;
        if (XOS::UI::Sample::ParseArguments(argc, argv, options)) {
            return XOS::UI::Sample::RunPreview(std::move(options));
        }
        std::cerr << "Usage: ui_design_preview [--layout FILE | --dashboard] [--theme FILE] "
                     "[--size W H]\n"
                     "       [--smoke | --png OUT [--scale N] "
                     "[--compare REFERENCE DIFF [--tolerance N]]]\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
