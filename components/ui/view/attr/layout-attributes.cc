/**
 * @file layout-attributes.cc
 * @brief Applies declarative dimensions, flex configuration and spacing to Yoga.
 */

#include "layout-attributes.h"
#include "dimension.h"

#include "attributes.h"

#include "common/container/inlined-vector.h"

#include <array>
#include <tuple>
#include <variant>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Retain only the typed Yoga setter and its arguments, never the caller's strings.
 * A single property is dispatched directly, without constructing the batch.
 */
template <class... Args>
struct Write {
    /**
     * @brief Typed Yoga function pointer invoked with the stored arguments during the layout batch.
     */
    void (*setter_)(YGNodeRef, Args...);

    /**
     * @brief Owned values captured when parsing the declaration and passed to the Yoga setter in
     * order.
     */
    std::tuple<Args...> arguments_;

    /**
     * @brief Commit the prepared layout property to its destination.
     * @param node Node being processed in the hierarchy.
     */
    void Apply(YGNodeRef node) const noexcept {
        std::apply([&](auto... args) { setter_(node, args...); }, arguments_);
    }
};

using LayoutWrite = std::variant<
    Write<>,
    Write<float>,
    Write<YGEdge>,
    Write<YGEdge, float>,
    Write<YGGutter, float>,
    Write<YGDirection>,
    Write<YGBoxSizing>,
    Write<YGAlign>,
    Write<YGPositionType>,
    Write<YGFlexDirection>,
    Write<YGJustify>,
    Write<YGWrap>>;

/**
 * @brief Check whether the attribute can bypass general property dispatch.
 * @param node Node being processed in the hierarchy.
 * @return Result of applying a property directly to the style.
 */
auto DirectWrite(YGNodeRef node) {
    return [node](auto setter, auto... args) {
        if (node) {
            setter(node, args...);
        }
    };
}

/**
 * @brief Yoga setters for the component width.
 */
constexpr Dimension kWidth{
    "width",
    YGNodeStyleSetWidth,
    YGNodeStyleSetWidthPercent,
    YGNodeStyleSetWidthAuto};

/**
 * @brief Yoga setters for the component height.
 */
constexpr Dimension kHeight{
    "height",
    YGNodeStyleSetHeight,
    YGNodeStyleSetHeightPercent,
    YGNodeStyleSetHeightAuto};

/**
 * @brief Dimensions and constraints recognized by XML and runtime properties.
 */
constexpr Dimension kDimensions[]{
    kWidth,
    kHeight,
    { "min-width",YGNodeStyleSetMinWidth,  YGNodeStyleSetMinWidthPercent,nullptr                                                                            },
    {"min-height", YGNodeStyleSetMinHeight, YGNodeStyleSetMinHeightPercent, nullptr},
    { "max-width",  YGNodeStyleSetMaxWidth,  YGNodeStyleSetMaxWidthPercent, nullptr},
    {"max-height", YGNodeStyleSetMaxHeight, YGNodeStyleSetMaxHeightPercent, nullptr},
    {"flex-basis",
      YGNodeStyleSetFlexBasis, YGNodeStyleSetFlexBasisPercent,
      YGNodeStyleSetFlexBasisAuto                                                   },
};

constexpr std::pair<std::string_view, YGEdge> kEdges[]{
    {          "",        YGEdgeAll},
    {      "left",       YGEdgeLeft},
    {       "top",        YGEdgeTop},
    {     "right",      YGEdgeRight},
    {    "bottom",     YGEdgeBottom},
    {     "start",      YGEdgeStart},
    {       "end",        YGEdgeEnd},
    {"horizontal", YGEdgeHorizontal},
    {  "vertical",   YGEdgeVertical},
};

/**
 * @brief Parse a logical length independently of the node being changed.
 * @param value Borrowed attribute token.
 * @return Length and unit, or no value if the token is invalid.
 */
std::optional<YGValue> ParseDimension(std::string_view value) noexcept {
    if (value == "auto") {
        return YGValueAuto;
    }
    if (value == "none") {
        return YGValueUndefined;
    }
    const bool percent = value.ends_with('%');
    if (percent || value.ends_with("px")) {
        value.remove_suffix(percent ? 1 : 2);
    }
    if (auto number = ParseNumber(value); number && *number >= 0) {
        return YGValue{*number, percent ? YGUnitPercent : YGUnitPoint};
    }
    return {};
}

/**
 * @brief Apply an axis token previously validated for this property.
 * @param write Consumer of a validated Yoga setter.
 * @param dimension Named property and Yoga setters.
 * @param value Parsed length or special unit.
 */
