/**
 * @file gallery.cc
 * @brief Runs the native component workbench with theme, sizing and event inspection.
 */

#include "gallery.h"

#include "catalog.h"
#include "chart-specimens.h"
#include "table-specimen.h"
#include "grid-specimen.h"
#include "command-specimen.h"

#include "common/format/format.h"
#include "common/strings/ascii.h"
#include "ui/view/controller/basic/divider.h"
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
struct ModelDemo {
    std::shared_ptr<Bindings> bindings_ = std::make_shared<Bindings>();
    std::shared_ptr<CommandHistory> history_ = std::make_shared<CommandHistory>();
    Observation history_changes_, data_changes_;
    const bool zh_ = LocalizationManager::GetInstance().GetLocale().starts_with("zh");

    ModelDemo() {
        auto data = std::make_shared<DataModel>([zh = zh_](RowId id, std::size_t) {
            static constexpr std::array en{"First light", "Salt marsh", "Cape lookout", "The old pier",
                "West of the bay", "Driftwood", "Tidal pools", "Dusk at the inlet"};
            static constexpr std::array cn{"海岸初光", "盐沼与白鹭", "岬角的灯塔", "旧码头",
                "海湾以西", "潮水留下的浮木", "退潮后的岩池", "入海口的黄昏"};
            auto name = id <= en.size() ? std::string(zh ? cn[id-1] : en[id-1])
                                         : (zh ? "海岸影像 " : "Coastline ") + std::to_string(id);
            return name + "   ·   IMG_" + std::to_string(4200 + id) + ".raw";
        });
        data->ResetRange(1'000'000,1);
        data->Selection().Select(3);
        bindings_->AddModel("photos",data);
        bindings_->AddDragGroup("order",std::make_shared<DragDrop>(history_));
        auto undo = std::make_shared<Command>(zh_ ? "撤销" : "Undo", [h=history_]{ h->Undo(); });
        auto redo = std::make_shared<Command>(zh_ ? "重做" : "Redo", [h=history_]{ h->Redo(); });
        bindings_->AddCommand("undo",undo,Shortcut{'z'});
        bindings_->AddCommand("redo",redo,Shortcut{'z',true});
        auto refresh = [h=history_,undo,redo] {
            undo->SetEnabled(h->CanUndo());
            redo->SetEnabled(h->CanRedo());
        };
        history_changes_ = history_->Observe(refresh);
        refresh();
        for (const bool up : {true,false}) {
            auto move = std::make_shared<Command>(
                up ? (zh_ ? "上移" : "Move up") : (zh_ ? "下移" : "Move down"),
                [data, h=history_, up] {
                    const auto id = data->Selection().Current();
                    const auto row = id ? data->IndexOf(*id) : std::nullopt;
                    if (row && (up ? *row > 0 : *row+1 < data->Count())) {
                        data->Move(*row,1,up ? *row-1 : *row+2,h.get());
                    }
                });
            bindings_->AddCommand(up ? "up" : "down",move);
        }
    }

    void Attach(ElementGroup& group) {
        auto data = bindings_->FindModel("photos");
        auto label = std::dynamic_pointer_cast<Label>(group.FindViewById("position"));
        const auto update = [label,data,up=bindings_->FindCommand("up"),down=bindings_->FindCommand("down"),
                             list=std::weak_ptr(std::dynamic_pointer_cast<ListView>(group.FindViewById("sample"))),
                             zh=zh_] {
            const auto id = data->Selection().Current();
            const auto row = id ? data->IndexOf(*id) : std::nullopt;
            up->SetEnabled(row && *row > 0);
            down->SetEnabled(row && *row+1 < data->Count());
            if (label) label->SetText((zh ? "位置  " : "Position  ") +
                std::to_string(row ? *row+1 : 0) + "  /  1,000,000");
            if (auto view = list.lock(); view && row && view->GetBounds().height() > 0) {
                const auto top = *row * 34.;
                const auto offset = view->GetScrollOffset();
                const auto height = view->GetBounds().height();
                if (top < offset) view->ScrollTo(top);
                else if (top + 34 > offset + height) view->ScrollTo(top + 34 - height);
            }
        };
        data_changes_ = data->Observe([update](const DataModel::Change&){ update(); });
        update();
        if (zh_) {
            group.FindViewById("collection")->SetAttribute("text","海岸线");
            group.FindViewById("hint")->SetAttribute("text","拖动照片调整顺序");
            group.FindViewById("sample")->SetAttribute("accessibility-label","海岸线照片顺序");
        }
    }
};

std::shared_ptr<Bindings> Gallery::GetBindings() const noexcept {
    if (commands_) return commands_->bindings_;
    return demo_ ? demo_->bindings_ : nullptr;
}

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

constexpr std::array kStates{ElementState::NORMAL, ElementState::HOVER,
                             ElementState::PRESSED, ElementState::DISABLED, ElementState::FOCUS};

