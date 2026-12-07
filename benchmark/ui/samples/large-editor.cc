/**
 * @file large-editor.cc
 * @brief Opens an interactive native editor with the large text benchmark fixtures.
 */

#include "../large-editor-document.h"

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI::Benchmark {
namespace {

/**
 * @brief Run the same editing, scrolling and resize paths as the large text benchmark.
 * @param renderMode Requested Skia renderer for the native window.
 * @param lines Number of numbered lines, each containing 50 Chinese characters.
 * @return Zero after the native window closes.
 */
int RunEditor(RenderMode renderMode, int lines) {
    const auto app = Application::Create();
    if (!app) {
        std::cerr << "Cannot connect to the desktop session.\n";
        return 1;
    }

    const bool                   extended  = lines == kExtendedEditorLines;
    const auto                   title     = extended ? "500 万字编辑器" : "50 万字编辑器";
    const auto                   lineLabel = extended ? "分段 · 100,000 行" : "分段 · 10,000 行";
    std::shared_ptr<TextField>   field;
    std::shared_ptr<Label>       status;
    std::shared_ptr<ElementHost> host;
    std::size_t                  middle = 0;
    const auto                   load   = [&](std::string_view mode, std::string_view label) {
        const auto document = BuildLargeEditorDocument(mode, lines);
        if (!field->SetText(document.text_)) {
            status->SetText("测试文档加载失败");
            return false;
        }
        middle = document.middle_offset_;
        status->SetText(label);
        field->SetSelection(0, 0);
        static_cast<void>(field->RequestFocus());
        return true;
    };
    LayoutOptions options;
    options.on_event_ = [&](std::string_view action, ViewEvent&) {
        if (action == "lines") {
            static_cast<void>(load({}, lineLabel));
        } else if (action == "mixed") {
            static_cast<void>(load("mixed-paragraph", "混合 · 短行夹一个超长段落"));
        } else if (action == "single") {
            static_cast<void>(load("single-paragraph", "单段 · 仅自动换行"));
        } else if (field->RequestFocus()) {
            const auto offset =
                action == "end" ? host->QueryTextInputState(TextInputQuery::SUMMARY).text_length_
                : action == "middle" ? middle
                                     : 0;
            field->SetSelection(offset, offset);
        }
    };
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(<Flex width="100%" height="100%" padding="16" gap="10" background="#EDF1F6">
          <Flex flex-direction="row" align-items="center" gap="8" height="36">
            <Button text="分段" width="70" height="34" on-click="lines" />
            <Button text="混合" width="70" height="34" on-click="mixed" />
            <Button text="单段" width="70" height="34" on-click="single" />
            <Flex flex-grow="1" />
            <Button text="开头" width="70" height="34" on-click="start" />
            <Button text="段内定位" width="94" height="34" on-click="middle" />
            <Button text="结尾" width="70" height="34" on-click="end" />
          </Flex>
          <Label id="status" height="24" font-size="14" text-color="#42516B" />
          <TextField id="document" multiline="true" flex-grow="1" min-height="0"
            font-size="16" background="#FFFFFF" text-color="#203048"
            border-color="#A4B3C9" border-width="1" corner-radius="8" />
        </Flex>)xml",
        options,
        error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    field             = std::dynamic_pointer_cast<TextField>(root->FindViewById("document"));
    status            = std::dynamic_pointer_cast<Label>(root->FindViewById("status"));
    const auto window = app->OpenWindow(
        {.title_       = title,
         .width_       = 900,
         .height_      = 620,
         .min_width_   = 520,
         .min_height_  = 280,
         .render_mode_ = renderMode});
    host = ElementHost::Attach(window, root);
    if (!field || !status || !host ||
        (extended && !field->SetAttribute("max-length", kExtendedEditorCapacity)) ||
        !load({}, lineLabel)) {
        return 1;
    }
    window->SetFrameSubmissionCallback(
        [title, weak = std::weak_ptr(window), actual = std::optional<RenderMode>{}](
            const FrameSubmission& frame) mutable {
            if (actual != frame.render_mode_) {
                actual = frame.render_mode_;
                if (const auto owner = weak.lock()) {
                    owner->SetTitle(
                        std::string(title) +
                        (frame.render_mode_ == RenderMode::GPU ? " · Skia GPU" : " · Skia CPU"));
                }
            }
        });
    app->Run();
    host.reset();
    return 0;
}

}
}

/**
 * @brief Open the native large text editor sample.
 * @param argc Number of arguments including the program name.
 * @param argv Optional --cpu and --5m flags to select the renderer and document size.
 * @return Process exit status.
 */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    auto renderMode = RenderMode::GPU;
    auto lines      = Benchmark::kLargeEditorLines;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--cpu") {
            renderMode = RenderMode::CPU;
        } else if (argument == "--5m") {
            lines = Benchmark::kExtendedEditorLines;
        } else {
            std::cerr << "Usage: ui_text_demo [--cpu] [--5m]\n";
            return 1;
        }
    }
    return Benchmark::RunEditor(renderMode, lines);
}
