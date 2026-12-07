/**
 * @file layout-attributes.cc
 * @brief Applies declarative dimensions, flex configuration and spacing to Yoga.
 */

#include "layout-attributes.h"

#include "attributes.h"

#include <array>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Defines the point, percentage and automatic variants of a Yoga dimension setter.
 */
struct Dimension {
    /**
     * @brief Declarative attribute name.
     */
    std::string_view name_;

    /**
     * @brief Setter for a value in logical pixels.
     */
    void (*points_)(YGNodeRef, float);

    /**
     * @brief Setter for a percentage of the containing dimension.
     */
    void (*percent_)(YGNodeRef, float);

    /**
     * @brief Optional setter for automatic sizing.
     */
    void (*automatic_)(YGNodeRef);
};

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
 * @param node Existing Yoga node.
 * @param dimension Named property and Yoga setters.
 * @param value Parsed length or special unit.
 */
void ApplyDimension(YGNodeRef node, const Dimension& dimension, YGValue value) noexcept {
    if (value.unit == YGUnitAuto) {
        dimension.automatic_(node);
    } else {
        (value.unit == YGUnitPercent ? dimension.percent_ : dimension.points_)(node, value.value);
    }
}

/**
 * @brief Match a string token against the supported values of a Yoga enumeration.
 * @tparam T Yoga enumeration type.
 * @tparam N Number of supported tokens.
 * @param node Existing Yoga node.
 * @param value Borrowed attribute token.
 * @param mapping Name-to-enum lookup.
 * @param setter Matching Yoga style setter.
 * @return True when the enumeration token was recognized and applied.
 */
template <class T, std::size_t N>
bool ApplyEnum(
    YGNodeRef        node,
    std::string_view value,
    const std::pair<std::string_view, T> (&mapping)[N],
    void (*setter)(YGNodeRef, T)) {
    for (const auto& [name, candidate] : mapping) {
        if (value == name) {
            setter(node, candidate);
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
    ApplyDimension(node, kWidth, *x);
    ApplyDimension(node, kHeight, *y);
    return true;
}

/**
 * @brief Recognize shared Yoga layout attributes used by all views.
 * @param node Existing node whose style should be updated.
 * @param name Case-sensitive declarative property.
 * @param value Attribute token to parse.
 * @return True when a valid attribute was applied.
 */
bool ApplyLayoutAttribute(YGNodeRef node, std::string_view name, std::string_view value) noexcept {
    for (const auto& dimension : kDimensions) {
        if (dimension.name_ == name) {
            const auto length = ParseDimension(value);
            // Unset only min/max constraints. Sizing and flex basis use auto.
            if (!length || (length->unit == YGUnitAuto && !dimension.automatic_) ||
                (length->unit == YGUnitUndefined && dimension.automatic_)) {
                return false;
            }
            ApplyDimension(node, dimension, *length);
            return true;
        }
    }
    if (name == "position") {
        constexpr std::pair<std::string_view, YGPositionType> kPositions[]{
            {"relative", YGPositionTypeRelative},
            {"absolute", YGPositionTypeAbsolute},
            {  "static",   YGPositionTypeStatic},
        };
        return ApplyEnum(node, value, kPositions, YGNodeStyleSetPositionType);
    }
    constexpr std::pair<std::string_view, YGEdge> kEdges[]{
        {      "left",       YGEdgeLeft},
        {       "top",        YGEdgeTop},
        {     "right",      YGEdgeRight},
        {    "bottom",     YGEdgeBottom},
        {     "start",      YGEdgeStart},
        {       "end",        YGEdgeEnd},
        {"horizontal", YGEdgeHorizontal},
        {  "vertical",   YGEdgeVertical},
    };
    const auto separator = name.find('-');
    const auto property  = separator == std::string_view::npos ? name : name.substr(0, separator);
    const auto suffix =
        separator == std::string_view::npos ? std::string_view{} : name.substr(separator + 1);
    const bool spacing = property == "padding" || property == "margin";
    for (const auto& [edgeName, edge] : kEdges) {
        if ((spacing && suffix == edgeName) || name == edgeName) {
            auto       token   = value;
            const bool percent = token.ends_with('%');
            if (percent || token.ends_with("px")) {
                token.remove_suffix(percent ? 1 : 2);
            }
            if (value == "auto" && property == "margin") {
                YGNodeStyleSetMarginAuto(node, edge);
                return true;
            }
            const auto number = ParseNumber(token);
            if (!number || (property == "padding" && *number < 0)) {
                return false;
            }
            if (property == "padding") {
                (percent ? YGNodeStyleSetPaddingPercent : YGNodeStyleSetPadding)(
                    node, edge, *number);
            } else if (property == "margin") {
                (percent ? YGNodeStyleSetMarginPercent : YGNodeStyleSetMargin)(node, edge, *number);
            } else {
                (percent ? YGNodeStyleSetPositionPercent : YGNodeStyleSetPosition)(
                    node, edge, *number);
            }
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
        return ApplyEnum(node, value, kDirections, YGNodeStyleSetFlexDirection);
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
            node,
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
        return ApplyEnum(node, value, kJustification, YGNodeStyleSetJustifyContent);
    }
    if (name == "flex-wrap") {
        constexpr std::pair<std::string_view, YGWrap> kWrap[]{
            {      "nowrap",      YGWrapNoWrap},
            {        "wrap",        YGWrapWrap},
            {"wrap-reverse", YGWrapWrapReverse},
        };
        return ApplyEnum(node, value, kWrap, YGNodeStyleSetFlexWrap);
    }
    if (value.ends_with("px")) {
        value.remove_suffix(2);
    }
    const auto number = ParseNumber(value);
    if (!number) {
        return false;
    }
    if (*number >= 0 && (name == "gap" || name == "row-gap" || name == "column-gap")) {
        const auto gutter = name == "row-gap"      ? YGGutterRow
                            : name == "column-gap" ? YGGutterColumn
                                                   : YGGutterAll;
        YGNodeStyleSetGap(node, gutter, *number);
    } else if (*number > 0 && name == "aspect-ratio") {
        YGNodeStyleSetAspectRatio(node, *number);
    } else if (*number >= 0 && name == "padding") {
        YGNodeStyleSetPadding(node, YGEdgeAll, *number);
    } else if (name == "margin") {
        YGNodeStyleSetMargin(node, YGEdgeAll, *number);
    } else if (*number >= 0 && name == "flex-grow") {
        YGNodeStyleSetFlexGrow(node, *number);
    } else if (*number >= 0 && name == "flex-shrink") {
        YGNodeStyleSetFlexShrink(node, *number);
    } else {
        return false;
    }
    return true;
}

}
