/**
 * @file sublime-editor.cc
 * @brief Opens the native source editor with a large JSON document and working search controls.
 */

#include "../sublime-editor-document.h"

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <iostream>
#include <string>
#include <string_view>

namespace XOS::UI::Benchmark {
namespace {

/**
 * @brief Load the native sample and run the desktop event loop.
 * @param mode Requested Skia renderer for the sample window.
 * @param smoke Close after confirming that the window has submitted a frame.
 * @return Zero after a successful desktop session.
 */
int RunEditor(RenderMode mode, bool smoke) {
    const auto app = Application::Create();
    if (!app) {
        std::cerr << "Cannot connect to the desktop session.\n";
        return 1;
    }
    std::shared_ptr<SublimeEditor> editor;
    std::shared_ptr<TextField>     search;
    std::shared_ptr<Label>         status;
    LayoutOptions                  options;
    options.on_event_ = [&](std::string_view action, ViewEvent&) {
        const auto query = search->GetText();
        if (!query.empty()) {
            status->SetText(editor->Find(query, action == "previous") ? "" : "未找到匹配项");
        }
    };
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(<Flex width="100%" height="100%" padding="18" gap="12" background="#111925">
          <Flex flex-direction="row" align-items="center" gap="8" height="34">
            <Label text="workspace.json" font-size="15" font-weight="600"
              text-color="#E7EEF8" height="30" />
            <Flex flex-grow="1" />
            <TextField id="search" width="150" height="32" placeholder="查找文本" on-submit="next"
              background="#1B2535" text-color="#E7EEF8" placeholder-color="#94A2B8"
              outline-color="#3D4A60" accent-color="#9FB4FA" />
            <Button text="上一处" width="65" height="32" on-click="previous"
              background="#303F58" text-color="#E7EEF8" />
            <Button text="下一处" width="65" height="32" on-click="next"
              background="#405483" text-color="#FFFFFF" />
          </Flex>
          <sublime-editor id="source" language="json" flex-grow="1" min-height="0"
            outline-width="1" corner-radius="8" />
          <Flex flex-direction="row" align-items="center" gap="8" height="20">
            <Label id="document-size" height="20" text-color="#94A2B8" font-size="12" />
            <Flex flex-grow="1" />
            <Label id="status" height="20" text-color="#E7EEF8" font-size="12" />
          </Flex>
        </Flex>)xml",
        options,
        error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    editor          = std::dynamic_pointer_cast<SublimeEditor>(root->FindViewById("source"));
    search          = std::dynamic_pointer_cast<TextField>(root->FindViewById("search"));
    status          = std::dynamic_pointer_cast<Label>(root->FindViewById("status"));
    const auto size = std::dynamic_pointer_cast<Label>(root->FindViewById("document-size"));
    const auto text = BuildSublimeEditorDocument();
    if (!editor || !search || !status || !size || !editor->SetText(text)) {
        return 1;
    }
    size->SetText(std::to_string(text.size()) + " 字符 · JSON");
    const auto window = app->OpenWindow(
        {.title_       = "sublime-editor",
         .width_       = 1000,
         .height_      = 720,
         .min_width_   = 540,
         .min_height_  = 300,
         .render_mode_ = mode});
    const auto host = ElementHost::Attach(window, root);
    if (!host) {
        return 1;
    }
    editor->SetSelection(0, 0);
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
                if (smoke) {
                    std::cout << "sublime-editor submitted with Skia " << renderer << '\n';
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
 * @brief Run the sample in the default or selected render mode.
 * @param argc Number of arguments.
 * @param argv Optional --cpu and --smoke switches.
 * @return Sample exit status.
 */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    auto mode  = RenderMode::GPU;
    bool smoke = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view option(argv[index]);
        if (option == "--cpu") {
            mode = RenderMode::CPU;
        } else if (option == "--smoke") {
            smoke = true;
        } else {
            std::cerr << "Usage: ui_sublime_editor [--cpu] [--smoke]\n";
            return 1;
        }
    }
    return Benchmark::RunEditor(mode, smoke);
}