void ApplyDimension(const auto& write, const Dimension& dimension, YGValue value) {
    if (value.unit == YGUnitAuto) {
        write(dimension.automatic_);
    } else {
        write(value.unit == YGUnitPercent ? dimension.percent_ : dimension.points_, value.value);
    }
}

/**
 * @brief Match a string token against the supported values of a Yoga enumeration.
 * @tparam T Yoga enumeration type.
 * @tparam N Number of supported tokens.
 * @param write Consumer of a validated Yoga setter.
 * @param value Borrowed attribute token.
 * @param mapping Name-to-enum lookup.
 * @param setter Matching Yoga style setter.
 * @return True when the enumeration token was recognized and applied.
 */
template <class T, std::size_t N>
bool ApplyEnum(
    const auto&      write,
    std::string_view value,
    const std::pair<std::string_view, T> (&mapping)[N],
    void (*setter)(YGNodeRef, T)) {
    for (const auto& [name, candidate] : mapping) {
        if (value == name) {
            write(setter, candidate);
            return true;
        }
    }
    return false;
}

}

/**
 * @brief Apply both dimensions only after validating the pair.
 * @param node Existing Yoga node.
 * @param width Requested width token.
 * @param height Requested height token.
 * @return True when both axes can be set.
 */
bool ApplyLayoutSize(YGNodeRef node, std::string_view width, std::string_view height) noexcept {
    const auto x = ParseDimension(width);
    const auto y = ParseDimension(height);
    if (!x || !y || x->unit == YGUnitUndefined || y->unit == YGUnitUndefined) {
        return false;
    }
    ApplyDimension(DirectWrite(node), kWidth, *x);
    ApplyDimension(DirectWrite(node), kHeight, *y);
    return true;
}

/**
 * @brief Recognize shared Yoga layout attributes used by all views.
 * @param write Consumer of a validated Yoga setter.
 * @param name Case-sensitive declarative property.
 * @param value Attribute token to parse.
 * @return True when a valid attribute was applied.
 */
