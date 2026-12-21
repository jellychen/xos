/**
 * @file gallery.cc
 * @brief Runs the native component workbench with theme, sizing and event inspection.
 */

#include "gallery.h"

#include "catalog.h"
#include "chart-specimens.h"

#include "common/format/format.h"
#include "common/strings/ascii.h"
#include "ui/view/attr/attributes.h"
#include "ui/view/attr/desktop-theme.h"
#include "ui/intl/localization-manager.h"
#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <array>
#include <cmath>
#include <utility>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Clickable rows in the virtual-list fixture.
 */
constexpr std::size_t kStressRows = 50000;

/**
 * @brief Width applied through the inspector during the native smoke test.
 */
constexpr int kCheckWidth = 220;

/**
 * @brief Height applied through the inspector during the native smoke test.
 */
constexpr int kCheckHeight = 44;

/**
 * @brief Leading folder glyph for the menu's open command.
 */
constexpr std::string_view kOpenIcon = R"svg(
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16">
  <path d="M2 5V4h4l1.5 1.5H14V12H2V5Z" fill="none" stroke="#7C8183"
        stroke-width="1.25" stroke-linejoin="round"/>
</svg>)svg";

/**
 * @brief Set the local WebView sample's colors from the same palette as its Skia controls.
 * @param web Native browser fixture.
 * @param background Panel color shared with the rest of the workbench.
 * @param ink Default text color.
 */
void SetWebPreview(WebView& web, SkColor background, SkColor ink) {
    constexpr auto kPage = R"html(
<!doctype html>
<html lang="en"><meta charset="utf-8">
<style>
  body {{ margin: 12px; font: 12px system-ui; color: {}; }}
  :root {{ background: {}; color-scheme: {}; }}
  h1 {{ margin: 0 0 8px; font-size: 14px; font-weight: 600; }}
  input {{ box-sizing: border-box; height: 24px; font: inherit; }}
</style>
<h1>Native WebView</h1><input aria-label="Web input" placeholder="Type in this page">
</html>)html";
    web.SetHtml(Common::Format(
        kPage,
        ColorPickerWindow::FormatHex(ink),
        ColorPickerWindow::FormatHex(background),
        SkColorGetR(background) < 128 ? "dark" : "light"));
}

/**
 * @brief Paint a path and color swatches inside the programmable sample.
 * @param canvas Borrowed sample canvas.
 * @param bounds Logical sample extent.
 */
void DrawCanvas(SkCanvas& canvas, const SkRect& bounds) {
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(0xff172236);
    canvas.drawRoundRect(bounds, 10, 10, paint);
    const auto plot = bounds.makeInset(bounds.width() * .09f, bounds.height() * .17f);
    if (plot.isEmpty()) {
        return;
    }
    paint.setColor(0xff45556d);
    canvas.drawLine(plot.left(), plot.bottom(), plot.right(), plot.bottom(), paint);
    canvas.drawLine(plot.left(), plot.top(), plot.left(), plot.bottom(), paint);
    constexpr std::array             kHeights{.25f, .57f, .43f, .79f, .63f, .91f};
    constexpr std::array<SkColor, 3> kColors{0xff7aacf9, 0xff6cddcc, 0xfff1be77};
    const float                      step = plot.width() / (kHeights.size() + 1);
    for (std::size_t index = 0; index < kHeights.size(); ++index) {
        const auto x = plot.left() + (index + .55f) * step;
        paint.setColor(kColors[index % kColors.size()]);
        canvas.drawRoundRect(
            SkRect::MakeXYWH(
                x,
                plot.bottom() - kHeights[index] * plot.height(),
                step * .6f,
                kHeights[index] * plot.height()),
            3,
            3,
            paint);
    }
}

/**
 * @brief Format a semantic event in the inspector without recording password input.
 * @param event Borrowed active event.
 * @param redact True for a password-field change.
 * @return Displayable name and payload.
 */
std::string DescribeEvent(ViewEvent& event, bool redact) {
    std::string text(event.GetType());
    if (redact) {
        return text + " · password edited";
    }
    const auto& value = event.GetValue();
    if (const auto* string = std::get_if<std::string>(&value)) {
        text += " · " + *string;
    } else if (const auto* checked = std::get_if<bool>(&value)) {
        text += *checked ? " · true" : " · false";
    } else if (const auto* fraction = std::get_if<float>(&value)) {
        text += Common::Format(" · {:.3f}", *fraction);
    } else if (const auto* number = std::get_if<double>(&value)) {
        text += Common::Format(" · {:.3f}", *number);
    } else if (const auto* pointer = std::get_if<PointerEvent>(&value)) {
        text += Common::Format(" · {:.0f}, {:.0f}", pointer->x_, pointer->y_);
    }
    return text;
}

}

