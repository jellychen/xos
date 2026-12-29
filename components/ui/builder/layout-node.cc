/**
 * @file layout-node.cc
 * @brief Store programmatic properties without serializing or parsing XML.
 */

#include "layout-node.h"
#include "../renderer/control-glyph.h"

#include <charconv>

namespace XOS::UI {

/**
 * @brief Chain initialization steps for each newly built element.
 * @param next Replacement state.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::AddInitializer(Initializer next) {
    if (initialize_) {
        next = [first = initialize_, second = std::move(next)](Element& view) {
            return (*first)(view) && second(view);
        };
    }
    initialize_ = std::make_shared<const Initializer>(std::move(next));
    return *this;
}

/**
 * @brief Configure the vector symbol or image path for this element.
 * @param nameOrFile Symbol name or image resource path.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::Icon(std::string_view nameOrFile) & {
    if (Detail::ParseControlGlyph(nameOrFile)) {
        return Attr("icon", nameOrFile);
    }
    return Attr(nameOrFile.ends_with(".svg") ? "svg-icon-src" : "icon-src", nameOrFile);
}

/**
 * @brief Configure the declarative attribute for this element.
 * @param name Property name stored in the declaration.
 * @param value New property value.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::Attr(std::string_view name, std::string_view value) & {
    if (callbacks_ && callbacks_->contains(name)) {
        auto actions = std::make_shared<LayoutActions>(*callbacks_);
        actions->erase(actions->find(name));
        callbacks_ = actions->empty() ? nullptr : std::move(actions);
    }
    attributes_.insert_or_assign(std::string(name), std::string(value));
    return *this;
}

/**
 * @brief Configure the declarative attribute for this element.
 * @param name Property name stored in the declaration.
 * @param value New property value.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::Attr(std::string_view name, float value) & {
    char       buffer[48];
    const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return Attr(
        name,
        converted.ec == std::errc{} ? std::string_view(buffer, converted.ptr - buffer)
                                    : std::string_view{});
}

/**
 * @brief Configure the corner radius for this element.
 * @param tl Tl.
 * @param tr Tr.
 * @param br Br.
 * @param bl Bl.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::Radius(float tl, float tr, float br, float bl) & {
    char  buffer[192];
    auto* next = buffer;
    for (float radius : {tl, tr, br, bl}) {
        if (next != buffer) {
            *next++ = ' ';
        }
        const auto result = std::to_chars(next, buffer + sizeof(buffer), radius);
        if (result.ec != std::errc{}) {
            return Attr("corner-radii", "");
        }
        next = result.ptr;
    }
    return Attr("corner-radii", std::string_view(buffer, next - buffer));
}

/**
 * @brief Configure the event handler for this element.
 * @param event Input or control event being dispatched.
 * @param action Handler retained by the declaration for each built element.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::On(std::string_view event, std::string_view action) & {
    return Attr("on-" + std::string(event), action);
}

/**
 * @brief Configure the event handler for this element.
 * @param event Input or control event being dispatched.
 * @param handler Callback to register for the requested operation.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::On(std::string_view event, LayoutAction handler) & {
    auto name    = "on-" + std::string(event);
    auto actions = callbacks_ ? std::make_shared<LayoutActions>(*callbacks_)
                              : std::make_shared<LayoutActions>();
    actions->insert_or_assign(name, std::move(handler));
    callbacks_ = std::move(actions);
    attributes_.insert_or_assign(std::move(name), std::string{});
    return *this;
}

/**
 * @brief Configure the event handler for this element.
 * @param event Input or control event being dispatched.
 * @param handler Callback to register for the requested operation.
 * @return This declaration for chained calls.
 */
LayoutNode& LayoutNode::On(std::string_view event, std::function<void()> handler) & {
    if (!handler) {
        return On(event, LayoutAction{});
    }
    return On(event, [call = std::move(handler)](ViewEvent&) { call(); });
}

}
