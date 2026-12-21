/**
 * @file rich-editor.cc
 * @brief Opens an interactive native rich editing preview and its large-document mode.
 */

#include "design/png-proof.h"
#include "../rich-editor-document.h"

#include "common/strings/base64.h"
#include "ui/view/attr/attributes.h"
#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"
#include "ui/backend/key-event.h"
#include "ui/backend/window-options.h"
#include "ui/view/views.h"

#include <array>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>

/**
 * @brief Defines the document and native window used by the rich editor preview.
 */
namespace XOS::UI::Sample {
namespace {

/**
 * @brief Initial logical width of the preview.
 */
constexpr int kWidth = 920;

/**
 * @brief Initial logical height of the preview.
 */
constexpr int kHeight = 690;

/**
 * @brief Read the repository's existing coastline image as a self-contained Delta attachment.
 * @return Encoded image URL, or an empty string when the image cannot be read.
 */
std::string LoadImageData() {
    std::ifstream                   file(NXR_UI_RICH_EDITOR_IMAGE, std::ios::binary);
    const std::vector<std::uint8_t> bytes{
        std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    return bytes.empty() ? std::string{} : "data:image/jpeg;base64," + Common::EncodeBase64(bytes);
}

/**
 * @brief Build a short styled document with mixed writing systems and an inline image.
 * @param image Encoded raster asset.
 * @return Complete document Delta.
 */
std::string BuildSample(std::string_view image) {
    auto document = std::string(R"({"ops":[
        {"insert":"海岸札记","attributes":{"color":"#162A38"}},
        {"insert":"\n","attributes":{"header":1}},
        {"insert":"FIELD NOTES  /  海边、栈道与风","attributes":{"size":"13px","color":"#537281"}},
        {"insert":"\n\n"},
        {"insert":"风把浪花推向岸边。","attributes":{"bold":true}},
        {"insert":"沿着栈道走，听见水从礁石间退去。"},
        {"insert":"The tide turns. ","attributes":{"italic":true,"color":"#366E8E"}},
        {"insert":"记下这一刻","attributes":{"background":"#F5E5AF","color":"#4E3E20"}},
        {"insert":"。 🌊 "},
        {"insert":"旧路线","attributes":{"strike":true,"color":"#785957"}},
        {"insert":"\n\n"},)");
    document += R"({"insert":{"image":")";
    document += image;
    document += R"("},"attributes":{"width":"390","alt":"海岸照片"}},
        {"insert":"\n"},
        {"insert":"沿海栈道 · Coastline","attributes":{"size":"13px","italic":true,"color":"#537281"}},
        {"insert":"\n\n"},
        {"insert":"这段内容可以直接编辑。","attributes":{"underline":true}},
        {"insert":"你可以选择文字、替换图片前后的句子，或者从这里开始写。\n\n"},
        {"insert":"已划掉的记录","attributes":{"strike":true}},
        {"insert":" · 选择一段文字，试试工具栏的删除线。\n"}]})";
    return document;
}

/**
 * @brief Create a GPU-backed native window or rasterize the same UI for a preview image.
 * @param argc Command-line argument count.
 * @param argv Optional preview mode, PNG destination and startup language.
 * @return Zero after successful capture or after the window closes.
 */