/**
 * @brief Load the workbench and select its first specimen.
 * @param directory Gallery assets under the benchmark sample directory.
 * @param error Receives XML or setup diagnostics.
 * @return True when the shell and initial sample are available.
 */
bool Gallery::Load(const std::filesystem::path& directory, std::string& error) {
    directory_ = directory;
    auto theme = LoadThemeFile(directory / "theme.xml", error);
    if (!theme) {
        return false;
    }
    InstallDesktopTheme(*theme, {}, DesktopThemePreset::WORKBENCH);
    theme->SetResource("color/window-shell", "@color/shell");
    theme_session_ = std::make_shared<ThemeSession>(std::move(*theme));
    root_ = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayoutFile(directory / "layout.xml", MakeOptions(), error));
    if (!root_) {
        return false;
    }
    stage_      = Find<ElementGroup>("stage");
    navigation_ = Find<ListView>("catalog");
    geometry_   = Find<Label>("geometry");
    renderer_   = Find<Label>("renderer");
    if (!stage_ || !navigation_ || !geometry_ || !renderer_ || !Find<Label>("title") ||
        !Find<Label>("events") || !Find<TextField>("width") || !Find<TextField>("height") ||
        !Find<Label>("size-status") || !Find<Label>("matches") ||
        !Find<ScrollView>("stage-scroll") || !Find<Button>("apply") || !Find<ComboBox>("theme")) {
        error = "Missing a required inspector element.";
        return false;
    }
    Filter({});
    return SelectByName("Controls", error);
}

/**
 * @brief Select a known specimen for initial debugging or screenshot export.
 * @param name Exact catalog title.
 * @param error Receives a diagnostic if the name or specimen cannot be loaded.
 * @return True when the specimen was installed.
 */
bool Gallery::SelectByName(std::string_view name, std::string& error) {
    const auto catalog = GetGalleryCatalog();
    for (std::size_t index = 0; index < catalog.size(); ++index) {
        if (catalog[index].title_ == name) {
            navigation_->ScrollToIndex(index);
            return Select(index, true, error);
        }
    }
    error = Common::Format("Unknown component {}", name);
    return false;
}

/**
 * @brief Refresh both attached XML colors and the visible recycled list rows.
 * @param dark Optional light or dark override.
 * @return True when the active palette was applied.
 */
bool Gallery::SetAppearance(std::optional<bool> dark) {
    appearance_override_ = dark;
    if (const auto picker = Find<ComboBox>("theme")) {
        static_cast<void>(picker->SetSelectedIndex(!dark ? 0 : *dark ? 2 : 1));
    }
    auto appearance  = system_appearance_;
    appearance.dark_ = dark.value_or(appearance.dark_);
    auto next = theme_session_->GetTheme();
    UpdateDesktopColors(next, appearance, DesktopThemePreset::WORKBENCH);
    if (window_ && window_->GetBackdrop() != WindowBackdrop::NONE) {
        next.SetResource("color/window-shell", "transparent");
    }
    if (next == theme_session_->GetTheme()) {
        return true;
    }
    if (!theme_session_->SetTheme(std::move(next))) {
        return false;
    }
    static_cast<void>(navigation_->RefreshItems(0, visible_.size()));
    if (const auto list = std::dynamic_pointer_cast<ListView>(target_)) {
        static_cast<void>(list->RefreshItems(0, kStressRows));
    } else if (const auto web = std::dynamic_pointer_cast<WebView>(target_)) {
        SetWebPreview(*web, Color("@color/panel"), Color("@color/ink"));
    }
    return true;
}

/**
 * @brief Reuse the Markdown document while changing its packaged appearance.
 * @param variant Identifier in the workbench's Markdown theme package.
 * @param error Receives a sample or package diagnostic.
 * @return True when the preview accepted the variant.
 */
bool Gallery::SelectMarkdownThemeVariant(std::string_view variant, std::string& error) {
    const auto target = target_;
    const auto* component = dynamic_cast<MarkdownView*>(target.get()) ? "MarkdownView"
                          : dynamic_cast<MarkdownEditor*>(target.get()) ? "MarkdownEditor"
                                                                      : nullptr;
    if (!component) {
        error = "Select MarkdownView or MarkdownEditor to use the Markdown theme package.";
        return false;
    }
    const auto package = LoadThemePackage(directory_ / "markdown-theme-pack", error);
    if (!package) {
        return false;
    }
    const auto* theme = package->GetTheme(variant);
    if (!theme) {
        error = "Unknown Markdown theme variant: " + std::string(variant);
        return false;
    }
    const auto properties = theme->GetAttributes(component);
    if (!properties || properties->empty()) {
        error = "Missing Markdown theme for " + std::string(component);
        return false;
    }
    for (const auto& [name, value] : *properties) {
        const auto resolved = theme->Resolve(value);
        if (!resolved || !target->SetAttribute(name, *resolved)) {
            error = "Invalid Markdown theme attribute: " + name;
            return false;
        }
    }
    return true;
}

