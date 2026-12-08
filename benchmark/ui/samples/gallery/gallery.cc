/**
 * @file gallery.cc
 * @brief Runs the native component workbench with theme, sizing and event inspection.
 */

#include "gallery.h"

#include "catalog.h"

#include "common/format/format.h"
#include "common/strings/ascii.h"
#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <array>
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
    light_ = std::move(*theme);
    dark_  = light_;
    dark_.SetResource("color/panel", "#19273B");
    dark_.SetResource("color/stage", "#101A2B");
    dark_.SetResource("color/ink", "#EDF4FF");
    dark_.SetResource("color/muted", "#A7BBD7");
    dark_.SetResource("color/line", "#435773");
    dark_.SetResource("color/accent", "#80B4FF");
    dark_.SetResource("color/action", "#315DA9");
    dark_.SetResource("color/highlight", "#304865");
    dark_.SetResource("color/focus", "#A6C9FF");

    const LayoutOptions options{
        .theme_    = &light_,
        .on_event_ = [this](std::string_view action, ViewEvent& event) { Handle(action, event); },
    };
    root_ = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayoutFile(directory / "layout.xml", options, error));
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
    return Select(0, true, error);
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
 * @brief Build, resize and lay out every sample with both palettes.
 * @param error Receives the failed specimen and reason.
 * @return True when all specimens are usable under the shared layout contract.
 */
