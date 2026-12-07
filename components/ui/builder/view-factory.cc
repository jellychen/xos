/**
 * @file view-factory.cc
 * @brief Provides standard component factories for XML and application code.
 */

#include "view-factory.h"

#include "../view/views.h"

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
    Register<ActivityIndicator>("ActivityIndicator");
    Register<Button>("Button");
    Register<Button>("ImageButton");
    Register<CalendarView>(
        "CalendarView",
        {
            .after_children_      = {"minimum-date", "maximum-date", "disabled-dates", "date"},
            .after_configuration_ = {"on-date-changed", "on-date-selected"},
            .accepts_children_    = false
    });
    Register<CanvasView>("CanvasView");
    Register<CheckBox>("CheckBox");
    Register<ComboBox>(
        "ComboBox",
        {.after_children_      = {"selected-index"},
         .after_configuration_ = {"on-selection-changed"},
         .accepts_children_    = false});
    Register<ConsoleView>("ConsoleView", {.accepts_children_ = false});
    Register<ConsoleView>("Console", {.accepts_children_ = false});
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
    Register<Divider>("Divider");
    Register<DoubleSpinBox>("DoubleSpinBox", {.accepts_children_ = false});
    Register<ElementGroup>("Flex");
    Register<ImageView>("ImageView");
    Register<Label>("Label");
    Register<ElementGroup>("LinearLayout");
    Register<ListView>("ListView", {.accepts_children_ = false});
    Register<ListView>("RecyclerView", {.accepts_children_ = false});
    Register<LottieView>("LottieView");
    Register<ProgressBar>("ProgressBar");
    Register<RadioButton>("RadioButton");
    Register<ElementGroup>("RadioGroup");
    Register<ScrollBar>("ScrollBar");
    Register<ScrollView>("ScrollView");
    Register<Slider>("SeekBar");
    Register<Slider>("Slider");
    Register<SpinBox>("SpinBox", {.accepts_children_ = false});
    Register<SplitPane>("SplitPane");
    Register<SplitView>("SplitView");
    Register<StackedView>(
        "StackedView",
        {
            .after_children_      = {"current-index"},
            .after_configuration_ = {"on-current-changed"},
        });
    Register<SvgView>("SvgView");
    Register<Switch>("Switch");
    Register<TabPage>("TabPage");
    Register<TabView>("TabView", {.after_children_ = {"selected-index"}});
    Register<TextField>("TextField");
    Register<TextField>("EditText");
    Register<SublimeEditor>("sublime-editor");
    Register<Label>("TextView");
    Register<Element>("View");
    Register<ElementGroup>("ViewGroup");
    Register<Element>("Element");
    Register<ElementGroup>("ElementGroup");
    Register<WebView>("WebView", {.accepts_children_ = false, .src_is_file_ = false});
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

}