/**
 * @brief Read the current gallery color for dynamically created sample rows.
 * @param resource Complete palette key including @color/.
 * @return Current role color.
 */
SkColor Gallery::Color(std::string_view resource) const {
    const auto value = theme_session_->GetTheme().Resolve(resource);
    return value ? Detail::ParseColor(*value).value_or(SK_ColorTRANSPARENT) : SK_ColorTRANSPARENT;
}

/**
 * @brief Build, resize and lay out every sample with both palettes.
 * @param error Receives the failed specimen and reason.
 * @return True when all specimens are usable under the shared layout contract.
 */
bool Gallery::Check(std::string& error) {
    error.clear();
    auto compact = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
        <Flex flex-direction="row" align-items="start" gap="6">
          <Button id="compact-button" text="Save" />
          <TextField id="compact-input" text="Keep this edit" />
          <Button id="oversized-button" text="Custom size" height="40" font-size="20" />
        </Flex>)",
        MakeOptions(),
        error));
    if (!compact) {
        return false;
    }
    compact->Layout(SkSize::Make(420, 84));
    const auto button = std::dynamic_pointer_cast<Button>(compact->FindViewById("compact-button"));
    const auto input = std::dynamic_pointer_cast<TextField>(compact->FindViewById("compact-input"));
    const auto oversized =
        std::dynamic_pointer_cast<Button>(compact->FindViewById("oversized-button"));
    if (!button || !input || !oversized || button->GetFontSize() != 12 ||
        button->GetBounds().height() != 24 || input->GetBounds().height() < 24 ||
        input->GetBounds().height() > 25 || oversized->GetBounds().height() != 40 ||
        oversized->GetFontSize() != 20 || !input->SetText("Unsaved edit") || !SetAppearance(true) ||
        input->GetText() != "Unsaved edit") {
        error =
            "Compact controls or an in-place theme change did not preserve their sizing and value.";
        return false;
    }
    for (bool dark : {false, true}) {
        if (!SetAppearance(dark)) {
            error = "Could not update the gallery palette.";
            return false;
        }
        for (std::size_t index = 0; index < GetGalleryCatalog().size(); ++index) {
            std::string failure;
            if (!Select(index, true, failure)) {
                error += failure + '\n';
                continue;
            }
            root_->Layout(SkSize::Make(kGalleryWidth, kGalleryHeight));
            if (target_->GetBounds().isEmpty()) {
                error +=
                    std::string(GetGalleryCatalog()[index].title_) + " has no initial bounds.\n";
                continue;
            }
            if (!target_->SetSize("65%", "40") || target_->SetSize("25%", "-1")) {
                error += std::string(GetGalleryCatalog()[index].title_) + " rejected resizing.\n";
                continue;
            }
            root_->Layout(SkSize::Make(kGalleryWidth, kGalleryHeight));
            if (target_->GetBounds().width() <= 0 || target_->GetBounds().height() <= 0) {
                error += std::string(GetGalleryCatalog()[index].title_) + " has empty bounds.\n";
            }
        }
    }
    if (!error.empty()) {
        return false;
    }
    Filter("RecyclerView");
    if (visible_.size() != 1 || GetGalleryCatalog()[visible_.front()].title_ != "ListView") {
        error = "The catalog did not resolve a built-in alias.";
        return false;
    }
    Filter({});
    if (!SetAppearance(false) || !Select(0, true, error)) {
        return false;
    }
    root_->Layout(SkSize::Make(900, 540));
    const auto width  = Find<TextField>("width")->GetBounds().width();
    const auto height = Find<TextField>("height")->GetBounds().width();
    if (width < 76 || height < 76 || width + height > 198) {
        error = "The two size editors do not fit side by side at the minimum window size.";
        return false;
    }
    return true;
}

/**
 * @brief Open a nonactivating theme menu and request new dimensions before selection.
 * @param host Attached native host with current geometry.
 * @return True when both commands reached their targets.
 */
bool Gallery::BeginInteractionCheck(ElementHost& host) {
    const auto theme = Find<ComboBox>("theme");
    const auto key   = [&](TextCommand command) {
        return host.OnTextInput(MakeTextCommand(command));
    };
    return target_->RequestFocus() && key(TextCommand::ACTIVATE) && !messages_.empty() &&
           messages_.front() == "click" && theme->RequestFocus() && key(TextCommand::DOWN) &&
           theme->IsOpen() && theme->SetOptionsSize(SkSize::Make(252, 90));
}

