/**
 * @file view.cc
 * @brief Composes PocketFolder controls from the shared desktop UI library.
 */

#include "view.h"
#include "action-button.h"
#include "hairline.h"
#include <cstdio>
#include <components/ui/renderer/image-asset.h>
#include <include/core/SkImage.h>
#include <include/core/SkSamplingOptions.h>
#include "../../platform/desktop.h"
#include "../../biz/settings/files.h"
#include <components/ui/view/controller/basic/image.h>
#include <components/ui/view/controller/basic/svg.h>
#include <components/ui/view/controller/container/scroll-view.h>
#include <components/ui/view/animation/easing.h>

namespace XOS::PocketFolder {

/**
 * @brief Append a content group.
 * @param parent Hosting layout.
 * @param gap Space between items.
 * @param row Arrange items on one baseline.
 * @return Attached group.
 */
Panel Box(Group& parent, int gap, bool row) {
    auto box = std::make_shared<Group>();
    Style(
        *box,
        {
            {        "gap", std::to_string(gap)},
            {  "min-width",                 "0"},
            {"flex-shrink",                 "0"}
    });
    if (row) {
        Style(
            *box,
            {
                {"flex-direction",    "row"},
                {   "align-items", "center"}
        });
    }
    parent.AddChild(box);
    return box;
}

/**
 * @brief Let a view take the remaining space in its parent.
 * @param element Growing view.
 */
void Grow(UI::Element& element) {
    Style(
        element,
        {
            {  "flex-grow", "1"},
            {"flex-shrink", "1"},
            { "flex-basis", "0"},
            {  "min-width", "0"},
            { "min-height", "0"}
    });
}

/**
 * @brief Draw a thin separator across a vertical layout.
 * @param parent Hosting panel.
 */
void Rule(Group& parent) {
    parent.AddChild(std::make_shared<Hairline>(kRule));
}

/**
 * @brief Group related settings or actions on one low-contrast surface.
 * @param parent Host column.
 * @return Surface for continuous rows.
 */
Panel Section(Group& parent) {
    auto surface = Box(parent);
    surface->SetBackground(0xff1f1f1f);
    surface->SetCornerRadius(10);
    surface->SetPhysicalBorder(1, 0xff2a2a2a);
    return surface;
}

/**
 * @brief Insert a thin separator aligned to a row's text column.
 * @param section Grouped rows.
 * @param start Inset from the leading edge.
 */
void InsetRule(Group& section, int start) {
    auto rule = std::make_shared<Hairline>(kRule);
    Style(
        *rule,
        {
            { "margin-left", std::to_string(start)},
            {"margin-right",                  "16"}
    });
    section.AddChild(rule);
}

namespace {
/**
 * @brief Use a consistent desktop text face for controls and captions.
 * @param element Control that shapes the text.
 * @param heading Distinguish headings from regular body copy.
 */
void Typography(UI::Element& element, bool heading = false) {
#ifdef __APPLE__
    element.SetAttribute("font-family", "PingFang SC");
#elif defined(_WIN32)
    element.SetAttribute("font-family", "Segoe UI");
#endif
#ifdef __APPLE__
    element.SetAttribute("font-weight", heading ? "400" : "300");
#else
    element.SetAttribute("font-weight", heading ? "500" : "400");
#endif
}
}

/**
 * @brief Append a text label with a one-line overflow policy.
 * @param parent Hosting panel.
 * @param value Resolved text.
 * @param size Logical type size.
 * @param color Text color.
 * @return Attached label.
 */
Label Line(Group& parent, std::string_view value, float size, SkColor color) {
    auto label = std::make_shared<UI::Label>(value);
    Typography(*label, size >= 15);
    label->SetFontSize(size);
    label->SetTextColor(size >= 16 && color == kInk ? 0xfff1f1f1 : color);
    label->SetTextEllipsis(true);
    Style(
        *label,
        {
            {     "height", std::to_string(static_cast<int>(size * 1.55f))},
            {  "min-width",                                            "0"},
            {"flex-shrink",                                            "0"}
    });
    parent.AddChild(label);
    return label;
}

/**
 * @brief Append a wrapping paragraph.
 * @param parent Hosting layout.
 * @param text Resolved description.
 * @return Attached label.
 */
Label Paragraph(Group& parent, const std::string& text) {
    auto label = std::make_shared<UI::Label>(text);
    Typography(*label);
    label->SetFontSize(13);
    label->SetTextColor(kQuiet);
    Style(
        *label,
        {
            {      "width", "100%"},
            {       "wrap", "true"},
            {"flex-shrink",    "0"}
    });
    parent.AddChild(label);
    return label;
}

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
    SkColor               fill,
    std::string_view      icon) {
    auto button = std::make_shared<ActionButton>(label);
    Typography(*button);
    button->SetFontSize(13);
    char color[10]{};
    std::snprintf(color, sizeof(color), "#%06x", static_cast<unsigned>(fill & 0xffffff));
    button->SetAttribute("button-color", fill == kSidebar ? "#00000000" : color);
    if (fill == kAccent) {
        button->SetPhysicalBorder(1, 0x36ffffff);
    }
    if (fill == kControl) {
        button->SetPhysicalBorder(1, 0xff373737);
    }
    button->SetTextColor(fill == kSelected || fill == kAccent ? SK_ColorWHITE : kInk);
    button->SetOnClick(std::move(callback));
    Style(
        *button,
        {
            {            "height",  "32"                                  },
            {     "corner-radius",                                     "7"},
            {"padding-horizontal",                                    "10"},
            {       "flex-shrink",                                     "0"},
            {  "focus-ring-color",                               "#6da8ff"},
            {  "focus-ring-width",                                     "1"},
            {  "hover-background",
             fill == kAccent      ? "#4691ff"
             : fill == kSelected  ? "#3b3b3b"
             : fill == 0xff292020 ? "#543039"
             : fill == kSidebar   ? "#323232"
             : "#343434"                                                  },
            {"hover-border-color", fill == kAccent ? "#80b3ff" : "#535353"},
            {     "pressed-color",
             fill == kAccent      ? "#2058b3"
             : fill == 0xff292020 ? "#6b323c"
             : "#222222"                                                  },
            {        "transition",                         "80ms ease-out"}
    });
    if (!icon.empty()) {
        const auto path  = Platform::Assets() / "icons" / (std::string(icon) + ".svg");
        auto       glyph = std::make_unique<UI::SvgView>();
        if (glyph->LoadBundledFile(DisplayPath(path))) {
            button->SetIconView(std::move(glyph));
        }
        Style(
            *button,
            {
                {"icon-size", "15"},
                { "icon-gap",  "6"}
        });
    }
    parent.AddChild(button);
    return button;
}

