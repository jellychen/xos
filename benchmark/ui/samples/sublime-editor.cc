/**
 * @file sublime-editor.cc
 * @brief Opens a standalone source editor with a large Monokai-highlighted C++ document.
 */

#include "../sublime-editor-document.h"

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/controller/advanced/sublime-editor-theme.h"
#include "ui/view/views.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

namespace XOS::UI::Benchmark {
namespace {

/**
 * @brief Build the standalone editor and run it on the current native desktop.
 * @param mode Requested Skia renderer for the native window.
 * @param themeFile JSON file containing the editor palette variants.
 * @param variant Variant identifier, or empty for the package default.
 * @param lineNumbers True to display the line number gutter.
 * @param smoke Close automatically after submitting the first frame.
 * @return Zero upon a successful native session.
 */
int RunEditor(
    RenderMode                   mode,
    const std::filesystem::path& themeFile,
    std::string_view             variant,
    bool                         lineNumbers,
    bool                         smoke) {
    std::string error;
    const auto  theme = SublimeEditorTheme::Load(themeFile, error);
    if (!theme) {
        std::cerr << error << '\n';
        return 1;
    }

    const auto editor = std::dynamic_pointer_cast<SublimeEditor>(BuildLayoutXml(
        R"xml(<sublime-editor width="100%" height="100%" language="cpp"
                              font-size="14" corner-radius="0" outline-width="0" />)xml",
        {},
        error));
    if (!editor) {
        std::cerr << error << '\n';
        return 1;
    }
    if (!theme->Apply(*editor, variant)) {
        std::cerr << "Unknown source editor theme variant '" << variant << "'.\n";
        return 1;
    }
    if (!editor->SetText(BuildCppEditorDocument())) {
        std::cerr << (error.empty() ? "Cannot load the sample source." : error) << '\n';
        return 1;
    }
    editor->SetLineNumbersVisible(lineNumbers);
    editor->SetSelection(0, 0);

    const auto app = Application::Create();
    if (!app) {
        std::cerr << "Cannot connect to the desktop session.\n";
        return 1;
    }
    const auto window = app->OpenWindow(
        {.title_       = "sublime-editor",
         .width_       = 940,
         .height_      = 735,
         .min_width_   = 370,
         .min_height_  = 330,
         .render_mode_ = mode});
    const auto host = ElementHost::Attach(window, editor);
    if (!host) {
        return 1;
    }
    static_cast<void>(editor->RequestFocus());

    bool submitted = false;
    window->SetFrameSubmissionCallback(
        [&submitted, smoke, weak = std::weak_ptr(window)](const FrameSubmission& frame) {
            if (submitted) {
                return;
            }
            submitted = true;
            if (const auto owner = weak.lock()) {
                const auto renderer = frame.render_mode_ == RenderMode::GPU ? "GPU" : "CPU";
                owner->SetTitle(std::string("sublime-editor · Skia ") + renderer);
                std::cout << "sublime-editor submitted with Skia " << renderer << std::endl;
                if (smoke) {
                    owner->Close();
                }
            }
        });
    app->Run();
    return submitted ? 0 : 1;
}
}
}

/**
 * @brief Choose the native renderer and the source editor theme.
 * @param argc Number of arguments.
 * @param argv Optional renderer, theme package, variant and line number switches.
 * @return Sample exit status.
 */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    auto             mode        = RenderMode::GPU;
    auto             theme       = std::filesystem::path(NXR_UI_EDITOR_THEME);
    std::string_view variant;
    bool             lineNumbers = true;
    bool             smoke       = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view option(argv[index]);
        if (option == "--cpu") {
            mode = RenderMode::CPU;
        } else if ((option == "--theme" || option == "--theme-package") && index + 1 < argc) {
            theme = argv[++index];
        } else if (option == "--theme-variant" && index + 1 < argc) {
            variant = argv[++index];
        } else if (option == "--no-line-numbers") {
            lineNumbers = false;
        } else if (option == "--smoke") {
            smoke = true;
        } else {
            std::cerr << "Usage: ui_sublime_editor [--cpu] [--theme FILE.json] "
                         "[--theme-variant NAME] [--no-line-numbers] [--smoke]\n";
            return 1;
        }
    }
    return Benchmark::RunEditor(mode, theme, variant, lineNumbers, smoke);
}