/**
 * @brief Open the control's real popup and reveal two distinct dropdown states.
 * @param host Window or in-memory host currently displaying the specimen.
 * @return True when the specimen has an open popup.
 */
bool Gallery::OpenCurrentPopup(ElementHost& host) {
    if (!target_->RequestFocus()) {
        return false;
    }
    if (auto combo = std::dynamic_pointer_cast<ComboBox>(target_)) {
        return combo->OpenOptions() && host.OnTextInput(MakeTextCommand(TextCommand::DOWN)) &&
               combo->IsOpen();
    }
    if (auto date = std::dynamic_pointer_cast<DatePicker>(target_)) {
        return date->OpenCalendar();
    }
    const auto title = GetGalleryCatalog()[selected_].title_;
    if (title == "Popup" || title == "MenuWindow") {
        return OpenOverlay(title == "Popup" ? "popup" : "menu", *target_);
    }
    if (app_) {
        if (title == "Dialog") {
            return OpenOverlay("dialog", *target_);
        }
        if (title == "MessageBox") {
            return OpenOverlay("message", *target_);
        }
        if (title == "ColorPickerWindow") {
            return OpenOverlay("color-picker", *target_);
        }
        if (title == "FilePickerWindow") {
            return OpenOverlay("file-picker", *target_);
        }
    }
    return false;
}

/**
 * @brief Commit a selection from the open dropdown and resize the primary specimen.
 * @param host Attached native host with current geometry.
 * @return True when the callbacks were dispatched and logged.
 */
bool Gallery::CheckInteraction(ElementHost& host) {
    const auto activate = [&](Element& element) {
        return element.RequestFocus() && host.OnTextInput(MakeTextCommand(TextCommand::ACTIVATE));
    };
    const auto width  = std::to_string(kCheckWidth);
    const auto height = std::to_string(kCheckHeight);
    const auto theme  = Find<ComboBox>("theme");
    const auto key    = [&](TextCommand command) {
        return host.OnTextInput(MakeTextCommand(command));
    };
    return theme->IsOpen() && key(TextCommand::END) && key(TextCommand::ENTER) &&
           !theme->IsOpen() && appearance_override_ == true &&
           Find<TextField>("width")->SetText(width) && Find<TextField>("height")->SetText(height) &&
           activate(*Find<Button>("apply")) && requested_size_ && requested_size_->first == width &&
           requested_size_->second == height;
}

/**
 * @brief Verify the new logical dimensions were applied on a native frame.
 * @return True when the inspector's requested width and height were both applied.
 */
bool Gallery::HasCheckedSize() const noexcept {
    return measured_ == SkSize::Make(kCheckWidth, kCheckHeight);
}

/**
 * @brief Retain the desktop session for native overlay demonstrations.
 * @param app Application owned by the run loop.
 * @param window Live workbench window.
 */
void Gallery::BindWindow(Application& app, const std::shared_ptr<Window>& window) {
    app_    = &app;
    window_ = window;
    window_->SetAppearanceCallback([this](WindowAppearance appearance) {
        system_appearance_ = appearance;
        if (!SetAppearance(appearance_override_)) {
            Log("Could not apply the window appearance.");
        }
    });
}

/**
 * @brief Retrieve the root for attaching the native host or taking a preview.
 * @return Owned workbench view tree.
 */
[[nodiscard]] const std::shared_ptr<ElementGroup>& Gallery::GetRoot() const noexcept {
    return root_;
}

/**
 * @brief Report final logical dimensions and the associated physical scale.
 * @param scale Physical pixels per logical unit.
 */
void Gallery::RefreshGeometry(float scale) {
    const auto bounds = target_->GetBounds();
    const auto size   = SkSize::Make(bounds.width(), bounds.height());
    if (size != measured_ || scale != measured_scale_) {
        measured_       = size;
        measured_scale_ = scale;
        geometry_->SetText(
            Common::Format(
                "{:g} × {:g} logical px · {:g}× scale", size.width(), size.height(), scale));
    }
}

/**
 * @brief Show the backend that actually rendered a native frame.
 * @param mode Render backend reported by the platform.
 */
void Gallery::RecordBackend(RenderMode mode) {
    render_mode_ = mode;
    renderer_->SetText(mode == RenderMode::GPU ? "Skia · GPU" : "Skia · CPU");
}

/**
 * @brief Find a known inspector view by XML identity.
 * @tparam Type Required component type.
 * @param id Stable XML identity.
 * @return Owned view or null when loading an invalid fixture.
 */