int ShowEditor(int argc, char** argv) {
    std::string_view locale = "zh-CN";
    if (argc >= 3 && std::string_view(argv[argc - 2]) == "--locale") {
        locale = argv[argc - 1];
        argc -= 2;
    }
    std::string      error;
    auto&            localization = LocalizationManager::GetInstance();
    const std::array paths{std::filesystem::path(NXR_UI_COLOR_PICKER_STRINGS)};
    if (!localization.LoadFiles(paths, locale, "en", error)) {
        std::cerr << error << '\n';
        return 1;
    }

    const auto image = LoadImageData();
    if (image.empty()) {
        std::cerr << "Unable to read the sample image.\n";
        return 1;
    }
    const auto                               document = BuildSample(image);
    std::shared_ptr<RichEditor>              editor;
    std::shared_ptr<Label>                   status;
    std::shared_ptr<ElementHost>             host;
    std::unique_ptr<Application>             app;
    std::shared_ptr<Window>                  window;
    std::future<std::optional<RichDocument>> loading;
    bool                                     discardLoad  = false;
    Application::TimerId                     loadTimer    = 0;
    const auto                               loadDocument = [&](bool million) {
        if (loading.valid() || !app) {
            return;
        }
        discardLoad = false;
        const auto rows = million ? Benchmark::kRichStressMillionRows : 10000;
        loading = std::async(std::launch::async, [rows] {
            return RichDocument::ParseDelta(Benchmark::BuildRichStressDocument(rows));
        });
        status->SetText("正在准备文档…");
        loadTimer = app->StartTimer(std::chrono::milliseconds(16), true, [&, million] {
            if (loading.wait_for(std::chrono::seconds::zero()) != std::future_status::ready) {
                return;
            }
            app->CancelTimer(loadTimer);
            try {
                auto prepared = loading.get();
                if (discardLoad) {
                    return;
                }
                if (prepared && editor->SetDocument(std::move(*prepared))) {
                    status->SetText(
                        million ? "1,000,008 UTF-16 单元 · 250,002 个样式区间"
                                : "60,000 个样式区间 · 10,000 段");
                    editor->SetSelection(0, 0);
                    static_cast<void>(editor->RequestFocus());
                    return;
                }
            } catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
            }
            status->SetText("文档加载失败");
        });
    };
    const auto pickColor = [&](bool ink) {
        const auto format  = ink ? RichFormat::COLOR : RichFormat::BACKGROUND;
        const auto formats = editor->GetFormats();
        auto       initial = ink ? SkColor{0xFF326F96} : SkColor{0xFFF5E5AF};
        if (const auto* value = formats.FindScalar<std::string>(
                ink ? RichStrings::kColor : RichStrings::kBackground)) {
            initial = Detail::ParseColor(*value).value_or(initial);
        }
        const auto selection = editor->GetSelection();
        const auto revision = host->QueryTextInputState(TextInputQuery::SUMMARY).document_revision_;
        const auto picker   = ColorPickerWindow::Open(
            *app,
            {.title_ = localization.Format(ink ? "editor.ink" : "editor.highlight").value_or(""),
               .owner_ = window,
               .render_mode_ = RenderMode::CPU},
            initial,
            [weakEditor = std::weak_ptr(editor),
             weakHost   = std::weak_ptr(host),
             format,
             selection,
             revision](std::optional<SkColor> color) {
                const auto current  = weakEditor.lock();
                const auto attached = weakHost.lock();
                if (!current || !attached || !current->RequestFocus() || !color ||
                    current->GetSelection() != selection ||
                    attached->QueryTextInputState(TextInputQuery::SUMMARY).document_revision_ !=
                        revision) {
                    return;
                }
                static_cast<void>(
                    current->Format(format, Common::Value(ColorPickerWindow::FormatHex(*color))));
            });
        if (!picker) {
            status->SetText(localization.Format("editor.color_picker_error").value_or(""));
        }
    };
    LayoutOptions options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        if (action == "large" || action == "million") {
            loadDocument(action == "million");
            return;
        }
        if (action == "sample") {
            discardLoad = true;
            if (editor->SetDelta(document)) {
                status->SetText("海岸札记 · 示例文档");
                editor->SetSelection(0, 0);
                static_cast<void>(editor->RequestFocus());
            }
            return;
        }
        if (!host || !editor->RequestFocus()) {
            return;
        }
        if (action == "heading") {
            if (const auto* combo = dynamic_cast<ComboBox*>(&event.GetTarget())) {
                const auto level = static_cast<std::int64_t>(combo->GetSelectedIndex().value_or(0));
                static_cast<void>(editor->Format(
                    RichFormat::HEADER, level == 0 ? Common::Value{} : Common::Value(level)));
            }
        } else if (action == "font-size") {
            constexpr std::array<float, 12> sizes{0, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 64};
            if (const auto* combo = dynamic_cast<ComboBox*>(&event.GetTarget())) {
                const auto index = combo->GetSelectedIndex().value_or(0);
                if (index < sizes.size()) {
                    static_cast<void>(editor->SetSelectionFontSize(
                        index == 0 ? std::nullopt : std::optional(sizes[index])));
                }
            }
        } else if (action == "center" || action == "left" || action == "right") {
            static_cast<void>(
                editor->Format(RichFormat::ALIGN, Common::Value(std::string(action))));
        } else if (action == "numbered" || action == "bullet") {
            static_cast<void>(editor->Format(
                RichFormat::LIST,
                Common::Value(
                    action == "numbered" ? RichStrings::kOrdered : RichStrings::kBullet)));
        } else if (action == "quote") {
            static_cast<void>(editor->ToggleFormat(RichFormat::BLOCKQUOTE));
        } else if (action == "ink" || action == "highlight") {
            pickColor(action == "ink");
        } else if (action == "font" || action == "link") {
            const auto format = action == "font" ? RichFormat::FONT : RichFormat::LINK;
            const auto value  = action == "font" ? "monospace" : "https://quilljs.com/";
            static_cast<void>(editor->Format(format, Common::Value(value)));
        } else if (action == "image") {
            static_cast<void>(editor->InsertImage(image));
        } else if (action == "bold" || action == "italic" || action == "underline") {
            const auto symbol = action == "bold" ? 'b' : action == "italic" ? 'i' : 'u';
            static_cast<void>(host->OnKeyInput(
                {.symbol_  = static_cast<std::uint32_t>(symbol),
                 .pressed_ = true,
                 .control_ = true}));
        } else if (action == "strike") {
            static_cast<void>(editor->ToggleFormat(RichFormat::STRIKE));
        } else if (action == "clear-format") {
            static_cast<void>(editor->RemoveFormat());
        } else if (action == "undo" || action == "redo") {
            static_cast<void>(host->OnTextInput(
                MakeTextCommand(action == "undo" ? TextCommand::UNDO : TextCommand::REDO)));
        }
    };
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(<Flex direction="ltr" width="100%" height="100%" padding="24" gap="12" background="#EEF3F4">
          <Flex flex-direction="row" align-items="center" height="40" gap="8">
            <Label text="富文本编辑器" font-size="23" font-weight="700" text-color="#18303D" />
            <Flex flex-grow="1" />
            <Button text="示例文档" width="94" height="32" button-color="#DFE9EB" text-color="#1F3A49" corner-radius="6" on-click="sample" />
            <Button text="6 万区间" width="102" height="32" button-color="#285B65" text-color="#FFFFFF" corner-radius="6" on-click="large" />
            <Button text="百万字" width="88" height="32" button-color="#285B65" text-color="#FFFFFF" corner-radius="6" on-click="million" />
          </Flex>
          <Flex flex-direction="row" align-items="center" gap="6" height="42">
            <Button text="加粗" width="58" height="32" button-color="#FFFFFF" text-color="#1C3543" font-weight="700" corner-radius="6" on-click="bold" />
            <Button text="斜体" width="58" height="32" button-color="#FFFFFF" text-color="#1C3543" font-style="italic" corner-radius="6" on-click="italic" />
            <Button text="下划线" width="70" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="underline" />
            <Button text="删除线" width="70" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="strike" />
            <Button text="@string/editor.highlight" min-width="58" height="32" button-color="#F5E5AF" text-color="#4E3E20" corner-radius="6" on-click="highlight" />
            <Button text="清除格式" width="84" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="clear-format" />
            <Flex flex-grow="1" />
            <Button text="撤销" width="58" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="undo" />
            <Button text="重做" width="58" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="redo" />
          </Flex>
          <Flex flex-direction="row" align-items="center" gap="6" height="34">
            <ComboBox id="heading" items="正文|标题 1|标题 2|标题 3|标题 4|标题 5|标题 6" selected-index="0"
                width="100" height="32" button-color="#DFE9EB" text-color="#1F3A49" corner-radius="6"
                on-selection-changed="heading" />
            <Button text="左对齐" width="64" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="left" />
            <Button text="居中" width="58" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="center" />
            <Button text="右对齐" width="64" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="right" />
            <Button text="编号" width="54" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="numbered" />
            <Button text="项目符号" width="81" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="bullet" />
            <Button text="引用" width="54" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="quote" />
            <Button text="字体" width="54" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="font" />
            <ComboBox id="font-size" items="字号|12|14|16|18|20|24|28|32|36|48|64" selected-index="0"
                width="76" height="32" button-color="#DFE9EB" text-color="#1F3A49" corner-radius="6"
                on-selection-changed="font-size" />
            <Button text="@string/editor.ink" min-width="54" height="32" button-color="#FFFFFF" text-color="#326F96" corner-radius="6" on-click="ink" />
            <Button text="链接" width="54" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="link" />
            <Button text="插图" width="54" height="32" button-color="#FFFFFF" text-color="#1C3543" corner-radius="6" on-click="image" />
          </Flex>
          <RichEditor id="editor" flex-grow="1" min-height="0" font-size="18" text-color="#273C48"
            background="#FFFFFF" border-color="#C4D2D5" border-width="1" corner-radius="10"
            vertical-scrollbar="true" scrollbar-thumb-color="#8CABB0" />
          <Label id="status" text="海岸札记 · 示例文档" font-size="13" height="22" text-color="#526C78" />
        </Flex>)xml",
        options,
        error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    editor = std::dynamic_pointer_cast<RichEditor>(root->FindViewById("editor"));
    status = std::dynamic_pointer_cast<Label>(root->FindViewById("status"));
    if (!editor || !status || !editor->SetDelta(document)) {
        return 1;
    }
    editor->SetSelection(0, 0);
    if (argc == 3 && std::string_view(argv[1]) == "--snapshot") {
        return WriteProof(*root, kWidth, kHeight, 2, argv[2], {}, {}, 0);
    }
    if (argc == 3 && (std::string_view(argv[1]) == "--snapshot-color" ||
                      std::string_view(argv[1]) == "--snapshot-color-dark")) {
        const bool dark   = std::string_view(argv[1]) == "--snapshot-color-dark";
        const auto picker = ColorPickerWindow::CreateContent(
            0xCB326F96, {}, {}, {.dark_ = dark, .accent_ = dark ? 0xFF5FA4FF : 0xFF1768D1});
        const auto size = ColorPickerWindow::GetContentSize();
        return picker ? WriteProof(*picker, size.width(), size.height(), 2, argv[2], {}, {}, 0) : 1;
    }
    app = Application::Create();
    if (!app) {
        return 1;
    }
    window = app->OpenWindow({
        .title_       = "富文本编辑器",
        .width_       = kWidth,
        .height_      = kHeight,
        .min_width_   = 900,
        .min_height_  = 380,
        .render_mode_ = RenderMode::GPU,
    });
    host   = ElementHost::Attach(window, root);
    if (!host) {
        return 1;
    }
    window->SetFrameSubmissionCallback(
        [weak = std::weak_ptr(window)](const FrameSubmission& frame) {
            if (const auto window = weak.lock()) {
                window->SetTitle(
                    frame.render_mode_ == RenderMode::GPU ? "富文本编辑器 · Skia GPU"
                                                          : "富文本编辑器 · Skia CPU");
                window->SetFrameSubmissionCallback({});
            }
        });
    static_cast<void>(editor->RequestFocus());
    if (argc == 2 && std::string_view(argv[1]) == "--million") {
        loadDocument(true);
    } else if (argc == 2 && std::string_view(argv[1]) == "--color-picker") {
        static_cast<void>(app->StartTimer(std::chrono::milliseconds(100), false, [&] {
            if (editor->RequestFocus()) {
                editor->SetSelection(0, 4);
                pickColor(true);
            }
        }));
    }
    app->Run();
    return 0;
}

}
}

/**
 * @brief Open the native rich editor preview.
 * @param argc Number of command-line arguments.
 * @param argv Optional snapshot mode and destination.
 * @return Preview result.
 */
int main(int argc, char** argv) {
    return XOS::UI::Sample::ShowEditor(argc, argv);
}