void PreviewTree(Element& view, std::optional<ElementState> state) {
    if (view.GetId() == "borderless-states") return;
    view.SetStatePreview(state);
    if (auto* group = dynamic_cast<ElementGroup*>(&view)) {
        for (const auto& child : group->GetChildren()) PreviewTree(*child, state);
    }
}

// Use small line glyphs for control families, also when the catalog is filtered.
std::string_view CatalogGlyph(std::string_view name) {
    if (name == "Controls") return "M2 4h5m4 0h3M2 12h2m4 0h6M7 2h4v4H7zM4 10h4v4H4z";
    if (name == "Button") return "M2 4h12v8H2zM6 8h4";
    if (name == "TextField") return "M2 4h12v8H2zM5 6v4";
    if (name == "Console") return "M2 3h12v10H2zM4 6l2 2-2 2m4 0h3";
    if (name.find("Editor") != name.npos || name == "sublime-editor")
        return "M2 14l1-4 8-8 3 3-8 8zM9 4l3 3";
    if (name.find("Text") != name.npos || name == "MarkdownView")
        return "M2 3h12M2 6.5h9M2 10h12M2 13.5h7";
    if (name == "ComboBox") return "M2 3h12v10H2zM6 7l2 2 2-2";
    if (name == "CheckBox") return "M2 2h12v12H2zM5 8l2 2 4-4";
    if (name == "RadioButton") return "M8 2a6 6 0 1 0 .01 0M8 6a2 2 0 1 0 .01 0";
    if (name == "Switch") return "M5 4h6a4 4 0 0 1 0 8H5a4 4 0 0 1 0-8M10 6a2 2 0 1 0 .01 0";
    if (name == "Slider") return "M2 8h5m5 0h2M9.5 5.5a2.5 2.5 0 1 0 .01 0";
    if (name.find("Spin") != name.npos) return "M2 8h5m2 0h5m-2.5-2.5v5";
    if (name.find("Date") != name.npos || name == "CalendarView")
        return "M2 4h12v10H2zM5 2v4m6-4v4M2 8h12";
    if (name.starts_with("Charts")) return "M2 2v12h12M5 11V8m4 3V4m4 7V6";
    if (name.find("List") != name.npos) return "M2 4h1m3 0h8M2 8h1m3 0h8M2 12h1m3 0h8";
    return "M2 3h12v10H2zM2 6h12M6 6v7";
}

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
    theme->SetResource("color/window-sidebar", "@color/sidebar");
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
        !Find<ScrollView>("stage-scroll") || !Find<ComboBox>("preview-mode") || !Find<Button>("apply") || !Find<ComboBox>("theme")) {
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
    const auto backdrop = window_ ? window_->GetBackdrop() : WindowBackdrop::NONE;
    next.SetResource("color/window-shell", backdrop == WindowBackdrop::NONE ? "@color/shell" : "transparent");
    next.SetResource("color/window-sidebar", "@color/sidebar");
    if (backdrop == WindowBackdrop::GLASS && !appearance.increased_contrast_) {
        auto glass = window_->GetGlassOptions();
        glass.tint_ = appearance.dark_ ? 0x80181818u : 0x95F7F8FCu;
        glass.inactive_tint_ = SkColorSetA(*glass.tint_, 185);
        window_->SetGlassOptions(glass);
        next.SetResource("color/window-sidebar", appearance.dark_ ? "#26181818" : "#26DCE1EC");
    }
    if (next == theme_session_->GetTheme()) {
        return true;
    }
    if (!theme_session_->SetTheme(std::move(next))) {
        return false;
    }
    static_cast<void>(navigation_->RefreshItems(0, visible_.size()));
    if (const auto list = std::dynamic_pointer_cast<ListView>(target_); list && !list->GetDataModel()) {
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
            if (demo_) {
                auto& list = static_cast<ListView&>(*target_);
                const auto data = demo_->bindings_->FindModel("photos");
                if (list.GetDataModel() != data || list.GetRealizedCount() > 12 ||
                    !demo_->bindings_->FindCommand("down")->Invoke() || data->IndexOf(3) != 3 ||
                    !demo_->bindings_->FindCommand("undo")->Invoke() || data->IndexOf(3) != 2 ||
                    !demo_->bindings_->FindCommand("redo")->Invoke() || data->IndexOf(3) != 3) {
                    error += "Models lost a binding or failed to restore the photo order.\n";
                }
            }
            for (std::size_t i = 0; i < kStates.size(); ++i) {
                PreviewState(i + 1);
                if (target_->GetState() != kStates[i]) {
                    error += std::string(GetGalleryCatalog()[index].title_) + " state mismatch.\n";
                }
            }
            PreviewState(0);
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
    const auto scale = Find<Slider>("workspace-scale");
    const auto live = Find<Switch>("workspace-live");
    const auto cancel = Find<Button>("workspace-cancel");
    const auto value = Find<Label>("scale-value");
    if (!scale || !live || !cancel || !value || !scale->RequestFocus() ||
        !key(TextCommand::END) || value->GetText() != "150%" ||
        !live->RequestFocus() || !key(TextCommand::ACTIVATE) || scale->IsEnabled() ||
        !cancel->RequestFocus() || !key(TextCommand::ACTIVATE) ||
        !scale->IsEnabled() || value->GetText() != "100%") return false;
    return target_->RequestFocus() && key(TextCommand::ACTIVATE) && !messages_.empty() &&
           messages_.front() == "click" && theme->RequestFocus() && key(TextCommand::DOWN) &&
           theme->IsOpen() && theme->SetOptionsSize(SkSize::Make(252, 90));
}

FilePickerOptions Gallery::PickerSample() const {
    FilePickerOptions options;
    options.dark_ = appearance_override_;
    const auto chinese = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    options.filters_ = {
        {chinese ? "所有文件" : "All files", {}},
        {chinese ? "图像" : "Images", {"png", "jpg", "gif"}}};
    options.directory_ = directory_.parent_path() / "chat" / "assets";
    options.filename_ = "coast.jpg";
    options.places_ = std::make_shared<FilePickerPlaces>();
    options.places_->bookmarks_.push_back(options.directory_.parent_path());
    options.places_->recent_.push_back(directory_);
    return options;
}

/**
 * @brief Open the control's real popup and reveal two distinct dropdown states.
 * @param host Window or in-memory host currently displaying the specimen.
 * @return True when the specimen has an open popup.
 */
bool Gallery::OpenCurrentPopup(ElementHost& host) {
    if (GetGalleryCatalog()[selected_].title_ == "Tooltip") {
        host.SetTooltipDelay(std::chrono::milliseconds::zero());
        return target_->RequestFocus();
    }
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
                "{:.0f} × {:.0f} pt  ·  {:g}×", size.width(), size.height(), scale));
    }
}