template <class Type>
std::shared_ptr<Type> Gallery::Find(std::string_view id) const {
    return root_ ? std::dynamic_pointer_cast<Type>(root_->FindViewById(id)) : nullptr;
}

/**
 * @brief Rebuild the visible navigation index and reuse its row views.
 * @param query Case-insensitive name, category or alias fragment.
 */
void Gallery::Filter(std::string_view query) {
    const auto needle  = XOS::Common::ToLowerAscii(XOS::Common::TrimAsciiWhitespace(query));
    const auto catalog = GetGalleryCatalog();
    visible_.clear();
    for (std::size_t index = 0; index < catalog.size(); ++index) {
        const auto& item = catalog[index];
        if (XOS::Common::ToLowerAscii(item.title_).find(needle) != std::string::npos ||
            XOS::Common::ToLowerAscii(item.keywords_).find(needle) != std::string::npos) {
            visible_.push_back(index);
        }
    }
    Find<Label>("matches")->SetText(
        Common::Format("{} of {} components", visible_.size(), catalog.size()));
    static_cast<void>(navigation_->SetItems(
        visible_.size(),
        [] {
            auto row = std::make_shared<Button>();
            row->SetAttribute("text-align", "left");
            row->SetFontSize(12);
            row->SetAttribute("min-height", "24");
            row->SetAttribute("padding-horizontal", "7");
            row->SetAttribute("padding-vertical", "3");
            row->SetCornerRadius(5);
            row->SetAttribute("cursor", "pointer");
            return row;
        },
        [this](Element& view, std::size_t rowIndex) {
            auto&      row   = static_cast<Button&>(view);
            const auto index = visible_[rowIndex];
            row.SetText(GetGalleryCatalog()[index].title_);
            row.SetAttribute(
                "button-color",
                index == selected_ ? theme_session_->GetTheme().Resolve("@color/highlight").value_or("transparent")
                                   : "transparent");
            row.SetAttribute(
                "hover-background",
                theme_session_->GetTheme().Resolve(index == selected_ ? "@color/highlight" : "@color/hover")
                    .value_or("transparent"));
            row.SetAttribute("font-weight", index == selected_ ? "620" : "400");
            row.SetAttribute(
                "focus-ring-color", theme_session_->GetTheme().Resolve("@color/focus").value_or("transparent"));
            row.SetAttribute("focus-ring-width", "1");
            row.SetTextColor(Color(index == selected_ ? "@color/ink" : "@color/muted"));
            row.SetOnClick([this, index] {
                std::string error;
                if (!Select(index, true, error)) {
                    Log(std::move(error));
                }
            });
        }));
}

/**
 * @brief Replace the preview with one complete XML sample.
 * @param index Index into the unfiltered catalog.
 * @param resetSize Whether to discard the last override and use the specimen dimensions.
 * @param error Receives the component name and diagnostic on failure.
 * @return True when the selected sample was installed.
 */
bool Gallery::Select(std::size_t index, bool resetSize, std::string& error) {
    const auto& definition = GetGalleryCatalog()[index];
    auto        next       = BuildLayoutXml(definition.xml_, MakeOptions(), error);
    auto        target     = next && next->GetId() == "sample" ? next : nullptr;
    if (!target) {
        if (const auto group = std::dynamic_pointer_cast<ElementGroup>(next)) {
            target = group->FindViewById("sample");
        }
    }
    if (!target || !ConfigureSample(*target, definition.title_)) {
        error = std::string(definition.title_) + " · " +
                (error.empty() ? "Missing or invalid sample view" : error);
        return false;
    }
    if (!resetSize && requested_size_) {
        static_cast<void>(target->SetSize(requested_size_->first, requested_size_->second));
    }
    const auto old = selected_;
    if (!stage_->AddChild(next)) {
        error = "Could not mount the sample.";
        return false;
    }
    if (preview_) {
        static_cast<void>(stage_->RemoveChild(*preview_));
    }
    preview_  = std::move(next);
    target_   = std::move(target);
    selected_ = index;
    if (resetSize) {
        requested_size_.reset();
        static_cast<void>(Find<TextField>("width")->SetText({}));
        static_cast<void>(Find<TextField>("height")->SetText({}));
        const auto status = Find<Label>("size-status");
        status->SetTextColor(Color("@color/ink"));
        status->SetText("Use pixels, %, or auto.");
    }
    Find<ScrollView>("stage-scroll")->ScrollTo(0);
    Find<Label>("title")->SetText(definition.title_);
    for (std::size_t row = 0; row < visible_.size(); ++row) {
        if (visible_[row] == old || visible_[row] == selected_) {
            navigation_->RefreshItem(row);
        }
    }
    return true;
}