bool Gallery::Check(std::string& error) {
    error.clear();
    for (bool dark : {false, true}) {
        dark_preview_ = dark;
        for (std::size_t index = 0; index < GetGalleryCatalog().size(); ++index) {
            std::string failure;
            if (!Select(index, true, failure)) {
                error += failure + '\n';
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
    dark_preview_ = false;
    if (!Select(0, true, error)) {
        return false;
    }
    root_->Layout(SkSize::Make(900, 540));
    const auto width  = Find<TextField>("width")->GetBounds().width();
    const auto height = Find<TextField>("height")->GetBounds().width();
    if (width < 76 || height < 76 || width + height > 210) {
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
    return theme->IsOpen() && key(TextCommand::DOWN) && key(TextCommand::ENTER) &&
           !theme->IsOpen() && dark_preview_ && Find<TextField>("width")->SetText(width) &&
           Find<TextField>("height")->SetText(height) && activate(*Find<Button>("apply")) &&
           requested_size_ && requested_size_->first == width && requested_size_->second == height;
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
        geometry_->SetText(Common::Format(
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
            row->SetAttribute("font-size", "13");
            row->SetAttribute("cursor", "pointer");
            return row;
        },
        [this](Element& view, std::size_t rowIndex) {
            auto&      row   = static_cast<Button&>(view);
            const auto index = visible_[rowIndex];
            row.SetText(GetGalleryCatalog()[index].title_);
            row.SetAttribute("button-color", index == selected_ ? "#DAE7FC" : "#FFFFFF");
            row.SetTextColor(index == selected_ ? 0xff173d80 : 0xff172236);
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
    if (!target || !ConfigureSample(*target)) {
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
        status->SetTextColor(0xff172236);
        status->SetText("Use pixels, %, or auto.");
    }
    Find<ScrollView>("stage-scroll")->ScrollTo(0);
    stage_->SetBackground(dark_preview_ ? 0xff101a2b : 0xffecf2fa);
    Find<ScrollView>("stage-scroll")->SetBackground(dark_preview_ ? 0xff101a2b : 0xffecf2fa);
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
        .theme_     = dark_preview_ ? &dark_ : &light_,
        .directory_ = directory_,
        .on_event_  = [this](std::string_view action, ViewEvent& event) { Handle(action, event); },
    };
}

/**
 * @brief Populate fixtures that need application data or custom Skia drawing.
 * @param target The sample's primary resizable element.
 * @return True when the sample model was installed.
 */
bool Gallery::ConfigureSample(Element& target) {
    if (auto* canvas = dynamic_cast<CanvasView*>(&target)) {
        canvas->SetDrawHandler(DrawCanvas);
    } else if (auto* list = dynamic_cast<ListView*>(&target)) {
        const bool         dark = dark_preview_;
        std::vector<float> heights(kStressRows);
        for (std::size_t index = 0; index < heights.size(); ++index) {
            heights[index] = index % 7 == 0 ? 46.f : 28.f;
        }
        return list->SetSizedItems(
            heights,
            [] { return std::make_shared<Button>(); },
            [this, dark](Element& view, std::size_t index) {
                auto& row = static_cast<Button&>(view);
                row.SetAttribute("text-align", "left");
                row.SetAttribute("min-height", "0");
                row.SetText(Common::Format("Record {:05}", index + 1));
                row.SetTextColor(dark ? 0xffedf4ff : 0xff172236);
                row.SetAttribute(
                    "button-color",
                    dark ? (index % 2 ? "#19273B" : "#243551")
                         : (index % 2 ? "#FFFFFF" : "#EDF3FB"));
                row.SetOnClick(
                    [this, index] { Log(Common::Format("row-click · {}", index + 1)); });
            });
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
        status->SetTextColor(0xffa92323);
        status->SetText("Enter both dimensions. Use pixels, %, or auto.");
        return;
    }
    requested_size_.emplace(width, height);
    status->SetTextColor(0xff365f50);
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
    } else if (action == "theme" || action == "reset") {
        const bool before = dark_preview_;
        if (action == "theme") {
            dark_preview_ = Find<ComboBox>("theme")->GetSelectedIndex() == 1;
        }
        std::string error;
        if (!Select(selected_, action == "reset", error)) {
            dark_preview_ = before;
            Log(std::move(error));
        }
    } else if (action == "resize") {
        ApplySize();
    } else if (action == "clear-events") {
        messages_.clear();
        UpdateLog();
    } else if (action == "popup" || action == "dialog" || action == "message") {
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
    } else {
        Log(DescribeEvent(event, action == "redact"));
    }
}

/**
 * @brief Open the overlay fixture with the live host and log its result.
 * @param action Popup, dialog or message-box fixture.
 * @param anchor Trigger within the preview tree.
 */
void Gallery::OpenOverlay(std::string_view action, Element& anchor) {
    constexpr std::string_view kContent = R"xml(
      <Flex style="Inset" padding="18" gap="10">
        <Label style="Heading" text="Overlay content" />
        <Label style="Body" wrap="true" text="This content was built from XML." />
        <TextField style="Input" height="34" placeholder="Try keyboard focus" />
      </Flex>)xml";
    bool                       opened   = false;
    if (action == "message" && app_) {
        MessageBoxOptions options;
        options.window_.owner_       = window_;
        options.window_.render_mode_ = render_mode_;
        options.window_.title_       = "Confirm action";
        options.message_             = "Apply the sample changes to this workbench session?";
        options.buttons_             = {"Cancel", "Apply"};
        options.cancel_button_       = 0;
        options.theme_               = dark_preview_ ? &dark_ : &light_;
        opened = static_cast<bool>(MessageBox::Show(*app_, options, [this](auto result) {
            Log(result ? Common::Format("message-result · {}", *result) : "message-dismissed");
        }));
    } else {
        std::string error;
        auto        content = BuildLayoutXml(kContent, MakeOptions(), error);
        if (action == "popup") {
            opened = Popup::Open(anchor, std::move(content), SkSize::Make(288, 142));
        } else if (app_ && content) {
            opened = static_cast<bool>(Dialog::Open(
                *app_,
                {.title_       = "Custom dialog",
                 .width_       = 388,
                 .height_      = 177,
                 .owner_       = window_,
                 .render_mode_ = render_mode_},
                std::move(content),
                [this] { Log("dialog-closed"); }));
        }
    }
    Log(std::string(action) + (opened ? "-opened" : " could not open"));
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
    Find<Label>("events")->SetText(
        text.empty() ? "Interact with the preview to see events here." : text);
}

}
