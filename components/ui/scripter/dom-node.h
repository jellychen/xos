/**
 * @file dom-node.h
 * @brief Declares the native object shared by JavaScript element references.
 */

#ifndef COMPONENTS_UI_SCRIPTER_DOM_NODE_H
#define COMPONENTS_UI_SCRIPTER_DOM_NODE_H

#include "context.h"
#include "../view/animation/animation-handle.h"

namespace XOS::UI::Scripter::Detail {
/**
 * @brief Represents one native element in a single script context.
 */
struct DomNode {
    /**
     * @brief Weak owner preventing a script wrapper from retaining its session.
     */
    WeakContext context_;

    /**
     * @brief Element retained while a live script wrapper references it.
     */
    std::shared_ptr<Element> element_;

    /**
     * @brief Retire the weak cache entry when the last wrapper disappears.
     */
    ~DomNode();

    /**
     * @brief Check the session and pin the element during native access.
     * @return The referenced element.
     * @throws std::runtime_error If the session or tree was retired.
     */
    [[nodiscard]] std::shared_ptr<Element> Require() const;

    /**
     * @brief Pin a live native receiver and call an explicitly registered UI method.
     * @param args Arguments converted by the interpreter before invoking the receiver.
     * @return Native result copied while the component is alive.
     * @throws std::exception On a retired node or incompatible control type.
     */
    template <class T, auto Method, class... Args>
    auto Invoke(Args... args) const {
        auto  element  = Require();
        auto* receiver = dynamic_cast<T*>(element.get());
        if (!receiver) {
            throw std::invalid_argument("Method unavailable for this UI component");
        }
        return (receiver->*Method)(args...);
    }

    /**
     * @brief Resolve the containing window owned by this session.
     * @return Current window handle or null for a detached tree.
     */
    [[nodiscard]] WindowRef GetWindow() const;

    /**
     * @brief Inspect direct children in insertion order.
     * @return Zero for a leaf or empty container.
     */
    [[nodiscard]] std::size_t ChildCount() const;

    /**
     * @brief Access a direct child without copying its subtree.
     * @param index Zero-based insertion index.
     * @return Shared wrapper or null outside the child list.
     */
    [[nodiscard]] NodeRef ChildAt(std::size_t index) const;

    /**
     * @brief Remove only a direct child through normal subscription teardown.
     * @param child Live wrapper from the same session.
     * @return True when detached.
     */
    bool RemoveChild(NodeRef child);

    /**
     * @brief Set the layout size in logical units.
     * @param width Requested width.
     * @param height Requested height.
     * @return Native validation result.
     */
    bool SetSize(float width, float height);

    /**
     * @brief Resolve the current display text without exposing a password.
     * @return UTF-8 text for supported controls.
     * @throws std::invalid_argument For password inputs or unsupported controls.
     */
    [[nodiscard]] std::string GetText() const;

    /**
     * @brief Read a numeric control value.
     * @return Current value copied from the live control.
     * @throws std::exception On a retired or incompatible component.
     */
    double GetValue() const;

    /**
     * @brief Update a numeric control through its native range validator.
     * @param value Native value argument.
     * @return Native validation result.
     * @throws std::exception On a retired or incompatible component.
     */
    bool SetValue(double value) const;

    /**
     * @brief Read the current zero-based selection if any.
     * @return Current value copied from the live control.
     * @throws std::exception On a retired or incompatible component.
     */
    std::optional<std::size_t> GetSelectedIndex() const;

    /**
     * @brief Update logical font size on labels and text inputs.
     * @param size Native size argument.
     * @return Native validation result.
     * @throws std::exception On a retired or incompatible component.
     */
    bool SetFontSize(float size) const;

    /**
     * @brief Enable or disable native scroll easing.
     * @param enabled Native enabled argument.
     * @throws std::exception On a retired or incompatible component.
     */
    void SetSmoothScrolling(bool enabled) const;

    /**
     * @brief Start the native FadeIn animation.
     * @param duration Optional duration in milliseconds.
     * @return Playback handle with a weak target.
     * @throws std::exception On a retired or incompatible component.
     */
    std::shared_ptr<AnimationHandle> FadeIn(std::optional<int> duration) const;

    /**
     * @brief Start the native FadeOut animation.
     * @param duration Optional duration in milliseconds.
     * @return Playback handle with a weak target.
     * @throws std::exception On a retired or incompatible component.
     */
    std::shared_ptr<AnimationHandle> FadeOut(std::optional<int> duration) const;

    /**
     * @brief Start the native MoveTo animation.
     * @param x Native x argument.
     * @param y Native y argument.
     * @param duration Optional duration in milliseconds.
     * @return Playback handle with a weak target.
     * @throws std::exception On a retired or incompatible component.
     */
    std::shared_ptr<AnimationHandle> MoveTo(float x, float y, std::optional<int> duration) const;