/**
 * @brief Provide the selected theme, asset root and event callback to an XML build.
 * @return Build options whose borrowed theme lives as long as the workbench.
 */
[[nodiscard]] LayoutOptions Gallery::MakeOptions() {
    return {
        .directory_ = directory_,
        .on_event_  = [this](std::string_view action, ViewEvent& event) { Handle(action, event); },
        .theme_session_ = theme_session_,
    };
}

/**
 * @brief Populate fixtures that need application data or custom Skia drawing.
 * @param target The sample's primary resizable element.
 * @param specimen Catalog entry whose data is being built.
 * @return True when the sample model was installed.
 */
bool Gallery::ConfigureSample(Element& target, std::string_view specimen) {
    if (auto* canvas = dynamic_cast<CanvasView*>(&target)) {
        canvas->SetDrawHandler(DrawCanvas);
    } else if (auto* board = dynamic_cast<CanvasBoard*>(&target)) {
        const auto bounds = SkRect::MakeWH(304, 184);
        return board->Replace(bounds, [&](SkCanvas* canvas) { DrawCanvas(*canvas, bounds); });
    } else if (auto* chart = dynamic_cast<Charts*>(&target)) {
        return ConfigureCharts(*chart, specimen);
    } else if (auto* tree = dynamic_cast<TreeView*>(&target)) {
        static constexpr std::array names{
            "pet", "benchmark", "ui", "components", "ui", "element.cc", "tree-view.cc",
            "rich-text.cc", "common", "task", "README.md", "Generated records"};
        std::vector<TreeNode> nodes{
            {0, 0, true}, {1, 1, true}, {2, 2}, {3, 1, true}, {4, 2, true}, {5, 3},
            {6, 3}, {7, 3}, {8, 1, true}, {9, 2}, {10, 1}, {11, 1}};
        nodes.reserve(1'000'000);
        for (std::uint64_t id = nodes.size(); id < 1'000'000; ++id) {
            nodes.push_back({id, 2});
        }
        return tree->SetNodes(nodes, [](std::uint64_t id) {
            return id < names.size() ? std::string(names[id])
                                     : Common::Format("record-{:06}.json", id - names.size() + 1);
        }) && tree->Select(6);
    } else if (auto* list = dynamic_cast<ListView*>(&target)) {
        std::vector<float> heights(kStressRows);
        for (std::size_t index = 0; index < heights.size(); ++index) {
            heights[index] = index % 7 == 0 ? 40.f : 24.f;
        }
        return list->SetSizedItems(
            heights,
            [] { return std::make_shared<Button>(); },
            [this](Element& view, std::size_t index) {
                auto& row = static_cast<Button&>(view);
                row.SetAttribute("text-align", "left");
                row.SetAttribute("min-height", "0");
                row.SetFontSize(12);
                row.SetText(Common::Format("Record {:05}", index + 1));
                row.SetTextColor(Color("@color/ink"));
                row.SetAttribute(
                    "button-color",
                    theme_session_->GetTheme().Resolve(index % 2 ? "@color/panel" : "@color/hover")
                        .value_or("transparent"));
                row.SetOnClick([this, index] { Log(Common::Format("row-click · {}", index + 1)); });
            });
    } else if (auto* console = dynamic_cast<ConsoleView*>(&target)) {
        console->AppendLine("Build completed");
        console->AppendLine("Enter a command to test the input.");
    } else if (auto* web = dynamic_cast<WebView*>(&target)) {
        SetWebPreview(*web, Color("@color/panel"), Color("@color/ink"));
    } else if (dynamic_cast<ActivityIndicator*>(&target)) {
        indicator_running_ = true;
    }
    return true;
}

/**
 * @brief Apply both width and height together and surface malformed settings.
 */
void Gallery::ApplySize() {
    const auto width  = Find<TextField>("width")->GetText();
    const auto height = Find<TextField>("height")->GetText();
    auto       status = Find<Label>("size-status");
    if (!target_->SetSize(width, height)) {
        status->SetTextColor(Color("@color/error"));
        status->SetText("Enter both dimensions. Use pixels, %, or auto.");
        return;
    }
    requested_size_.emplace(width, height);
    status->SetTextColor(Color("@color/success"));
    status->SetText("Size applied.");
    Log(Common::Format("resize · {} × {}", width, height));
}

/**
 * @brief Run native or sample actions or log an ordinary semantic event.
 * @param action XML callback identity.
 * @param event Borrowed semantic event.
 */