/**
 * @brief Apply the same visual input treatment to single-line fields and editors.
 * @param input Text control.
 * @param hint Placeholder.
 * @param height Logical field height.
 */
void InputStyle(UI::TextField& input, std::string_view hint, int height) {
    Typography(input);
    input.SetBackground(0xff131313);
    input.SetPhysicalBorder(1, 0xff404040);
    Style(
        input,
        {
            {"hover-background",        "#171717"},
            {"focus-background",        "#131313"},
            {      "transition", "110ms ease-out"}
    });
    Style(
        input,
        {
            {           "height", std::to_string(height)},
            {      "placeholder",                   hint},
            {          "padding",                   "10"},
            {    "corner-radius",                    "8"},
            {       "text-color",              "#eeeeee"},
            {"placeholder-color",              "#969696"},
            {     "accent-color",              "#5795ec"},
            {      "caret-color",              "#b5d4ff"},
            {    "outline-color",              "#383838"},
            {        "font-size",                   "13"},
            {  "selection-color",              "#315987"}
    });
}

/**
 * @brief Append a single-line text control.
 * @param parent Hosting layout.
 * @param hint Placeholder.
 * @param value Initial text.
 * @return Attached field.
 */
Field Input(Group& parent, std::string_view hint, std::string_view value) {
    auto input = std::make_shared<UI::TextField>();
    InputStyle(*input, hint, 40);
    (void)input->SetText(value);
    parent.AddChild(input);
    return input;
}

