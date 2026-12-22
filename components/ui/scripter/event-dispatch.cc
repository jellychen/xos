/**
 * @file event-dispatch.cc
 * @brief Converts native payloads and applies synchronous script decisions.
 */

#include "script-event.h"

#include <limits>

namespace XOS::UI::Scripter::Detail {

namespace {
using Interpreter::Value;

/**
 * @brief Snapshot native event data without exposing borrowed pointers.
 * @param value Variant supplied by the native control.
 * @return Owned script-compatible payload or null for absent data.
 */
Value Payload(const ViewEvent::Value& value) {
    return std::visit(
        [](const auto& data) -> Value {
            using T = std::decay_t<decltype(data)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return nullptr;
            } else if constexpr (std::is_same_v<T, PointerEvent>) {
                return Value::Object({
                    {      "x",        data.x_},
                    {      "y",        data.y_},
                    {"scrollX", data.scroll_x_},
                    {"scrollY", data.scroll_y_}
                });
            } else if constexpr (std::is_same_v<T, WebNavigationEvent>) {
                return Value::Object({
                    {  "url",   data.url_},
                    {"error", data.error_}
                });
            } else if constexpr (std::is_same_v<T, FileDropEvent>) {
                /*
                 * Copy file names because the drop event expires on return.
                 */
                std::vector<Value> paths;
                for (const auto& path : data.paths_) {
                    /*
                     * Preserve UTF-8 bytes independently of the platform path encoding.
                     */
                    auto text = path.u8string();
                    paths.emplace_back(
                        std::string(reinterpret_cast<const char*>(text.data()), text.size()));
                }
                return Value::Object({
                    {    "x",                 data.position_.x()},
                    {    "y",                 data.position_.y()},
                    {"paths", Value::TakeArray(std::move(paths))}
                });
            } else if constexpr (std::is_same_v<T, TextCommand>) {
                return static_cast<int>(data);
            } else {
                return data;
            }
        },
        value);
}
}

/**
 * @brief Deliver an event without letting script exceptions cross the native loop.
 * @param callback Strong handle copied before invoking a potentially self-removing listener.
 * @param event Native dispatch record borrowed only during the call.
 */
void Context::Dispatch(Callback callback, ViewEvent& event) noexcept {
    /*
     * Keep the callback alive across self-removal and nested event dispatch.
     */
    try {
        const auto phase    = event.GetPhase();
        auto       snapshot = std::make_shared<ScriptEvent>(
            std::string(event.GetType()),
            Payload(event.GetValue()),
            Wrap(event.GetTarget().shared_from_this()),
            Wrap(event.GetCurrentTarget().shared_from_this()),
            phase == EventPhase::CAPTURE  ? "capture"
                  : phase == EventPhase::BUBBLE ? "bubble"
                                                : "target",
            event.IsDefaultPrevented());
        const auto result = callback.CallMethod<Value>("call", snapshot->current_, snapshot);
        if (snapshot->prevented_ || (result.IsBool() && !result.As<bool>().value())) {
            event.PreventDefault();
        }
        if (snapshot->immediate_) {
            event.StopImmediatePropagation();
        } else if (snapshot->stopped_) {
            event.StopPropagation();
        }
    } catch (const std::exception& e) {
        try {
            if (report_) {
                report_(e.what());
            }
        } catch (...) {
        }
    }
}

/**
 * @brief Subscribe to one event phase with a context-local token.
 * @param type Case-sensitive native event name.
 * @param fn Owned script callback.
 * @param phase One of capture, target and bubble.
 * @return Positive token for removal.
 * @throws std::exception If the listener cannot be installed.
 */
