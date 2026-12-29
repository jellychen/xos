/**
 * @file layout-paint.cc
 * @brief Validate the shared Paint/Fill/Stroke/Mask/Stop grammar for XML and C++.
 */

#include "layout-paint.h"
#include "layout-node.h"
#include "../view/attr/attributes.h"
#include "../view/attr/theme.h"
#include "../view/base/element.h"

namespace XOS::UI::Detail {
namespace {
using Kind  = BackgroundFill::Kind;
using Align = OutlineStroke::Align;

/**
 * @brief Record a layout decoding error at the current location.
 * @param node Node being processed in the hierarchy.
 * @param message User-visible message text.
 * @param error Receives diagnostic text on failure.
 * @return False after recording the diagnostic.
 */
bool Fail(const LayoutNode& node, std::string message, std::string& error) {
    error = node.line_ ? "line " + std::to_string(node.line_) + " " : "";
    error += "<" + node.name_ + "> " + message;
    return false;
}

/**
 * @brief Resolve a color expression in the current layout context.
 * @param text Text supplied by the caller.
 * @param theme Palette and metrics for the current appearance.
 * @return Resolved paint color, or no value for an unknown token.
 */
std::optional<SkColor> Color(std::string_view text, const Theme* theme) {
    if (!theme || !text.starts_with('@')) {
        return ParseColor(text);
    }
    const auto resolved = theme->Resolve(text);
    return resolved ? ParseColor(*resolved) : std::nullopt;
}

/**
 * @brief Decode the stroke dash pattern from the layout attribute.
 * @param text Text supplied by the caller.
 * @param stroke Stroke.
 * @return True if the operation succeeds.
 */
bool ParseDashes(std::string_view text, OutlineStroke& stroke) {
    constexpr std::string_view spaces = " \t\r\n";
    while (!text.empty()) {
        const auto start = text.find_first_not_of(spaces);
        if (start == std::string_view::npos) {
            break;
        }
        text.remove_prefix(start);
        const auto token  = text.substr(0, text.find_first_of(spaces));
        const auto number = ParseNumber(token);
        if (!number || *number <= 0) {
            return false;
        }
        stroke.dashes_.push_back(*number);
        text.remove_prefix(token.size());
    }
    return !stroke.dashes_.empty() && stroke.dashes_.size() % 2 == 0;
}

/**
 * @brief Read paint settings for a single declarative layer.
 * @param node Node being processed in the hierarchy.
 * @param fill Fill.
 * @param stroke Stroke.
 * @param theme Palette and metrics for the current appearance.
 * @param error Receives diagnostic text on failure.
 * @return True if the operation succeeds.
 */
bool ReadLayer(
    const LayoutNode& node,
    BackgroundFill&   fill,
    OutlineStroke*    stroke,
    const Theme*      theme,
    std::string&      error) {
    for (const auto& [key, value] : node.attributes_) {
        const auto invalid = [&] { return Fail(node, "invalid attribute '" + key + "'", error); };
        if (key == "kind") {
            if (value == "solid") {
                fill.kind_ = Kind::SOLID;
            } else if (value == "linear") {
                fill.kind_ = Kind::LINEAR;
            } else if (value == "radial") {
                fill.kind_ = Kind::RADIAL;
            } else if (value == "angular") {
                fill.kind_ = Kind::ANGULAR;
            } else if (value == "diamond") {
                fill.kind_ = Kind::DIAMOND;
            } else {
                return invalid();
            }
        } else if (key == "color") {
            const auto color = Color(value, theme);
            if (!color) {
                return invalid();
            }
            fill.color_ = *color;
        } else if (key == "from" || key == "to" || key == "axis") {
            const auto point = ParsePoint(value);
            if (!point) {
                return invalid();
            }
            if (key == "from") {
                fill.from_ = *point;
            } else if (key == "to") {
                fill.to_ = *point;
            } else {
                fill.axis_ = *point;
            }
        } else if (key == "opacity") {
            const auto number = ParseNumber(value);
            if (!number || *number < 0 || *number > 1) {
                return invalid();
            }
            fill.opacity_ = *number;
        } else if (key == "blend" && node.name_ != "Mask") {
            const auto mode = ParseBlendMode(value);
            if (!mode) {
                return invalid();
            }
            fill.blend_ = *mode;
        } else if (stroke && (key == "width" || key == "phase")) {
            const auto number = ParseNumber(value);
            if (!number || (key == "width" && *number <= 0)) {
                return invalid();
            }
            (key == "width" ? stroke->width_ : stroke->phase_) = *number;
        } else if (stroke && key == "align") {
            if (value == "inside") {
                stroke->align_ = Align::INSIDE;
            } else if (value == "center") {
                stroke->align_ = Align::CENTER;
            } else if (value == "outside") {
                stroke->align_ = Align::OUTSIDE;
            } else {
                return invalid();
            }
        } else if (stroke && key == "dashes") {
            if (!ParseDashes(value, *stroke)) {
                return invalid();
            }
        } else {
            return invalid();
        }
    }
    if (fill.kind_ == Kind::SOLID) {
        if (!node.attributes_.contains("color") || !node.children_.empty() ||
            node.attributes_.contains("from") || node.attributes_.contains("to") || fill.axis_) {
            return Fail(node, "solid paint requires color and no gradient geometry", error);
        }
        return true;
    }
    if (node.attributes_.contains("color") || node.children_.empty()) {
        return Fail(node, "gradient requires Stop children with offset and color", error);
    }
    fill.stops_.reserve(node.children_.size());
    for (const auto& stop : node.children_) {
        const auto position = stop.attributes_.find("offset");
        const auto token    = stop.attributes_.find("color");
        if (stop.name_ != "Stop" || !stop.children_.empty() || stop.attributes_.size() != 2 ||
            position == stop.attributes_.end() || token == stop.attributes_.end()) {
            return Fail(stop, "expected Stop with offset and color", error);
        }
        auto offset = ParseNumber(position->second);
        if (!offset || *offset < 0 || *offset > 1 ||
            (!fill.stops_.empty() && *offset < fill.stops_.back().position_)) {
            return Fail(stop, "expected ordered offsets between 0 and 1", error);
        }
        const auto color = Color(token->second, theme);
        if (!color) {
            return Fail(stop, "invalid color", error);
        }
        fill.stops_.push_back({*offset, *color});
    }
    return true;
}
}

/**
 * @brief Compile a Paint child before installing the component's regular children.
 * @param view View involved in this operation.
 * @param paint Paint parameters for drawing.
 * @param theme Palette and metrics for the current appearance.
 * @param error Receives diagnostic text on failure.
 * @return True if the operation succeeds.
 */
bool ApplyLayoutPaint(
    Element&          view,
    const LayoutNode& paint,
    const Theme*      theme,
    std::string&      error) {
    if (!paint.attributes_.empty() || paint.children_.empty()) {
        return Fail(paint, "expected Fill, Stroke or Mask children and no attributes", error);
    }
    Common::SmallVector<BackgroundFill, 2> fills;
    Common::SmallVector<OutlineStroke, 1>  strokes;
    std::optional<BackgroundFill>          mask;
    for (const auto& layer : paint.children_) {
        if (layer.name_ == "Fill") {
            if (!ReadLayer(layer, fills.emplace_back(), nullptr, theme, error)) {
                return false;
            }
        } else if (layer.name_ == "Stroke") {
            auto& stroke = strokes.emplace_back();
            if (!ReadLayer(layer, stroke.paint_, &stroke, theme, error)) {
                return false;
            }
        } else if (layer.name_ == "Mask" && !mask) {
            if (!ReadLayer(layer, mask.emplace(), nullptr, theme, error)) {
                return false;
            }
        } else {
            return Fail(layer, "expected Fill, Stroke or a single Mask", error);
        }
    }
    if ((!fills.empty() && !view.SetBackgroundFills(fills)) ||
        (!strokes.empty() && !view.SetOutlineStrokes(strokes)) ||
        (mask && !view.SetAlphaMaskFill(*mask))) {
        return Fail(paint, "invalid paint geometry or unsupported shader", error);
    }
    return true;
}

}
