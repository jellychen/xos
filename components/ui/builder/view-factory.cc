/**
 * @file view-factory.cc
 * @brief Provides standard component factories for XML and application code.
 */

#include "view-factory.h"

#include "../view/views.h"
#include "../view/controller/ext/rich-strings.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Validate a list of unique post-construction attribute names.
 * @param names Attributes in declaration order.
 * @return True if each name is distinct and leaves the builder's ID handling intact.
 */
bool HasValidPhases(const std::vector<std::string>& names) {
    for (auto it = names.begin(); it != names.end(); ++it) {
        if (it->empty() || *it == "id" || std::find(names.begin(), it, *it) != it) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Install the built-in tag vocabulary.
 */
ViewFactory::ViewFactory() {
#if !defined(XOS_UI_DISABLE_VIEW_ACTIVITY_INDICATOR)
    Register<ActivityIndicator>(
        "ActivityIndicator", {.after_configuration_ = {"on-running-changed"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SEGMENTED_CONTROL)
    Register<SegmentedControl>(
        "SegmentedControl",
        {.after_children_      = {"selected-index"},
         .after_configuration_ = {"on-selection-changed"},
         .accepts_children_    = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BREADCRUMB)
    Register<Breadcrumb>(
        "Breadcrumb", {.after_configuration_ = {"on-navigate"}, .accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TOAST)
    Register<Toast>(
        "Toast",
        {
            .after_configuration_ = {"on-action", "on-dismissed"},
              .accepts_children_ = false
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BUTTON)
    Register<Button>("Button");
    Register<Button>("ImageButton");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CALENDAR)
    Register<CalendarView>(
        "CalendarView",
        {
            .after_children_      = {"minimum-date", "maximum-date", "disabled-dates", "date"},
            .after_configuration_ = {"on-date-changed", "on-date-selected"},
            .accepts_children_    = false
    });
#endif
#if defined(XOS_UI_HAS_NERION)
    Register<NerionView>("NerionView", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
    Register<CanvasView>("CanvasView");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CANVAS_BOARD)
    Register<CanvasBoard>("CanvasBoard");
    Register<CanvasBoard>("canvas-board");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CAROUSEL)
    Register<Carousel>(
        "Carousel",
        {
            .after_children_      = {"default-index", "current-index"},
            .after_configuration_ = {"on-current-changed"}
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CHARTS)
    Register<Charts>("Charts", {.accepts_children_ = false});
    Register<Charts>("charts", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CHECK_BOX)
    Register<CheckBox>("CheckBox");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
    Register<ComboBox>(
        "ComboBox",
        {.after_children_      = {"selected-index"},
         .after_configuration_ = {"on-selection-changed"},
         .accepts_children_    = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CONSOLE)
    Register<ConsoleView>("ConsoleView", {.accepts_children_ = false});
    Register<ConsoleView>("Console", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DATE_PICKER)
    Register<DatePicker>(
        "DatePicker",
        {
            .after_children_      = {"minimum-date", "maximum-date", "disabled-dates", "date"},
            .after_configuration_ = {"on-date-changed", "on-date-input-invalid", "on-clear"},
            .accepts_children_    = false
    });
    RegisterDefinition(
        "DateRangePicker",
        {
            .create_ =
                [] { return std::make_shared<DatePicker>(DatePicker::SelectionMode::RANGE); },
            .after_children_ = {"minimum-date", "maximum-date", "disabled-dates", "date-range"},
            .after_configuration_ =
                {"on-date-range-changed", "on-date-range-input-invalid", "on-clear"},
            .accepts_children_ = false
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DIVIDER)
    Register<Divider>("Divider");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DOUBLE_SPIN_BOX)
    Register<DoubleSpinBox>("DoubleSpinBox", {.accepts_children_ = false});
#endif
    Register<ElementGroup>("Flex");
    Register<ElementGroup>("Column");
    Register("Row", []() -> std::shared_ptr<Element> {
        auto row = std::make_shared<ElementGroup>();
        return row->SetAttribute("flex-direction", "row") ? row : nullptr;
    });
#if !defined(XOS_UI_DISABLE_VIEW_GIF)
    Register<GifView>("GifView", {.after_configuration_ = {"src"}, .accepts_children_ = false});
    Register<GifView>("gif-view", {.after_configuration_ = {"src"}, .accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
    Register<ImageView>("ImageView");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    Register<Label>("Label");
    Register<Label>("Text");
#endif
    Register<ElementGroup>("LinearLayout");
#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR)
    Register<ToolBar>("ToolBar", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
    Register<MenuBar>("MenuBar", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
    Register<GridView>("GridView", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
    Register<ListView>("ListView", {.accepts_children_ = false});
    Register<ListView>("RecyclerView", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
    Register<TableView>(
        "TableView",
        {
            .after_children_   = {"column-widths", "column-editable", "frozen-columns"},
            .accepts_children_ = false
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    Register<TreeTableView>(
        "TreeTableView",
        {
            .after_children_   = {"column-widths", "column-editable", "frozen-columns"},
            .accepts_children_ = false
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_VIEW)
    const ViewDefinition tree{
        .file_attributes_ = {"file-icon-src", "folder-icon-src"},
          .accepts_children_ = false
    };
    Register<TreeView>("TreeView", tree);
    Register<TreeView>("tree-view", tree);
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_EDITOR)
    Register<MarkdownEditor>(
        "MarkdownEditor",
        {
            .after_children_   = {"src", "markdown", "text"},
            .accepts_children_ = false,
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_VIEW)
    Register<MarkdownView>(
        "MarkdownView",
        {
            .after_children_   = {"src", "markdown", "text"},
            .accepts_children_ = false,
    });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RICH_EDITOR)
    Register<RichEditor>(RichStrings::kRichEditorTag, {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RICH_TEXT)
    Register<RichText>(RichStrings::kRichTextTag, {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LOTTIE)
    Register<LottieView>("LottieView");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_PROGRESS_BAR)
    Register<ProgressBar>("ProgressBar", {.after_configuration_ = {"on-value-changed"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RADIO_BUTTON)
    Register<RadioButton>("RadioButton");
    Register<ElementGroup>("RadioGroup");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_BAR)
    Register<ScrollBar>("ScrollBar");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_VIEW)
    Register<ScrollView>("ScrollView");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SLIDER)
    Register<Slider>("SeekBar", {.after_configuration_ = {"on-value-changed"}});
    Register<Slider>("Slider", {.after_configuration_ = {"on-value-changed"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPIN_BOX)
    Register<SpinBox>("SpinBox", {.accepts_children_ = false});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPLIT_PANE)
    Register<SplitPane>("SplitPane");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPLIT_VIEW)
    Register<SplitView>("SplitView");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_STACKED_VIEW)
    Register<StackedView>(
        "StackedView",
        {
            .after_children_      = {"current-index"},
            .after_configuration_ = {"on-current-changed"},
        });
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
    Register<SvgView>("SvgView");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SWITCH)
    Register<Switch>("Switch");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TAB_PAGE)
    Register<TabPage>("TabPage");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TAB_VIEW)
    Register<TabView>(
        "TabView",
        {.after_children_ = {"selected-index"}, .after_configuration_ = {"on-selection-changed"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
    Register<TextField>("TextField");
    Register<TextField>("Input");
    Register("Password", []() -> std::shared_ptr<Element> {
        auto field = std::make_shared<TextField>();
        return field->SetInputType(TextField::InputType::PASSWORD) ? field : nullptr;
    });
    Register<TextField>("EditText");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SUBLIME_EDITOR)
    Register<SublimeEditor>("sublime-editor");
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    Register<Label>("TextView");
#endif
    Register<Element>("View");
    Register<ElementGroup>("ViewGroup");
    Register<Element>("Element");
    Register<ElementGroup>("ElementGroup");
#if !defined(XOS_UI_DISABLE_VIEW_VIDEO_VIEW)
    Register<VideoView>(
        "VideoView",
        {.after_configuration_ = {"src"}, .accepts_children_ = false, .src_accepts_http_ = true});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    Register<WebView>("WebView", {.accepts_children_ = false, .src_is_file_ = false});
#endif
}

/**
 * @brief Install a constructor for a layout tag.
 * @param name Tag name.
 * @param constructor Callable that creates a detached view.
 * @return True for a valid tag and callable.
 */
bool ViewFactory::Register(std::string name, Constructor constructor) {
    return RegisterDefinition(std::move(name), {.create_ = std::move(constructor)});
}

/**
 * @brief Store a complete immutable definition after validating its initialization stages.
 * @param name Case-sensitive XML tag.
 * @param definition Factory and declarative rules.
 * @return True if the definition was accepted.
 */
bool ViewFactory::RegisterDefinition(std::string name, ViewDefinition definition) {
    if (name.empty() || !definition.create_ || !HasValidPhases(definition.after_children_) ||
        !HasValidPhases(definition.after_configuration_)) {
        return false;
    }
    for (const auto& attribute : definition.after_children_) {
        if (std::ranges::find(definition.after_configuration_, attribute) !=
            definition.after_configuration_.end()) {
            return false;
        }
    }

    /*
     * Keep factory-managed child lists private during live document edits too.
     */
    if (!definition.accepts_children_) {
        definition.create_ = [make = std::move(definition.create_)] {
            auto view = make();
            if (view) {
                view->accepts_layout_children_ = false;
            }
            return view;
        };
    }
    definitions_.insert_or_assign(
        std::move(name), std::make_shared<ViewDefinition>(std::move(definition)));
    return true;
}

/**
 * @brief Retain the exact registration for the duration of a component build.
 * @param name Case-sensitive XML tag.
 * @return Immutable registration or null if unknown.
 */
std::shared_ptr<const ViewDefinition> ViewFactory::FindDefinition(std::string_view name) const {
    const auto found = definitions_.find(name);
    return found == definitions_.end() ? nullptr : found->second;
}

/**
 * @brief Run the registered factory for one component.
 * @param name Case-sensitive component tag.
 * @return New view or null.
 */
std::shared_ptr<Element> ViewFactory::Create(std::string_view name) const {
    const auto definition = FindDefinition(name);
    return definition ? definition->create_() : nullptr;
}

/**
 * @brief Return a stable snapshot of the tag names available to this factory.
 * @return The current registered tags.
 */
std::vector<std::string> ViewFactory::GetRegisteredTags() const {
    std::vector<std::string> tags;
    tags.reserve(definitions_.size());
    for (const auto& entry : definitions_) {
        tags.push_back(entry.first);
    }
    return tags;
}

}
