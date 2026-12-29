/**
 * @file context.h
 * @brief Declares the per-session registry and registration functions.
 */

#ifndef COMPONENTS_UI_SCRIPTER_CONTEXT_H
#define COMPONENTS_UI_SCRIPTER_CONTEXT_H

#include "event-listener.h"
#include "../builder/view-factory.h"
#include "../view/base/element-host.h"

#include <unordered_map>

namespace XOS::UI::Scripter::Detail {
using Engine    = Interpreter::Interpreter;
using Arguments = Interpreter::Arguments;
using Value     = Interpreter::Value;
struct DomNode;
struct WindowHandle;
using WindowRef   = std::shared_ptr<WindowHandle>;
using NodeRef     = std::shared_ptr<DomNode>;
using WeakContext = std::weak_ptr<Context>;

/**
 * @brief Groups one session without extending its lifetime through registered functions.
 */
struct Context : std::enable_shared_from_this<Context> {
    /**
     * @brief Associate a registry with the caller's interpreter.
     * @param engine Borrowed engine that outlives the registry.
     */
    explicit Context(Engine& engine) : engine_(engine) {
    }

    /**
     * @brief Optional desktop host borrowed for the session lifetime.
     */
    Application* app_ = nullptr;

    /**
     * @brief Engine borrowed from the host until session teardown.
     */
    Engine& engine_;

    /**
     * @brief XML event sources, tracked weakly even before attachment to a window.
     */
    std::unordered_map<Element*, std::weak_ptr<Element>> action_sources_;

    /**
     * @brief Next weak source collection threshold.
     */
    std::size_t source_limit_ = 64;

    /**
     * @brief Construct a detached XML subtree using the local component registry.
     * @param xml UTF-8 markup with a single root.
     * @return Shared wrapper for the new tree.
     * @throws std::invalid_argument If parsing or component construction fails.
     */
    [[nodiscard]] NodeRef FromXml(std::string_view xml);

    /**
     * @brief Built-in and user-defined constructors shared by both creation paths.
     */
    ViewFactory factory_;

    /**
     * @brief Per-session asset root shared by script and XML builders.
     */
    std::filesystem::path directory_;

    /**
     * @brief Currently mounted tree, retained independently of JavaScript references.
     */
    std::shared_ptr<Element> root_;

    /**
     * @brief Scene retained until the script-created window closes.
     */
    std::shared_ptr<ElementHost> host_;

    /**
     * @brief Stable wrapper for this specific window, replaced only on a fresh open.
     */
    WindowRef window_;

#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
    /**
     * @brief Weak native modal and its optional script callback, owned only during display.
     */
    std::weak_ptr<Window> alert_;

    /**
     * @brief Optional alert callback used by the context when supplied.
     */
    std::optional<Callback> alert_callback_;
#endif

    /**
     * @brief Weak identity cache keyed by the address of each live element.
     */
    std::unordered_map<Element*, std::weak_ptr<DomNode>> nodes_;

    /**
     * @brief Active subscriptions indexed by unique session tokens.
     */
    std::unordered_map<int, EventListener> listeners_;

    /**
     * @brief Named XML actions retained until replacement, removal or shutdown.
     */
    std::unordered_map<std::string, Callback> actions_;

    /**
     * @brief Optional exception receiver for synchronous event handlers.
     */
    std::function<void(std::string_view)> report_;

    /**
     * @brief Last allocated listener token. Zero denotes no listener.
     */
    int serial_ = 0;

    /**
     * @brief Live entry threshold for amortized cleanup of native removals.
     */
    std::size_t sweep_at_ = 64;

    /**
     * @brief Cleared before closing the window to reject reentrant script calls.
     */
    bool active_ = true;

    /**
     * @brief Reuse the wrapper for a live element in this context.
     * @param element Shared native instance or null.
     * @return An identity-preserving wrapper or null.
     */
    [[nodiscard]] NodeRef Wrap(std::shared_ptr<Element> element);

    /**
     * @brief Recover a shared element after checking context ownership.
     * @param node Native wrapper supplied by the caller.
     * @return The original native element.
     * @throws std::exception If the handle is foreign, invalid or disposed.
     */
    [[nodiscard]] std::shared_ptr<Element> Resolve(const NodeRef& node);

    /**
     * @brief Replace the current content after checking the candidate root.
     * @param element Shared top-level view for the new document.
     * @throws std::exception If the root is null, parented or rejected by the host.
     */
    void Mount(std::shared_ptr<Element> element);

    /**
     * @brief Unsubscribe a retired subtree and drop obsolete wrappers.
     * @param tree Shared subtree to retire, or null for an empty document.
     * @param dispose False when removing a node for later reuse.
     */
    void ReleaseTree(const std::shared_ptr<Element>& tree, bool dispose = true);

    /**
     * @brief Deliver an event without letting script exceptions cross the native loop.
     * @param callback Strong handle copied before invoking a potentially self-removing listener.
     * @param event Native dispatch record borrowed only during the call.
     */
    void Dispatch(Callback callback, ViewEvent& event) noexcept;
};

/**
 * @brief Acquire a live session for the duration of a binding call.
 * @param weak Weak reference captured by the interpreter.
 * @return A strong reference for this call.
 * @throws std::runtime_error If teardown has started.
 */
[[nodiscard]] std::shared_ptr<Context> Lock(const WeakContext& weak);

/**
 * @brief Register the element class, component factory and XML loader.
 * @param js Borrowed destination interpreter.
 * @param api Unpublished namespace receiving native functions.
 * @param context Weak reference to the session registry.
 */
void BindElements(Engine& js, Interpreter::Object& api, WeakContext context);

/**
 * @brief Install named XML actions and their removal hook.
 * @param js Borrowed destination interpreter.
 * @param api Unpublished namespace receiving native functions.
 * @param context Weak reference to the session registry.
 */
void BindEvents(Engine& js, Interpreter::Object& api, WeakContext context);

/**
 * @brief Register controls for native animations.
 * @param js Borrowed destination interpreter.
 * @param api Unpublished namespace for the animation prototype.
 */
void BindAnimations(Engine& js, Interpreter::Object& api);

/**
 * @brief Register window creation, placement, events and lifetime operations.
 * @param js Borrowed engine.
 * @param api Unpublished UI namespace.
 * @param context Weak session ownership.
 */
void BindWindows(Engine& js, Interpreter::Object& api, WeakContext context);

#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
/**
 * @brief Bind owner-modal alerts to the session namespace.
 * @param api UI namespace under construction.
 * @param context Weak registry shared by modal callbacks.
 */
void BindAlerts(Interpreter::Object& api, WeakContext context);
#endif
}

#endif