/**
 * @brief Show the backend that actually rendered a native frame.
 * @param mode Render backend reported by the platform.
 */
void Gallery::RecordBackend(RenderMode mode) {
    render_mode_ = mode;
    if (window_ && window_->GetBackdropState().requested_ == WindowBackdrop::GLASS) {
        const auto provider = window_->GetBackdropState().provider_;
        const char* material = "Glass unavailable";
        switch (provider) {
            case WindowBackdropProvider::DWM: material = "Acrylic"; break;
            case WindowBackdropProvider::WIN32_ACCENT: material = "Win32 blur"; break;
            case WindowBackdropProvider::APPKIT_LIQUID_GLASS: material = "Liquid Glass"; break;
            case WindowBackdropProvider::APPKIT: material = "AppKit blur"; break;
            case WindowBackdropProvider::WAYLAND_EXT: material = "Wayland blur"; break;
            case WindowBackdropProvider::X11_KDE:
            case WindowBackdropProvider::WAYLAND_KDE: material = "KDE blur"; break;
            default: break;
        }
        if (window_->GetBackdropState().suppressed_) material = "Opaque";
        renderer_->SetText(Common::Format("{} · {}", mode == RenderMode::GPU ? "GPU" : "CPU", material));
        return;
    }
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
    navigation_->SetAttribute("accessibility-label", "Components");
    const auto select = [this](std::size_t index) {
        std::string error;
        if (!Select(index, true, error)) Log(std::move(error));
    };
    navigation_->SetAccessibleRows(
        [this](std::size_t row) { return std::string(GetGalleryCatalog()[visible_[row]].title_); },
        [this, select](std::size_t row) { select(visible_[row]); });
    static_cast<void>(navigation_->SetItems(
        visible_.size(),
        [] {
            auto row = std::make_shared<Button>();
            row->SetAttribute("text-align", "left");
            row->SetFontSize(13);
            row->SetAttribute("transition", "desktop");
            row->SetAttribute("pressed-opacity", "0.85");
            row->SetAttribute("icon-size", "16");
            row->SetAttribute("icon-gap", "9");
            row->SetAttribute("min-height", "30");
            row->SetAttribute("padding-horizontal", "10");
            row->SetAttribute("padding-vertical", "3");
            row->SetCornerRadius(7);
            row->SetAttribute("cursor", "pointer");
            return row;
        },
        [this, select](Element& view, std::size_t rowIndex) {
            auto&      row   = static_cast<Button&>(view);
            const auto index = visible_[rowIndex];
            row.SetText(GetGalleryCatalog()[index].title_);
            row.SetVisualState(ElementState::SELECTED, index == selected_);
            const auto tint = Color(index == selected_ ? "@color/action-text" : "@color/muted");
            static_cast<void>(row.SetSvgIcon(Common::Format(
                R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><path d="{}" fill="none" stroke="#{:06X}" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"/></svg>)",
                CatalogGlyph(GetGalleryCatalog()[index].title_), tint & 0xFFFFFF)));
            row.SetAttribute(
                "button-color",
                index == selected_ ? theme_session_->GetTheme().Resolve("@color/action").value_or("transparent")
                                   : "transparent");
            row.SetAttribute(
                "hover-background",
                theme_session_->GetTheme().Resolve(index == selected_ ? "@color/action" : "@color/hover")
                    .value_or("transparent"));
            row.SetAttribute("font-weight", index == selected_ ? "620" : "400");
            row.SetAttribute(
                "focus-ring-color",
                theme_session_->GetTheme().Resolve(index == selected_ ? "@color/action-focus-edge"
                                                                     : "@color/focus-edge")
                    .value_or("transparent"));
            row.SetAttribute("focus-ring-width", "1");
            row.SetTextColor(Color(index == selected_ ? "@color/action-text" : "@color/ink"));
            row.SetOnClick([select, index] { select(index); });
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
    auto options = MakeOptions();
    auto demo = definition.title_ == "Models" ? std::make_shared<ModelDemo>() : nullptr;
    if (demo) options.bindings_ = demo->bindings_;
    auto commands = definition.title_ == "ToolBar" || definition.title_ == "MenuBar"
        ? std::make_shared<CommandDemo>() : nullptr;
    if (commands) options.bindings_ = commands->bindings_;
    if (definition.title_ == "GridView") options.bindings_ = MakeGridBindings();
    if (definition.title_ == "TreeTableView") options.bindings_ = MakeTreeTableBindings();
    if (definition.title_ == "TableView") options.bindings_ = MakeTableBindings();
    auto next = BuildLayoutXml(definition.xml_, options, error);
    auto        target     = next && next->GetId() == "sample" ? next : nullptr;
    if (!target) {
        if (const auto group = std::dynamic_pointer_cast<ElementGroup>(next)) {
            target = group->FindViewById("sample");
        }
    }
    if (!target || !ConfigureSample(*next, *target, definition.title_)) {
        error = std::string(definition.title_) + " · " +
                (error.empty() ? "Missing or invalid sample view" : error);
        return false;
    }
    if (definition.title_ == "ColorPickerWindow") {
        auto& panel = static_cast<ElementGroup&>(*next);
        const auto hex = ColorPickerWindow::FormatHex(fill_color_);
        panel.FindViewById("color-well")->SetBackground(fill_color_);
        panel.FindViewById("color-value")->SetAttribute("text", hex);
    }
    if (demo) demo->Attach(static_cast<ElementGroup&>(*next));
    if (commands) commands->Attach(static_cast<ElementGroup&>(*next));
    if (definition.title_ == "GridView") AttachGridDemo(static_cast<ElementGroup&>(*next));
    if (definition.title_ == "TreeTableView") AttachTreeTableDemo(static_cast<ElementGroup&>(*next), options.bindings_->FindModel("project-index"));
    if (definition.title_ == "TableView") AttachTableDemo(static_cast<ElementGroup&>(*next), options.bindings_->FindModel("all-photos"));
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
    demo_ = std::move(demo);
    commands_ = std::move(commands);
    if (const auto host = root_->GetElementHost()) host->SetBindings(GetBindings());
    target_   = std::move(target);
    selected_ = index;
    if (definition.title_ == "Controls") UpdateWorkspace("mount");
    PreviewState(Find<ComboBox>("preview-mode")->GetSelectedIndex().value_or(0));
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

void Gallery::PreviewState(std::size_t index) {
    if (!preview_ || index > kStates.size()) return;
    const auto state = index ? std::optional{kStates[index - 1]} : std::nullopt;
    stage_->SetEnabled(state != ElementState::DISABLED);
    stage_->SetStatePreview(state);
    const auto title = GetGalleryCatalog()[selected_].title_;
    if (title == "Control states") {
        preview_->SetStatePreview(state);
        return;
    }
    // A composite has a single keyboard or pointer target. Keep surrounding
    // chrome, unrelated commands and recycled neighbours in their resting state.
    if (auto* list = dynamic_cast<ListView*>(target_.get())) {
        list->SetStatePreview(state);
        for (const auto& child : list->GetChildren()) child->SetStatePreview({});
        if (state == ElementState::HOVER || state == ElementState::PRESSED ||
            (state == ElementState::FOCUS && !list->GetDataModel())) {
            if (const auto row = list->GetRealizedRow(1)) row->SetStatePreview(state);
        }
        return;
    }
    if (auto* bar = dynamic_cast<CommandBar*>(target_.get())) {
        bar->SetStatePreview(state);
        if (const auto item = bar->FindItem(title == "MenuBar" ? "art" : "add")) {
            item->SetStatePreview(state);
        }
        return;
    }
    auto* strip = dynamic_cast<ElementGroup*>(target_.get());
    if (strip && (title == "SegmentedControl" || title == "TabView" ||
                  title == "Breadcrumb" || title == "RadioButton")) {
        target_->SetStatePreview(state);
        if (title == "TabView") {
            strip = dynamic_cast<ElementGroup*>(strip->GetChildren().front().get());
            if (!strip) return;
        }
        const bool focus = state == ElementState::FOCUS;
        bool found = false;
        for (const auto& item : strip->GetChildren()) {
            const bool selected = item->GetStates().Has(ElementState::SELECTED) ||
                                  item->GetStates().Has(ElementState::CHECKED);
            const bool active = !found && dynamic_cast<Button*>(item.get()) && item->IsEnabled() &&
                                (title == "Breadcrumb" || selected == focus);
            item->SetStatePreview(active ? state : std::nullopt);
            found |= active;
        }
        return;
    }
    if (title == "SplitView" || title == "TreeView" ||
        title == "TableView" || title == "TreeTableView") {
        target_->SetStatePreview(state);
        return;
    }
    PreviewTree(*preview_, state);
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
 * @param root Complete specimen before mounting.
 * @param target The sample's primary resizable element.
 * @param specimen Catalog entry whose data is being built.
 * @return True when the sample model was installed.
 */
bool Gallery::ConfigureSample(Element& root, Element& target, std::string_view specimen) {
    if (LocalizationManager::GetInstance().GetLocale().starts_with("zh")) {
        if (specimen == "SegmentedControl") return target.SetAttribute("items", "概览|动态|文件");
        if (specimen == "Breadcrumb") return target.SetAttribute("items", "工作区|设计资源|2026|桌面端|海岸线");
        if (specimen == "ColorPickerWindow") {
            auto& panel = static_cast<ElementGroup&>(root);
            panel.FindViewById("color-title")->SetAttribute("text", "填充颜色");
            panel.FindViewById("edit-color")->SetAttribute("text", "编辑颜色");
            target.SetAttribute("text", "新建颜色");
        }
        if (specimen == "Notification") return target.SetAttribute("text", "发送系统通知");
        if (specimen == "Tooltip") {
            target.SetTooltip("导出所选图片");
            return target.SetAttribute("text", "导出");
        }
        if (specimen == "Toast") {
            auto& column = static_cast<ElementGroup&>(root);
            const auto backup = column.FindViewById("backup");
            const auto invite = column.FindViewById("invite");
            return target.SetAttribute("title", "导出完成") &&
                   target.SetAttribute("message", "已将 12 张图片保存到「海岸线」") &&
                   target.SetAttribute("meta", "刚刚") &&
                   backup->SetAttribute("title", "正在备份工作区") &&
                   backup->SetAttribute("message", "设计资源 · 136 MB / 200 MB") &&
                   invite->SetAttribute("title", "收到协作邀请") &&
                   invite->SetAttribute("message", "林知夏邀请你加入「产品设计」项目。") &&
                   invite->SetAttribute("meta", "2 分钟前") && invite->SetAttribute("action", "接受邀请") &&
                   invite->SetAttribute("secondary", "忽略") &&
                   column.FindViewById("show-toast")->SetAttribute("text", "导出");
        }
    }
    if (specimen == "ComboBox" && LocalizationManager::GetInstance().GetLocale().starts_with("zh")) {
        return static_cast<ComboBox&>(target).SetItems({"自动（推荐）", "CPU", "GPU"});
    }
    if (specimen == "Button") {
        auto* container = dynamic_cast<ElementGroup*>(&root);
        if (!container) return false;
        auto row = std::dynamic_pointer_cast<ElementGroup>(container->FindViewById("borderless-states"));
        if (!row) return false;
        constexpr std::array titles{"Default", "Hover", "Pressed", "Disabled"};
        for (std::size_t i = 0; i < titles.size(); ++i) {
            std::string error;
            auto column = BuildLayoutXml(R"xml(
              <Flex gap="6" align-items="center" flex-grow="1" flex-basis="0" min-width="0">
                <Label id="caption" style="Caption" />
                <Button borderless="true" icon="share" text="Share" font-size="13"
                        height="30" icon-gap="6" padding-horizontal="10" />
                <Button borderless="true" icon="more" accessibility-label="More" icon-size="16"
                        width="30" height="30" padding="5" />
                <Button borderless="true" text="Edit" height="30" text-color="@color/accent"
                        padding-horizontal="10" font-size="13" font-weight="500" />
              </Flex>)xml", MakeOptions(), error);
            auto group = std::dynamic_pointer_cast<ElementGroup>(column);
            if (!group || !row->AddChild(group)) return false;
            auto caption = std::dynamic_pointer_cast<Label>(group->FindViewById("caption"));
            if (!caption) return false;
            caption->SetText(titles[i]);
            for (const auto& control : group->GetChildren()) {
                if (control == caption) continue;
                control->SetEnabled(i != 3);
                control->SetStatePreview(kStates[i]);
            }
        }
        return true;
    }
    if (specimen == "Control states") {
        auto& row = static_cast<ElementGroup&>(target);
        constexpr std::array titles{"Normal", "Hover", "Pressed", "Disabled", "Focus"};
        for (std::size_t i = 0; i < titles.size(); ++i) {
            std::string error;
            auto column = BuildLayoutXml(R"xml(
              <Flex gap="11" padding-horizontal="2" flex-grow="1" flex-basis="0" min-width="0">
                <Label id="state-name" style="Heading" />
                <Divider />
                <Button style="DesktopPrimary" text="Save" icon="check" height="30" />
                <Button text="Search" height="30" svg-icon-src="search.svg" icon-color="@color/ink" />
                <Flex flex-direction="row" gap="8" justify-content="center" padding-vertical="3">
                  <Button text="Find" height="30" svg-icon-src="search.svg" icon-color="@color/ink"
                          icon-position="trailing" />
                  <Button width="30" height="30" padding-horizontal="4" accessibility-label="Search"
                          svg-icon-src="search.svg" icon-color="@color/ink" />
                </Flex>
                <TextField text="Field notes" accessibility-label="Workspace name" height="30" />
                <ComboBox items="Automatic|CPU|GPU" accessibility-label="Renderer" selected-index="0" height="30" />
                <Flex flex-direction="row" gap="5" align-items="center">
                  <Switch checked="true" accessibility-label="Live preview" width="56" height="24" />
                  <Switch checked="false" accessibility-label="Auto save" width="40" height="24" />
                </Flex>
                <Flex flex-direction="row" gap="3" align-items="center">
                  <CheckBox text="Pin" checked="true" width="49" />
                  <CheckBox text="Log" width="52" />
                </Flex>
                <Flex flex-direction="row" gap="5" align-items="center">
                  <RadioButton text="Auto" checked="true" width="54" />
                  <RadioButton text="Off" width="48" />
                </Flex>
                <Slider accessibility-label="Adjustment" value="0.61" height="24" />
                <ProgressBar accessibility-label="Progress" value="0.61" height="12" />
              </Flex>)xml", MakeOptions(), error);
            auto group = std::dynamic_pointer_cast<ElementGroup>(column);
            if (!group || !row.AddChild(group)) return false;
            auto label = std::dynamic_pointer_cast<Label>(group->FindViewById("state-name"));
            if (!label) return false;
            label->SetText(titles[i]);
            for (const auto& control : group->GetChildren()) {
                if (control == label || dynamic_cast<Divider*>(control.get())) continue;
                control->SetEnabled(i != 3);
                PreviewTree(*control, kStates[i]);
            }
        }
        return true;
    }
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
        if (specimen == "Models" || specimen == "GridView") return list->GetDataModel() && list->GetDataModel()->Count() == 1'000'000;
        std::vector<float> heights(kStressRows);
        for (std::size_t index = 0; index < heights.size(); ++index) {
            heights[index] = index % 7 == 0 ? 40.f : 24.f;
        }
        const auto recordName = [](std::size_t index) { return Common::Format("Record {:05}", index + 1); };
        const auto activate = [this](std::size_t index) { Log(Common::Format("row-click · {}", index + 1)); };
        list->SetAccessibleRows(recordName, activate);
        return list->SetSizedItems(
            heights,
            [] {
                auto row = std::make_shared<Button>();
                row->SetAttribute("text-align", "left");
                row->SetAttribute("min-height", "0");
                row->SetAttribute("focus-ring-width", "1");
                row->SetFontSize(12);
                return row;
            },
            [this, recordName, activate](Element& view, std::size_t index) {
                auto& row = static_cast<Button&>(view);
                row.SetStatePreview({});
                row.SetAttribute("focus-ring-color", theme_session_->GetTheme().Resolve("@color/focus")
                                                        .value_or("#2865E6"));
                row.SetStateStyle(ElementState::HOVER, {.background_ = Color("@color/highlight")});
                row.SetStateStyle(ElementState::PRESSED, {.background_ = Color("@color/pressed")});
                row.SetText(recordName(index));
                row.SetTextColor(Color("@color/ink"));
                row.SetAttribute(
                    "button-color",
                    theme_session_->GetTheme().Resolve(index % 2 ? "@color/panel" : "@color/hover")
                        .value_or("transparent"));
                row.SetOnClick([activate, index] { activate(index); });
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

void Gallery::UpdateWorkspace(std::string_view action) {
    if (restoring_) return;
    const auto name = Find<TextField>("workspace-name");
    const auto renderer = Find<ComboBox>("workspace-renderer");
    const auto scale = Find<Slider>("workspace-scale");
    const auto live = Find<Switch>("workspace-live");
    const auto include = Find<CheckBox>("workspace-export");
    if (!name || !renderer || !scale || !live || !include) return;
    if (action == "mount" || action == "workspace-cancel") {
        restoring_ = true;
        static_cast<void>(name->SetText(saved_.name));
        static_cast<void>(renderer->SetSelectedIndex(saved_.renderer));
        scale->SetValue(saved_.scale);
        live->SetChecked(saved_.live);
        include->SetChecked(saved_.include);
        restoring_ = false;
    }
    const Workspace draft{name->GetText(), renderer->GetSelectedIndex().value_or(0),
                          scale->GetValue(), live->IsChecked(), include->IsChecked()};
    const bool invalid = XOS::Common::TrimAsciiWhitespace(draft.name).empty();
    if (!invalid && action == "workspace-save") saved_ = draft;
    const auto status = Find<Label>("workspace-status");
    status->SetText(invalid ? "Enter a workspace name" : draft != saved_ ? "Unsaved changes" :
                    action == "workspace-save" ? "Saved for this session" :
                    action == "workspace-cancel" ? "Changes discarded" : "Rendering and live preview");
    target_->SetEnabled(!invalid);
    scale->SetEnabled(draft.live);
    const auto percent = 50 + static_cast<int>(std::lround(draft.scale * 100));
    Find<Label>("scale-value")->SetText(std::to_string(percent) + "%");
    const auto preview = Find<Label>("workspace-preview");
    preview->SetText(!draft.live ? "Preview paused" : invalid ? "Untitled" : draft.name);
    static_cast<void>(preview->SetFontSize(draft.live ? percent * .16f : 13.f));
    const char* mode = draft.renderer == 1 ? "CPU" : draft.renderer == 2 ? "GPU" : "Automatic";
    Find<Label>("workspace-detail")->SetText(std::string(mode) + (draft.include ? " / Export" : ""));
}

/**
 * @brief Run native or sample actions or log an ordinary semantic event.
 * @param action XML callback identity.
 * @param event Borrowed semantic event.
 */
void Gallery::Handle(std::string_view action, ViewEvent& event) {
    if (action.starts_with("workspace-")) {
        if (restoring_) return;
        UpdateWorkspace(action);
        Log(DescribeEvent(event, false));
    } else if (action == "toast" || action == "notify") {
        const bool zh = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
        auto& owner = event.GetTarget();
        if (const auto host = owner.GetElementHost()) host->SetThemeSession(theme_session_);
        ToastOptions card{.title_ = zh ? "导出完成" : "Export complete",
                          .message_ = zh ? "已将 12 张图片保存到「海岸线」" : "12 images saved to Coastline",
                          .kind_ = ToastOptions::Kind::SUCCESS};
        if (action == "notify") {
            Notification::Show(owner, std::move(card));
        } else {
            card.meta_ = zh ? "刚刚" : "Just now";
            Toast::Show(owner, std::move(card));
        }
        Log(DescribeEvent(event, false));
    } else if (action == "preview-state") {
        PreviewState(static_cast<ComboBox&>(event.GetTarget()).GetSelectedIndex().value_or(0));
    } else if (action == "filter") {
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
    const bool zh = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    constexpr std::string_view kContent = R"xml(
      <Flex background="@color/panel" window-drag="true">
        <Flex flex-grow="1" padding-horizontal="18" gap="9" justify-content="center">
          <Label id="heading" font-size="15" font-weight="600" />
          <TextField id="name" height="32" font-size="13" padding-horizontal="10"
                     window-drag="false"/>
        </Flex>
        <Divider />
        <Flex flex-direction="row" gap="8" padding-horizontal="16" padding-vertical="12"
              background="@color/shell" justify-content="end">
          <Button id="cancel" icon="close" icon-gap="5" width="84" height="32" font-size="13"
                  window-drag="false" window-action="close"/>
          <Button id="save" icon="check" icon-gap="5" style="DesktopPrimary" width="90"
                  height="32" font-size="13" font-weight="600" window-drag="false"/>
        </Flex>
      </Flex>)xml";
    constexpr std::string_view kImageDetails = R"xml(
      <Flex background="@color/panel" padding="14" corner-radii="6 12 12 12"
            clip-to-outline="true" border-width="hairline" border-color="@color/field-line">
        <Flex id="overlay-content" gap="9">
          <Label id="caption-title" style="Heading" text="Image caption" />
          <TextField id="caption" height="30" placeholder="Enter a caption" accessibility-label="Image caption" />
          <Flex flex-direction="row" gap="8" align-items="center" height="24">
            <Label id="blur-title" text="Background blur" />
            <Slider id="blur" flex-basis="0" flex-grow="1" flex-shrink="1" min-width="0" height="24"
                    accessibility-label="Background blur" value="0.375" />
            <Label id="blur-value" width="44" flex-shrink="0" text-align="right" text="12 px" />
          </Flex>
        </Flex>
      </Flex>)xml";
    bool                       opened   = false;
    if (action == "color-picker" && app_) {
        WindowOptions options;
        options.owner_ = window_;
        options.render_mode_ = render_mode_;
        options.frame_dark_ = appearance_override_;
        const auto done = [this](std::optional<SkColor> value) {
            if (!value) {
                Log("Color picker dismissed");
                return;
            }
            fill_color_ = *value;
            const auto hex = ColorPickerWindow::FormatHex(*value);
            if (auto well = root_->FindViewById("color-well")) well->SetBackground(*value);
            if (auto label = root_->FindViewById("color-value")) label->SetAttribute("text", hex);
            Log(hex);
        };
        opened = static_cast<bool>(anchor.GetId() == "edit-color"
            ? ColorPickerWindow::Open(*app_, options, fill_color_, done)
            : ColorPickerWindow::Open(*app_, options, done));
    } else if (action == "file-picker" && app_) {
        auto options = PickerSample();
        options.window_.owner_ = window_;
        options.window_.render_mode_ = render_mode_;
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
            .row_height_    = 28,
            .background_    = Color("@color/popup"),
            .border_        = Color("@color/field-line"),
            .hover_         = Color("@color/menu-hover"),
            .text_          = Color("@color/ink"),
            .disabled_text_ = Color("@color/disabled-ink"),
            .accent_        = Color("@color/mark"),
            .gap_           = 3,
            .font_size_     = 13,
        };
        opened = MenuWindow::Open(
            anchor,
            {
                {.text_      = zh ? "打开" : "Open",
                 .svg_icon_  = std::string(kOpenIcon),
                 .on_select_ = [this] { Log("Open selected"); }},
                {.text_ = zh ? "选项" : "Options",
                 .children_ =
                     {{.text_      = zh ? "新建窗口" : "New window",
                       .on_select_ = [this] { Log("New window selected"); }}}},
                {},
                {.text_      = zh ? "显示预览" : "Show previews",
                 .on_select_ = [this] { Log("Preview setting selected"); },
                 .checked_   = true},
                {.text_ = zh ? "导出" : "Export", .enabled_ = false},
        },
            {},
            style);
    } else if (action == "message" && app_) {
        MessageBoxOptions options;
        options.window_.owner_       = window_;
        options.window_.render_mode_ = render_mode_;
        options.window_.title_       = zh ? "应用更改？" : "Apply changes?";
        options.window_.frame_dark_  = appearance_override_;
        options.message_ = zh ? "当前工作区的所有窗口都会使用新的设置。"
                              : "All windows in this workspace will use the new settings.";
        options.buttons_             = {zh ? "取消" : "Cancel", zh ? "应用" : "Apply"};
        options.cancel_button_       = 0;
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
            if (zh) {
                content->FindViewById("caption-title")->SetAttribute("text", "图片说明");
                content->FindViewById("caption")->SetAttribute("placeholder", "输入图片说明");
                content->FindViewById("caption")->SetAttribute("accessibility-label", "图片说明");
                content->FindViewById("blur-title")->SetAttribute("text", "背景模糊");
                slider->SetAttribute("accessibility-label", "背景模糊");
            }
            if (system_appearance_.increased_contrast_ || system_appearance_.reduced_transparency_) {
                slider->SetEnabled(false);
                value->SetText(zh ? "关闭" : "Off");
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
            opened = Popup::Open(anchor, std::move(content), SkSize::Make(292, 124), 5);
            if (opened) {
                Popup::AnimateContent(*body);
            }
        } else if (action == "dialog" && app_ && content) {
            const auto name = std::static_pointer_cast<TextField>(content->FindViewById("name"));
            const auto save = std::static_pointer_cast<Button>(content->FindViewById("save"));
            const auto prompt = zh ? "工作区名称" : "Workspace name";
            content->FindViewById("heading")->SetAttribute("text", prompt);
            content->FindViewById("cancel")->SetAttribute("text", zh ? "取消" : "Cancel");
            save->SetText(zh ? "保存" : "Save");
            name->SetAttribute("accessibility-label", prompt);
            static_cast<void>(name->SetText(saved_.name));
            name->SetOnTextChanged([button = std::weak_ptr(save)](TextField& field) {
                if (const auto target = button.lock()) {
                    target->SetEnabled(!Common::TrimAsciiWhitespace(field.GetText()).empty());
                }
            });
            auto dialog = Dialog::Open(
                *app_,
                {.title_       = zh ? "重命名工作区" : "Rename workspace",
                 .width_       = 348,
                 .height_      = 154,
                 .resizable_   = false,
                 .owner_       = window_,
                 .render_mode_ = render_mode_,
                 .frame_dark_  = appearance_override_},
                content, [this] { Log("dialog-closed"); });
            if (dialog) {
                const auto finish = [this, weak = std::weak_ptr(dialog), input = std::weak_ptr(name)](bool apply) {
                    auto window = weak.lock();
                    if (!window || window->IsClosed()) return;
                    if (apply) {
                        const auto field = input.lock();
                        if (!field) return;
                        const auto text = field->GetText();
                        const auto trimmed = Common::TrimAsciiWhitespace(text);
                        if (trimmed.empty()) return;
                        saved_.name = trimmed;
                    }
                    window->Close();
                };
                save->SetOnClick([finish] { finish(true); });
                content->AddEventListener("key-command", EventPhase::CAPTURE, [finish](ViewEvent& event) {
                    const auto* key = std::get_if<TextCommand>(&event.GetValue());
                    const auto* field = dynamic_cast<TextField*>(&event.GetTarget());
                    if (!key || (field && field->HasMarkedText())) return;
                    if (*key == TextCommand::ESCAPE || (*key == TextCommand::ENTER && field)) {
                        event.PreventDefault();
                        finish(*key == TextCommand::ENTER);
                    }
                });
                static_cast<void>(name->RequestFocus());
                name->SetSelection(0, saved_.name.size());
                opened = true;
            }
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