static bool ParseLayout(const auto& write, std::string_view name, std::string_view value) {
    for (const auto& dimension : kDimensions) {
        if (dimension.name_ == name) {
            const auto length = ParseDimension(value);

            /*
             * Unset only min/max constraints. Sizing and flex basis use auto.
             */
            if (!length || (length->unit == YGUnitAuto && !dimension.automatic_) ||
                (length->unit == YGUnitUndefined && dimension.automatic_)) {
                return false;
            }
            ApplyDimension(write, dimension, *length);
            return true;
        }
    }
    if (name == "direction") {
        constexpr std::pair<std::string_view, YGDirection> kDirections[]{
            {    "ltr",     YGDirectionLTR},
            {    "rtl",     YGDirectionRTL},
            {"inherit", YGDirectionInherit}
        };
        return ApplyEnum(write, value, kDirections, YGNodeStyleSetDirection);
    }
    if (name == "box-sizing") {
        constexpr std::pair<std::string_view, YGBoxSizing> kSizing[]{
            { "border-box",  YGBoxSizingBorderBox},
            {"content-box", YGBoxSizingContentBox}
        };
        return ApplyEnum(write, value, kSizing, YGNodeStyleSetBoxSizing);
    }
    if (name == "align-content") {
        constexpr std::pair<std::string_view, YGAlign> kAlignment[]{
            {        "start",    YGAlignFlexStart},
            {       "center",       YGAlignCenter},
            {          "end",      YGAlignFlexEnd},
            {      "stretch",      YGAlignStretch},
            {"space-between", YGAlignSpaceBetween},
            { "space-around",  YGAlignSpaceAround},
            { "space-evenly",  YGAlignSpaceEvenly}
        };
        return ApplyEnum(write, value, kAlignment, YGNodeStyleSetAlignContent);
    }
    if (name == "position") {
        constexpr std::pair<std::string_view, YGPositionType> kPositions[]{
            {"relative", YGPositionTypeRelative},
            {"absolute", YGPositionTypeAbsolute},
            {  "static",   YGPositionTypeStatic},
        };
        return ApplyEnum(write, value, kPositions, YGNodeStyleSetPositionType);
    }
    const auto separator = name.find('-');
    const auto property  = separator == std::string_view::npos ? name : name.substr(0, separator);
    const auto suffix =
        separator == std::string_view::npos ? std::string_view{} : name.substr(separator + 1);
    const bool spacing = property == "padding" || property == "margin";
    for (const auto& [edgeName, edge] : kEdges) {
        if (edge == YGEdgeAll ? (name == "padding" || name == "margin")
                              : ((spacing && suffix == edgeName) || name == edgeName)) {
            auto       token   = value;
            const bool percent = token.ends_with('%');
            if (percent || token.ends_with("px")) {
                token.remove_suffix(percent ? 1 : 2);
            }
            if (value == "auto" && property == "margin") {
                write(YGNodeStyleSetMarginAuto, edge);
                return true;
            }
            const auto number = ParseNumber(token);
            if (!number || (property == "padding" && *number < 0)) {
                return false;
            }
            const auto setter =
                property == "padding"
                    ? (percent ? YGNodeStyleSetPaddingPercent : YGNodeStyleSetPadding)
                : property == "margin"
                    ? (percent ? YGNodeStyleSetMarginPercent : YGNodeStyleSetMargin)
                    : (percent ? YGNodeStyleSetPositionPercent : YGNodeStyleSetPosition);

            /*
             * Yoga prioritizes axis insets over All, including control defaults.
             * Reset the axes on a new shorthand; later axis overrides still win.
             */
            if (property == "padding" && edge == YGEdgeAll) {
                write(YGNodeStyleSetPadding, YGEdgeHorizontal, YGUndefined);
                write(YGNodeStyleSetPadding, YGEdgeVertical, YGUndefined);
            }
            write(setter, edge, *number);
            return true;
        }
    }
    if (name == "flex-direction") {
        constexpr std::pair<std::string_view, YGFlexDirection> kDirections[]{
            {           "row",           YGFlexDirectionRow},
            {        "column",        YGFlexDirectionColumn},
            {   "row-reverse",    YGFlexDirectionRowReverse},
            {"column-reverse", YGFlexDirectionColumnReverse},
        };
        return ApplyEnum(write, value, kDirections, YGNodeStyleSetFlexDirection);
    }
    if (name == "align-items" || name == "align-self") {
        constexpr std::pair<std::string_view, YGAlign> kAlignment[]{
            {    "auto",      YGAlignAuto},
            {   "start", YGAlignFlexStart},
            {  "center",    YGAlignCenter},
            {     "end",   YGAlignFlexEnd},
            { "stretch",   YGAlignStretch},
            {"baseline",  YGAlignBaseline},
        };
        return ApplyEnum(
            write,
            value,
            kAlignment,
            name == "align-items" ? YGNodeStyleSetAlignItems : YGNodeStyleSetAlignSelf);
    }
    if (name == "justify-content") {
        constexpr std::pair<std::string_view, YGJustify> kJustification[]{
            {        "start",    YGJustifyFlexStart},
            {       "center",       YGJustifyCenter},
            {          "end",      YGJustifyFlexEnd},
            {"space-between", YGJustifySpaceBetween},
            { "space-around",  YGJustifySpaceAround},
            { "space-evenly",  YGJustifySpaceEvenly},
        };
        return ApplyEnum(write, value, kJustification, YGNodeStyleSetJustifyContent);
    }
    if (name == "flex-wrap") {
        constexpr std::pair<std::string_view, YGWrap> kWrap[]{
            {      "nowrap",      YGWrapNoWrap},
            {        "wrap",        YGWrapWrap},
            {"wrap-reverse", YGWrapWrapReverse},
        };
        return ApplyEnum(write, value, kWrap, YGNodeStyleSetFlexWrap);
    }
    if (name == "gap" || name == "row-gap" || name == "column-gap") {
        const auto length = ParseDimension(value);
        if (!length || (length->unit != YGUnitPoint && length->unit != YGUnitPercent)) {
            return false;
        }
        const auto gutter = name == "row-gap"      ? YGGutterRow
                            : name == "column-gap" ? YGGutterColumn
                                                   : YGGutterAll;
        write(
            length->unit == YGUnitPercent ? YGNodeStyleSetGapPercent : YGNodeStyleSetGap,
            gutter,
            length->value);
        return true;
    }
    if (value.ends_with("px")) {
        value.remove_suffix(2);
    }
    const auto number = ParseNumber(value);
    if (!number || *number < 0) {
        return false;
    }
    const auto setter = name == "aspect-ratio" && *number > 0 ? YGNodeStyleSetAspectRatio
                        : name == "flex-grow"                 ? YGNodeStyleSetFlexGrow
                        : name == "flex-shrink"               ? YGNodeStyleSetFlexShrink
                                                              : nullptr;
    if (setter) {
        write(setter, *number);
    }
    return setter != nullptr;
}

/**
 * @brief Parse and apply one named Yoga layout property.
 * @param node Existing Yoga node, or null to validate without mutation.
 * @param name Case-sensitive layout property name.
 * @param value Entire property token.
 * @return True if recognized and applied.
 */
bool ApplyLayoutAttribute(YGNodeRef node, std::string_view name, std::string_view value) noexcept {
    return ParseLayout(DirectWrite(node), name, value);
}