/**
 * @brief Append a vector image from the installed assets.
 * @param parent Hosting group.
 * @param asset Path relative to the asset directory.
 * @param size Square view size.
 * @return Attached icon view.
 */
std::shared_ptr<UI::Element> Art(Group& parent, std::string_view asset, int size) {
    auto icon = std::make_shared<UI::SvgView>();
    (void)icon->LoadBundledFile(DisplayPath(Platform::Assets() / HostPath(asset)));
    icon->SetSize(SkSize::Make(size, size));
    icon->SetAttribute("flex-shrink", "0");
    parent.AddChild(icon);
    return icon;
}

/**
 * @brief Append the original application artwork.
 * @param parent Hosting layout.
 * @param size Square view size.
 */
void Brand(Group& parent, int size) {
    auto image = std::make_shared<UI::ImageView>();
    // Decode once and prefilter the large source before presenting the pocket at sidebar size.
    static const auto artwork = []() -> sk_sp<SkImage> {
        auto source = UI::Detail::LoadRasterImage(
            DisplayPath(Platform::Assets() / "images/pocket-folder.png"));
        if (!source) {
            return {};
        }
        auto raster = source->makeRasterImage(nullptr);
        if (!raster) {
            return source;
        }
        const auto levels  = raster->withDefaultMipmaps();
        const auto info    = raster->imageInfo().makeWH(232, 232);
        auto       reduced = levels->makeScaled(
            info, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
        return reduced ? reduced : raster;
    }();
    image->SetImage(artwork);
    image->SetSize(SkSize::Make(size, size));
    parent.AddChild(image);
}

/**
 * @brief Create a scrolling viewport with a flexible content column.
 * @param parent Hosting layout.
 * @param gap Logical item gap.
 * @return Interior column for the caller to populate.
 */
Panel Scroll(Group& parent, int gap) {
    auto list = std::make_shared<UI::ScrollView>();
    ScrollStyle(*list);
    Grow(*list);
    parent.AddChild(list);
    auto body = Box(*list, gap);
    body->SetAttribute("padding-right", "7");
    body->SetAttribute("width", "100%");
    return body;
}

/**
 * @brief Reveal a changed view without delaying interaction.
 * @param element Newly attached view.
 * @param enabled Honor application and system motion preferences.
 */
void Reveal(UI::Element& element, bool enabled) {
    if (!enabled) {
        return;
    }
    using namespace std::chrono_literals;
    // Keep the text baseline on the same physical row throughout the reveal.
    element.SetOpacity(.94f);
    if (!element.AnimateOpacity(1, 85ms, UI::Easing::EaseOut())) {
        element.SetOpacity(1);
    }
}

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
    bool                  selected,
    float                 trailing) {
    /* Descendants share a hover color so moving across the icon, date and menu is continuous. */
    Style(
        parent,
        {
            {  "hover-background", selected ? "#3b3b3b" : "#262626"},
            {"hover-border-color",                        "#444444"},
            {        "transition",                 "115ms ease-out"}
    });
    auto hit = std::make_shared<ActionButton>();
    hit->EditLayout([trailing](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, 0);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
        YGNodeStyleSetPosition(node, YGEdgeBottom, 0);
        YGNodeStyleSetPosition(node, YGEdgeRight, trailing);
        YGNodeStyleSetPadding(node, YGEdgeHorizontal, 0);
        YGNodeStyleSetPadding(node, YGEdgeVertical, 0);
    });
    Style(
        *hit,
        {
            {"accessibility-label",         title},
            {       "button-color", "transparent"},
            {   "focus-ring-color",     "#6ca9ff"},
            {   "focus-ring-width",           "1"},
            {      "pressed-color",   "#24ffffff"},
            {      "corner-radius",           "8"}
    });
    hit->SetOnClick(std::move(action));
    parent.AddChild(hit);
    return hit;
}

}  // namespace XOS::PocketFolder