    /**
     * @brief Start the native ScaleTo animation.
     * @param factor Native factor argument.
     * @param duration Optional duration in milliseconds.
     * @return Playback handle with a weak target.
     * @throws std::exception On a retired or incompatible component.
     */
    std::shared_ptr<AnimationHandle> ScaleTo(float factor, std::optional<int> duration) const;

    /**
     * @brief Read the current declarative identifier.
     * @return Owned identifier, empty for anonymous elements.
     */
    [[nodiscard]] std::string Id() const;

    /**
     * @brief Read the last layout rectangle without applying visual transforms.
     * @return Snapshot of parent-local x, y, width and height in logical units.
     */
    [[nodiscard]] Value Bounds() const;

    /**
     * @brief Read the current transform translation, including live animations.
     * @return Snapshot of x and y offsets in logical units.
     */
    [[nodiscard]] Value Translation() const;

    /**
     * @brief Apply a component attribute through the native validator.
     * @param name Attribute key in XML spelling.
     * @param value Serialized property value.
     * @throws std::invalid_argument If the control rejects the attribute.
     */
    void Set(std::string_view name, std::string_view value);

    /**
     * @brief Apply an attribute from a script scalar.
     * @param name Native attribute name.
     * @param value String, number or boolean.
     * @return Receiver for chaining.
     */
    NodeRef SetAttribute(std::string_view name, const Value& value);

    /**
     * @brief Apply attributes in enumeration order.
     * @param props Object containing native attribute names and scalar values.
     * @return Receiver for chaining.
     */
    NodeRef SetProperties(const Value& props);

    /**
     * @brief Update the native identifier.
     * @param id New identifier.
     */
    void SetId(std::string_view id);

    /**
     * @brief Assign the text attribute without modifying the child list.
     * @param text Replacement text.
     */
    void SetText(const Value& text);

    /**
     * @brief Read the write-only text property without extracting sensitive content.
     * @return JavaScript undefined.
     */
    Interpreter::Undefined Text() const;

    /**
     * @brief Change input availability.
     * @param enabled Whether the element accepts input.
     */
    void SetEnabled(bool enabled);

    /**
     * @brief Update visibility.
     * @param visible Whether the element should be shown.
     */
    void SetVisible(bool visible);

    /**
     * @brief Request keyboard focus in the current window.
     * @return True if the request succeeded.
     */
    [[nodiscard]] bool Focus();

    /**
     * @brief Inspect control availability.
     * @return True if the element is enabled.
     */
    [[nodiscard]] bool Enabled() const;

    /**
     * @brief Inspect the native visibility flag.
     * @return True if the element is visible.
     */
    [[nodiscard]] bool Visible() const;

    /**
     * @brief Find an element by ID in this subtree.
     * @param id Nonempty identifier optionally prefixed with a hash.
     * @return Matching wrapper or null.
     * @throws std::invalid_argument For an empty identifier.
     */
    [[nodiscard]] NodeRef Find(std::string id);

    /**
     * @brief Resolve the enclosing element in this session.
     * @return Parent wrapper or null for a detached node or root.
     */
    [[nodiscard]] NodeRef Parent() const;

    /**
     * @brief Attach one detached child without copying the native instance.
     * @param child Element wrapper from this context.
     * @return The attached child.
     * @throws std::invalid_argument If attachment would create an invalid tree.
     */
    NodeRef Append(NodeRef child);

    /**
     * @brief Append any number of native child references in argument order.
     * @param children Borrowed script arguments.
     * @return Receiver for chaining.
     */
    NodeRef AppendAll(const Arguments& children);

    /**
     * @brief Subscribe and return a native unsubscribe function.
     * @param type Case-sensitive event type.
     * @param fn Callable from this context.
     * @param phase Optional propagation phase, defaulting to target.
     * @return Idempotent function holding only a weak context and listener token.
     */
    Callback On(std::string type, Callback fn, std::optional<std::string> phase);

    /**
     * @brief Detach this element and unsubscribe its subtree while permitting reuse.
     * @return True when an existing parent released the element.
     */
    [[nodiscard]] bool Remove();

    /**
     * @brief Invalidate an abandoned detached subtree and all its subscriptions.
     * @throws std::invalid_argument If the element is still mounted or attached.
     */
    void Dispose();

    /**
     * @brief Subscribe to one event phase with a context-local token.
     * @param type Case-sensitive native event name.
     * @param fn Owned script callback.
     * @param phase One of capture, target and bubble.
     * @return Positive token for removal.
     * @throws std::exception If the listener cannot be installed.
     */
    [[nodiscard]] int Listen(std::string type, Callback fn, std::string phase);

    /**
     * @brief Disconnect a subscription belonging to this node.
     * @param token Identity returned by Listen.
     * @return True only for the first successful removal.
     */
    [[nodiscard]] bool Off(int token);

    /**
     * @brief Schedule an animation using the native declaration parser.
     * @param declaration Property and timing expressions.
     * @return Shared controls with a weak animation target.
     * @throws std::invalid_argument If the declaration cannot be scheduled.
     */
    [[nodiscard]] std::shared_ptr<AnimationHandle> Animate(std::string declaration);
};

}

#endif