/**
 * @brief Shared diagnostics for direct updates and declarative construction.
 * @param name Attribute name from the layout declaration.
 * @return A borrowed view of the attribute hint.
 */
std::string_view AttributeHint(std::string_view name) noexcept {
    if (name == "animate") {
        return "expected animation endpoints and optional timing, e.g. x(80) opacity(1) "
               "duration(200) ease(out)";
    }
    if (name == "window-backdrop") {
        return "expected none, window, sidebar, transient, tabbed or glass on a detached root";
    }
    if (name == "opacity") {
        return "expected a finite number in [0, 1]";
    }
    if (name == "enabled" || name == "disabled" || name == "visible" || name == "focusable" ||
        name == "checked" || name == "multiline" || name == "wrap" || name == "tile-cache") {
        return "expected true or false";
    }
    if (name == "background" || name == "text-color" || name == "button-color" ||
        name == "border-color" || name == "accent-color") {
        return "expected #RRGGBB, #AARRGGBB or transparent";
    }
    if (name == "font-size") {
        return "expected a positive finite font size";
    }
    if (name == "object-fit") {
        return "expected contain, cover, fill or tile";
    }
    if (name == "object-position") {
        return "expected two fractions or percentages in [0%, 100%]";
    }
    if (name == "input-type") {
        return "expected text, number, integer or password compatible with the value";
    }
    if (name == "box-shadow") {
        return "expected offsets, blur in [0, 256], spread and color";
    }
    if (name == "layer-color-matrix") {
        return "expected 20 finite matrix entries or none";
    }
    if (name == "clip-path") {
        return "expected SVG path data or none";
    }
    return LayoutHint(name);
}

/**
 * @brief Expected layout syntax for diagnostics. Empty for unknown properties.
 * @param name Name used for lookup.
 * @return A borrowed view of the layout hint.
 */
std::string_view LayoutHint(std::string_view name) noexcept {
    for (const auto& dimension : kDimensions) {
        if (dimension.name_ == name) {
            return dimension.automatic_ ? "expected auto or a nonnegative length (24, 24px, 50%)"
                                        : "expected none or a nonnegative length (24, 24px, 50%)";
        }
    }
    if (name.starts_with("padding-") || name.starts_with("margin-")) {
        const auto suffix = name.substr(name.find('-') + 1);
        bool       known  = false;
        for (const auto& [token, edge] : kEdges) {
            if (edge != YGEdgeAll && suffix == token) {
                known = true;
            }
        }
        if (!known) {
            return {};
        }
    }
    if (name == "gap" || name == "row-gap" || name == "column-gap" || name == "padding" ||
        name.starts_with("padding-")) {
        return "expected a nonnegative length (8, 8px, 2%)";
    }
    if (name == "margin" || name.starts_with("margin-")) {
        return "expected auto or a length";
    }
    if (name == "flex-grow" || name == "flex-shrink") {
        return "expected a nonnegative number";
    }
    if (name == "aspect-ratio") {
        return "expected a positive number";
    }
    if (name == "flex-direction") {
        return "expected row, column, row-reverse or column-reverse";
    }
    if (name == "align-items" || name == "align-self") {
        return "expected auto, start, center, end, stretch or baseline";
    }
    if (name == "direction") {
        return "expected ltr, rtl or inherit";
    }
    if (name == "position") {
        return "expected relative, absolute or static";
    }
    return {};
}

/**
 * @brief Parse each property once and install the batch only if all writes are valid.
 * @param node Node being processed in the hierarchy.
 * @param attributes Attributes.
 * @param rejected Rejected.
 * @return True if the operation succeeds.
 */
bool ApplyLayoutBatch(
    YGNodeRef                                                      node,
    std::span<const std::pair<std::string_view, std::string_view>> attributes,
    std::size_t*                                                   rejected) {
    if (attributes.size() == 1) {
        const bool ok = ApplyLayoutAttribute(node, attributes[0].first, attributes[0].second);
        if (!ok && rejected) {
            *rejected = 0;
        }
        return ok;
    }
    Common::SmallVector<LayoutWrite, 8> writes;
    writes.reserve(attributes.size());
    const auto collect = [&](auto setter, auto... args) {
        writes.emplace_back(Write<decltype(args)...>{setter, {args...}});
    };
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        if (!ParseLayout(collect, attributes[i].first, attributes[i].second)) {
            if (rejected) {
                *rejected = i;
            }
            return false;
        }
    }
    for (const auto& write : writes) {
        std::visit([&](const auto& item) { item.Apply(node); }, write);
    }
    return true;
}

}