int DomNode::Listen(std::string type, Callback fn, std::string phase) {
    /*
     * Pin this context across synchronous native calls and any nested dispatch.
     */
    auto owner = Lock(context_);

    /*
     * Hold the target while inspecting its parent or changing the tree.
     */
    auto view = Require();
    if (!fn.IsCallable()) {
        throw std::invalid_argument("Expected a callable event handler");
    }
    if (phase != "target" && phase != "capture" && phase != "bubble") {
        throw std::invalid_argument("Expected target, capture or bubble");
    }
    if (owner->serial_ == std::numeric_limits<int>::max()) {
        throw std::overflow_error("UI listener limit");
    }

    /*
     * Never reuse a token. Old unsubscribe closures must remain harmless.
     */
    const int token = ++owner->serial_;

    /*
     * Sweep dead native owners geometrically to avoid quadratic registration cost.
     */
    if (owner->listeners_.size() >= owner->sweep_at_) {
        std::erase_if(
            owner->listeners_, [](const auto& entry) { return entry.second.owner_.expired(); });
        owner->sweep_at_ = 64 + owner->listeners_.size() * 2;
    }

    /*
     * Native listeners capture only a weak context and a token, never a JS function.
     */
    auto sub = view->Subscribe(
        std::move(type),
        [weak = context_, token](ViewEvent& event) {
            /*
             * Ignore callbacks that race with reentrant teardown on the UI thread.
             */
            auto session = weak.lock();
            if (!session || !session->active_) {
                return;
            }

            /*
             * A previous handler may already have unsubscribed this token.
             */
            auto it = session->listeners_.find(token);
            if (it != session->listeners_.end()) {
                session->Dispatch(it->second.callback_, event);
            }
        },
        phase == "capture"  ? EventPhase::CAPTURE
        : phase == "bubble" ? EventPhase::BUBBLE
                            : EventPhase::TARGET);
    if (!sub) {
        throw std::invalid_argument("Invalid UI event");
    }
    owner->listeners_.emplace(token, EventListener{view, std::move(fn), std::move(sub)});
    return token;
}

/**
 * @brief Disconnect a subscription belonging to this node.
 * @param token Identity returned by Listen.
 * @return True only for the first successful removal.
 */
bool DomNode::Off(int token) {
    /*
     * Pin this context across synchronous native calls and any nested dispatch.
     */
    auto owner = Lock(context_);
    auto it    = owner->listeners_.find(token);
    if (it == owner->listeners_.end() || it->second.owner_.lock() != Require()) {
        return false;
    }
    owner->listeners_.erase(it);
    return true;
}

/**
 * @brief Install a native callback and return an independently collectible disconnect function.
 * @param type Event name.
 * @param fn JavaScript callback.
 * @param phase Optional event propagation stage.
 * @return Function removing the listener at most once.
 */
Callback DomNode::On(std::string type, Callback fn, std::optional<std::string> phase) {
    /*
     * The token is unique within the session. Capturing the node here would keep
     * a removed component alive through a stored disconnect function.
     */
    auto       owner  = Lock(context_);
    auto       holder = owner->engine_.ToObject(Value::Object({}));
    const auto token  = Listen(std::move(type), std::move(fn), phase.value_or("target"));
    try {
        holder.Bind("Off", [weak = context_, token] {
            auto session = weak.lock();
            return session && session->listeners_.erase(token) != 0;
        });
        return holder.GetPropertyObject("Off");
    } catch (...) {
        owner->listeners_.erase(token);
        throw;
    }
}

/**
 * @brief Register event snapshots and dynamic XML actions.
 * @param js Borrowed interpreter.
 * @param api Native namespace under construction.
 * @param context Weak reference to the action table.
 */
void BindEvents(Engine& js, Interpreter::Object& api, WeakContext context) {
    js.BindClass(
        "ViewEvent",
        []() -> std::shared_ptr<ScriptEvent> {
            throw std::invalid_argument("UI events are supplied by the host");
    },
        {{"type", &ScriptEvent::type_},
         {"value", &ScriptEvent::value_},
         {"target", &ScriptEvent::target_},
         {"currentTarget", &ScriptEvent::current_},
         {"phase", &ScriptEvent::phase_},
         {"defaultPrevented", &ScriptEvent::IsPrevented, nullptr},
         {"PreventDefault", &ScriptEvent::PreventDefault},
         {"StopPropagation", &ScriptEvent::StopPropagation},
         {"StopImmediatePropagation", &ScriptEvent::StopImmediatePropagation}},
        &api);
    api.Bind("Action", [context](std::string name, Callback callback) {
        if (!callback.IsCallable()) {
            throw std::invalid_argument("Expected a callable action");
        }
        Lock(context)->actions_.insert_or_assign(std::move(name), std::move(callback));
    });
    api.Bind("RemoveAction", [context](std::string name) {
        return Lock(context)->actions_.erase(name) != 0;
    });
}
}
