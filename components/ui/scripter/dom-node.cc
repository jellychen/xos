/**
 * @file dom-node.cc
 * @brief Implements direct element access and DOM tree mutations.
 */

#include "dom-node.h"
#include "window-handle.h"
#include "../ui.h"

namespace XOS::UI::Scripter::Detail {
/**
 * @brief Retire the weak cache entry when the last wrapper disappears.
 */
DomNode::~DomNode() {
    if (auto owner = context_.lock(); owner && element_) {
        owner->nodes_.erase(element_.get());
    }
}

/**
 * @brief Check the session and pin the element during native access.
 * @return The referenced element.
 * @throws std::runtime_error If the session or tree was retired.
 */
std::shared_ptr<Element> DomNode::Require() const {
    static_cast<void>(Lock(context_));
    if (!element_) {
        throw std::runtime_error("UI element has been disposed");
    }
    return element_;
}

/**
 * @brief Return the session window only for elements in its active scene.
 * @return Shared window handle or null.
 */
WindowRef DomNode::GetWindow() const {
    auto owner = Lock(context_);
    return Require()->GetElementHost() == owner->host_ ? owner->window_ : nullptr;
}

/**
 * @brief Count direct layout children without exposing private control internals.
 * @return Number of public children.
 */
std::size_t DomNode::ChildCount() const {
    auto group = std::dynamic_pointer_cast<ElementGroup>(Require());
    return group && group->AcceptsLayoutChildren() ? group->GetChildren().size() : 0;
}

/**
 * @brief Resolve a public child through the identity registry.
 * @param index Zero-based insertion position.
 * @return Existing or new wrapper, or null outside the list.
 */
NodeRef DomNode::ChildAt(std::size_t index) const {
    auto group = std::dynamic_pointer_cast<ElementGroup>(Require());
    if (!group || !group->AcceptsLayoutChildren() || index >= group->GetChildren().size()) {
        return {};
    }
    return Lock(context_)->Wrap(group->GetChildren()[index]);
}

/**
 * @brief Detach a direct child and retire subscriptions as with remove().
 * @param child Candidate node from this session.
 * @return True after successful removal.
 */
bool DomNode::RemoveChild(NodeRef child) {
    auto parent = Require();
    return parent->AcceptsLayoutChildren() &&
           Lock(context_)->Resolve(child)->GetParent() == parent.get() && child->Remove();
}

/**
 * @brief Set a numeric logical layout size.
 * @param width Logical width.
 * @param height Logical height.
 * @return Whether the element accepted both dimensions.
 */
bool DomNode::SetSize(float width, float height) {
    return Require()->SetSize(SkSize::Make(width, height));
}

/**
 * @brief Read the current declarative identifier.
 * @return Owned identifier, empty for anonymous elements.
 */
std::string DomNode::Id() const {
    return std::string(Require()->GetId());
}

/**
 * @brief Snapshot native layout coordinates for responsive script components.
 * @return Owned rectangle in parent-local logical units.
 */
Value DomNode::Bounds() const {
    /*
     * Copy all coordinates from the same layout pass before returning to script.
     */
    const auto rect = Require()->GetBounds();
    return Value::Object({
        {     "x",      rect.x()},
        {     "y",      rect.y()},
        { "width",  rect.width()},
        {"height", rect.height()}
    });
}

/**
 * @brief Sample the currently displayed translation before changing an animation.
 * @return Translation in logical units, independent of the layout rectangle.
 */
Value DomNode::Translation() const {
    /*
     * Use the presentation matrix so newly started tracks can continue from this pose.
     */
    const auto matrix = Require()->GetTransform();
    return Value::Object({
        {"x", matrix.getTranslateX()},
        {"y", matrix.getTranslateY()}
    });
}

/**
 * @brief Request keyboard focus in the current window.
 * @return True if the request succeeded.
 */
bool DomNode::Focus() {
    return Require()->RequestFocus();
}

/**
 * @brief Inspect control availability.
 * @return True if the element is enabled.
 */
bool DomNode::Enabled() const {
    return Require()->IsEnabled();
}

/**
 * @brief Inspect the native visibility flag.
 * @return True if the element is visible.
 */
bool DomNode::Visible() const {
    return Require()->IsVisible();
}

/**
 * @brief Apply a component attribute through the native validator.
 * @param name Attribute key in XML spelling.
 * @param value Serialized property value.
 * @throws std::invalid_argument If the control rejects the attribute.
 */
void DomNode::Set(std::string_view name, std::string_view value) {
    /*
     * Collect the native validation diagnostic for the script exception.
     */
    std::string error;
    if (!Require()->TrySetAttribute(name, value, error)) {
        throw std::invalid_argument(error);
    }
}

/**
 * @brief Find an element by ID in this subtree.
 * @param id Nonempty identifier optionally prefixed with a hash.
 * @return Matching wrapper or null.
 * @throws std::invalid_argument For an empty identifier.
 */
NodeRef DomNode::Find(std::string id) {
    if (id.starts_with('#')) {
        id.erase(0, 1);
    }
    if (id.empty()) {
        throw std::invalid_argument("Expected a non-empty element id");
    }

    /*
     * Match the native document lookup, including the root of this subtree.
     */
    Builder::Document document(Require());
    return Lock(context_)->Wrap(document.GetElementById(id));
}

/**
 * @brief Resolve the enclosing element in this session.
 * @return Parent wrapper or null for a detached node or root.
 */
NodeRef DomNode::Parent() const {
    /*
     * The parent pointer is borrowed until the next tree mutation.
     */
    auto parent = Require()->GetParent();
    return parent ? Lock(context_)->Wrap(parent->shared_from_this()) : nullptr;
}

/**
 * @brief Attach one detached child without copying the native instance.
 * @param child Element wrapper from this context.
 * @return The attached child.
 * @throws std::invalid_argument If attachment would create an invalid tree.
 */
NodeRef DomNode::Append(NodeRef child) {
    /*
     * Pin this context across synchronous native calls and any nested dispatch.
     */
    auto owner = Lock(context_);
    auto view  = owner->Resolve(child);

    /*
     * Share document validation with the C++ entry point. A mounted root may have
     * no native host, yet it must never become a descendant of a detached node.
     */
    auto        parent = Require();
    std::string error;
    if (view == owner->root_) {
        throw std::invalid_argument("Cannot append the current document root");
    }
    if (!Builder::Document(parent).AppendChild(*parent, view, error)) {
        throw std::invalid_argument(error);
    }
    return child;
}

/**
 * @brief Append multiple native children without serializing the wrappers.
 * @param children Script arguments borrowed until the callback returns.
 * @return Shared receiver for chaining.
 */
NodeRef DomNode::AppendAll(const Arguments& children) {
    for (std::size_t i = 0; i < children.Size(); ++i) {
        Append(children.Get<NodeRef>(i));
    }
    return Lock(context_)->Wrap(Require());
}

/**
 * @brief Release an abandoned, detached tree even if its handlers capture the wrapper.
 * @throws std::invalid_argument If the element is attached or mounted.
 */
void DomNode::Dispose() {
    /*
     * Pin this context across synchronous native calls and any nested dispatch.
     */
    auto owner = Lock(context_);

    /*
     * Hold the target while inspecting its parent or changing the tree.
     */
    auto view = Require();
    if (view == owner->root_ || view->GetParent() || view->GetElementHost()) {
        throw std::invalid_argument("Detach the element before disposal");
    }
    owner->ReleaseTree(view);
}

/**
 * @brief Detach this element and unsubscribe its subtree while permitting reuse.
 * @return True when an existing parent released the element.
 */
bool DomNode::Remove() {
    /*
     * Hold the target while inspecting its parent or changing the tree.
     */
    auto view = Require();
    if (!view->Remove()) {
        return false;
    }
    Lock(context_)->ReleaseTree(view, false);
    return true;
}

}