void Gallery::Handle(std::string_view action, ViewEvent& event) {
    if (action == "filter") {
        Filter(static_cast<TextField&>(event.GetTarget()).GetText());
    } else if (action == "tree-search" || action == "tree-search-key") {
        if (action == "tree-search-key" && std::get<TextCommand>(event.GetValue()) != TextCommand::ENTER) {
            return;
        }
        event.PreventDefault();
        if (const auto tree = std::dynamic_pointer_cast<TreeView>(target_)) {
            const auto query = Find<TextField>("tree-query")->GetText();
            if (!query.empty()) {
                static_cast<void>(tree->SearchAndReveal(query, {.after_ = tree->GetSelection()}));
            }
        }
    } else if (action == "theme") {
        const auto selected = Find<ComboBox>("theme")->GetSelectedIndex().value_or(0);
        if (!SetAppearance(selected == 0 ? std::nullopt : std::optional(selected == 2))) {
            Log("Could not update the palette.");
        }
    } else if (action == "reset") {
        std::string error;
        if (!Select(selected_, true, error)) {
            Log(std::move(error));
        }
    } else if (action == "resize") {
        ApplySize();
    } else if (action == "clear-events") {
        messages_.clear();
        UpdateLog();
    } else if (
        action == "popup" || action == "dialog" || action == "message" || action == "menu" ||
        action == "color-picker" || action == "file-picker") {
        OpenOverlay(action, event.GetTarget());
    } else if (action == "switch-page") {
        auto& stack = static_cast<StackedView&>(*target_);
        static_cast<void>(stack.SetCurrentIndex(stack.GetCurrentIndex() == 0 ? 1 : 0));
    } else if (action == "progress") {
        static_cast<ProgressBar&>(*target_).SetValue(std::get<float>(event.GetValue()));
        Log(DescribeEvent(event, false));
    } else if (action == "toggle-indicator") {
        indicator_running_ = !indicator_running_;
        static_cast<ActivityIndicator&>(*target_).SetRunning(indicator_running_);
        Log(indicator_running_ ? "running · true" : "running · false");
    } else if (action == "board-draw") {
        auto& board = static_cast<CanvasBoard&>(*target_);
        const auto bounds = SkRect::MakeSize(board.GetCanvasMetrics().logical_size_);
        if (board.Replace(bounds, [&](SkCanvas* canvas) { DrawCanvas(*canvas, bounds); })) {
            Log("CanvasBoard drawing submitted");
        }
    } else if (action == "board-clear") {
        if (static_cast<CanvasBoard&>(*target_).Clear()) {
            Log("CanvasBoard cleared");
        }
    } else {
        Log(DescribeEvent(event, action == "redact"));
    }
}

/**
 * @brief Open the overlay fixture with the live host and log its result.
 * @param action Popup, dialog or message-box fixture.
 * @param anchor Trigger within the preview tree.
 * @return True when the overlay opened.
 */
