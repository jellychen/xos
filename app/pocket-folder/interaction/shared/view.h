/**
 * @file view.h
 * @brief Composes PocketFolder controls from the shared desktop UI library.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_VIEW_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_VIEW_H

#include "strings.h"
#include <components/ui/view/base/element-group.h>
#include <components/ui/view/controller/basic/button.h>
#include <components/ui/view/controller/basic/text-field.h>

namespace XOS::PocketFolder {

using Group  = UI::ElementGroup;
using Panel  = std::shared_ptr<Group>;
using Button = std::shared_ptr<UI::Button>;
using Field  = std::shared_ptr<UI::TextField>;
using Label  = std::shared_ptr<UI::Label>;

/**
 * @brief Dark desktop palette shared by the shell, inspectors and modal windows.
 */
inline constexpr SkColor kCanvas = 0xff181818, kSidebar = 0xff1e1e1e, kPaper = 0xff1c1c1c,
                         kControl = 0xff262626, kRule = 0xff303030, kInk = 0xffdadada,
                         kQuiet = 0xff999999, kAccent = 0xff3484fa, kSelected = 0xff303030,
                         kLink = 0xff92bfff, kGreen = 0xff6addae, kRisk = 0xffff999d;

/**
 * @brief Apply a short list of Yoga and UI attributes to a single element.
 * @param element Target view.
 * @param values Name and value pairs.
 */
inline void Style(
    UI::Element&                                                         element,
    std::initializer_list<std::pair<std::string_view, std::string_view>> values) {
    for (const auto& [name, value] : values) {
        /* Yoga edge-specific padding takes precedence over the all-edges shorthand. */
        if (name == "padding") {
            (void)element.SetAttribute("padding-horizontal", value);
            (void)element.SetAttribute("padding-vertical", value);
        }
        (void)element.SetAttribute(name, value);
    }
}

/**
 * @brief Append a content group.
 * @param parent Hosting layout.
 * @param gap Space between items.
 * @param row Arrange items on one baseline.
 * @return Attached group.
 */
[[nodiscard]] Panel Box(Group& parent, int gap = 0, bool row = false);

/**
 * @brief Let a view take the remaining space in its parent.
 * @param element Growing view.
 */
void Grow(UI::Element& element);

/**
 * @brief Draw a thin separator across a vertical layout.
 * @param parent Hosting panel.
 */
void Rule(Group& parent);

/**
 * @brief Group related settings or actions on one low-contrast surface.
 * @param parent Host column.
 * @return Surface for continuous rows.
 */
[[nodiscard]] Panel Section(Group& parent);

/**
 * @brief Insert a thin separator aligned to a row's text column.
 * @param section Grouped rows.
 * @param start Inset from the leading edge.
 */
void InsetRule(Group& section, int start);

/**
 * @brief Append a text label with a one-line overflow policy.
 * @param parent Hosting panel.
 * @param value Resolved text.
 * @param size Logical type size.
 * @param color Text color.
 * @return Attached label.
 */
Label Line(Group& parent, std::string_view value, float size = 13, SkColor color = kInk);

/**
 * @brief Append a wrapping paragraph.
 * @param parent Hosting layout.
 * @param text Resolved description.
 * @return Attached label.
 */
Label Paragraph(Group& parent, const std::string& text);

/**
 * @brief Append an action with pointer and keyboard feedback.
 * @param parent Hosting layout.
 * @param label Localized action name.
 * @param callback Click handler.
 * @param fill Normal background color.
 * @param icon Optional SVG asset name.
 * @return Attached button.
 */
Button Act(
    Group&                parent,
    std::string_view      label,
    std::function<void()> callback,
    SkColor               fill = kControl,
    std::string_view      icon = {});

/**
 * @brief Apply the same visual input treatment to single-line fields and editors.
 * @param input Text control.
 * @param hint Placeholder.
 * @param height Logical field height.
 */
void InputStyle(UI::TextField& input, std::string_view hint, int height);

/**
 * @brief Append a single-line text control.
 * @param parent Hosting layout.
 * @param hint Placeholder.
 * @param value Initial text.
 * @return Attached field.
 */
[[nodiscard]] Field Input(Group& parent, std::string_view hint, std::string_view value = {});

/**
 * @brief Append a vector image from the installed assets.
 * @param parent Hosting group.
 * @param asset Path relative to the asset directory.
 * @param size Square view size.
 * @return Attached icon view.
 */
std::shared_ptr<UI::Element> Art(Group& parent, std::string_view asset, int size);

/**
 * @brief Append the original application artwork.
 * @param parent Hosting layout.
 * @param size Square view size.
 */
void Brand(Group& parent, int size);

/**
 * @brief Use a transparent track, with a full-width pointer target and a narrow rounded thumb.
 * @param list Shared list or scroller.
 */
inline void ScrollStyle(UI::Element& list) {
    Style(
        list,
        {
            {       "scrollbar-track-color", "#00000000"},
            {       "scrollbar-thumb-color", "#1bffffff"},
            {"scrollbar-thumb-scroll-color", "#2cffffff"},
            { "scrollbar-thumb-hover-color", "#38ffffff"},
            {  "scrollbar-thumb-drag-color", "#57ffffff"}
    });
}

/**
 * @brief Create a scrolling viewport with a flexible content column.
 * @param parent Hosting layout.
 * @param gap Logical item gap.
 * @return Interior column for the caller to populate.
 */
[[nodiscard]] Panel Scroll(Group& parent, int gap = 0);

/**
 * @brief Reveal a changed view without delaying interaction.
 * @param element Newly attached view.
 * @param enabled Honor application and system motion preferences.
 */
void Reveal(UI::Element& element, bool enabled);

/**
 * @brief Attach one focusable click target over a compound row, retaining trailing actions.
 * @param parent Row containing icons, labels and optional menu.
 * @param title Accessible action name.
 * @param action Action associated with the complete row.
 * @param selected True for an already selected item.
 * @param trailing Space reserved for independent buttons at the trailing edge.
 * @return Attached input target.
 */
Button RowAction(
    Group&                parent,
    const std::string&    title,
    std::function<void()> action,
    bool                  selected = false,
    float                 trailing = 0);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_VIEW_H