bool Gallery::OpenOverlay(std::string_view action, Element& anchor) {
    constexpr std::string_view kContent = R"xml(
      <Flex background="@color/panel" padding="14">
        <Flex id="overlay-content" gap="7">
          <Label style="Heading" text="Workspace name" />
          <TextField placeholder="Enter a name" accessibility-label="Workspace name" />
          <Button text="Done" style="DesktopPrimary" width="68" align-self="end"
                  window-action="close" />
        </Flex>
      </Flex>)xml";
    constexpr std::string_view kImageDetails = R"xml(
      <Flex background="@color/panel" padding="14" corner-radii="5 10 10 10"
            clip-to-outline="true" border-width="0.75" border-color="@color/field-line">
        <Flex id="overlay-content" gap="7">
          <Label style="Heading" text="Image caption" />
          <TextField placeholder="Enter a caption" accessibility-label="Image caption" />
          <Flex flex-direction="row" gap="8" align-items="center" height="24">
            <Label text="Background blur" />
            <Slider id="blur" flex-basis="0" flex-grow="1" flex-shrink="1" min-width="0" height="24"
                    accessibility-label="Background blur" value="0.375" />
            <Label id="blur-value" width="44" flex-shrink="0" text-align="right" text="12 px" />
          </Flex>
        </Flex>
      </Flex>)xml";
    bool                       opened   = false;
    if (action == "color-picker" && app_) {
        opened = static_cast<bool>(ColorPickerWindow::Open(
            *app_, {.owner_ = window_}, Color("@color/accent"), [this](auto value) {
                Log(value ? ColorPickerWindow::FormatHex(*value) : "Color picker dismissed");
            }));
    } else if (action == "file-picker" && app_) {
        FilePickerOptions options;
        options.window_.owner_ = window_;
        options.window_.render_mode_ = render_mode_;
        const auto chinese = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
        options.filters_ = {
            {chinese ? "所有文件" : "All files", {}},
            {chinese ? "图像" : "Images", {"png", "jpg", "gif"}}};
        opened = static_cast<bool>(FilePickerWindow::Open(*app_, std::move(options), [this](auto paths) {
            if (paths && !paths->empty()) {
                const auto text = paths->front().u8string();
                Log(std::string(text.begin(), text.end()));
            } else {
                Log("File picker dismissed");
            }
        }));
    } else if (action == "menu") {
        const MenuStyle style{
            .width_         = 196,
            .row_height_    = 24,
            .background_    = Color("@color/popup"),
            .border_        = Color("@color/field-line"),
            .hover_         = Color("@color/highlight"),
            .text_          = Color("@color/ink"),
            .disabled_text_ = Color("@color/disabled-ink"),
            .accent_        = Color("@color/mark"),
            .gap_           = 3,
            .font_size_     = 12,
        };
        opened = MenuWindow::Open(
            anchor,
            {
                {.text_      = "Open",
                 .svg_icon_  = std::string(kOpenIcon),
                 .on_select_ = [this] { Log("Open selected"); }},
                {.text_ = "Options",
                 .children_ =
                     {{.text_      = "New window",
                       .on_select_ = [this] { Log("New window selected"); }}}},
                {},
                {.text_      = "Show previews",
                 .on_select_ = [this] { Log("Preview setting selected"); },
                 .checked_   = true},
                {.text_ = "Export", .enabled_ = false},
        },
            {},
            style);
    } else if (action == "message" && app_) {
        MessageBoxOptions options;
        options.window_.owner_       = window_;
        options.window_.render_mode_ = render_mode_;
        options.window_.title_       = "Confirm action";
        options.message_             = "Apply the sample changes to this workbench session?";
        options.buttons_             = {"Cancel", "Apply"};
        options.cancel_button_       = 0;
        options.theme_               = &theme_session_->GetTheme();
        options.default_button_      = 1;
        opened = static_cast<bool>(MessageBox::Show(*app_, options, [this](auto result) {
            Log(result ? Common::Format("message-result · {}", *result) : "message-dismissed");
        }));
    } else {
        std::string error;
        auto content = std::dynamic_pointer_cast<ElementGroup>(
            BuildLayoutXml(action == "popup" ? kImageDetails : kContent, MakeOptions(), error));
        if (action == "popup" && content) {
            const auto body = content->FindViewById("overlay-content");
            const auto slider = std::static_pointer_cast<Slider>(content->FindViewById("blur"));
            const auto value = std::static_pointer_cast<Label>(content->FindViewById("blur-value"));
            if (system_appearance_.increased_contrast_) {
                slider->SetEnabled(false);
                value->SetText("Off");
            } else {
                const auto fill = Color("@color/panel");
                content->SetBackground(SkColorSetA(fill, SkColorGetR(fill) < 128 ? 216 : 224));
                content->SetBackdropBlur(12);
                slider->SetOnValueChanged(
                    [panel = std::weak_ptr<Element>(content), caption = std::weak_ptr(value)](
                        float fraction) {
                        if (const auto surface = panel.lock()) {
                            const auto pixels = static_cast<int>(std::round(fraction * 32));
                            if (surface->GetBackdropBlur() != pixels) {
                                surface->SetBackdropBlur(static_cast<float>(pixels));
                                if (const auto text = caption.lock()) {
                                    text->SetText(Common::Format("{} px", pixels));
                                }
                            }
                        }
                    });
            }
            opened = Popup::Open(anchor, std::move(content), SkSize::Make(278, 108), 4);
            if (opened) {
                Popup::AnimateContent(*body);
            }
        } else if (action == "dialog" && app_ && content) {
            opened = static_cast<bool>(Dialog::Open(
                *app_,
                {.title_       = "Workspace settings",
                 .width_       = 320,
                 .height_      = 116,
                 .owner_       = window_,
                 .render_mode_ = render_mode_},
                std::move(content),
                [this] { Log("dialog-closed"); }));
        }
    }
    Log(std::string(action) + (opened ? "-opened" : " could not open"));
    return opened;
}

/**
 * @brief Append an event while keeping inspector memory and text layout bounded.
 * @param message Event name and optional human-readable value.
 */
void Gallery::Log(std::string message) {
    messages_.push_front(std::move(message));
    if (messages_.size() > 7) {
        messages_.pop_back();
    }
    UpdateLog();
}

/**
 * @brief Display newest events first in a bounded multiline label.
 */
void Gallery::UpdateLog() {
    std::string text;
    for (const auto& message : messages_) {
        if (!text.empty()) {
            text += "\n\n";
        }
        text += message;
    }
    Find<Label>("events")->SetText(text.empty() ? "No events yet." : text);
}

}
