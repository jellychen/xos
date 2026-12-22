/**
 * @file session.cc
 * @brief Installs one UI facade and manages the optional native window.
 */

#include "session.h"
#include "dom-node.h"
#include "viewport.h"
#include "../ui.h"
#include "../backend/window.h"
#include "../backend/window-options.h"

#include <iostream>

namespace XOS::UI::Scripter {
using namespace Detail;

/**
 * @brief Install UI bindings once in a fresh interpreter context.
 * @param engine Borrowed UI-thread engine that must outlive this session.
 * @param application Optional borrowed desktop application, required for UI.OpenWindow.
 * @throws std::exception If the interpreter cannot register the bindings.
 */
Session::Session(Engine& engine, Application* application)
    : engine_(engine), context_(std::make_shared<Context>(engine)) {
    context_->factory_.Register<Viewport>("Viewport");
    context_->app_    = application;
    context_->report_ = [](std::string_view error) { std::cerr << error << '\n'; };

    /*
     * Interpreter functions may survive this session. Do not capture the owning object.
     */
    WeakContext weak = context_;
    auto        api  = engine.ToObject(Value::Object({}));
    BindAnimations(engine, api);
    BindElements(engine, api, weak);
    BindEvents(engine, api, weak);

    /*
     * Define a live read-only property before publishing the namespace. All callbacks
     * below are native functions and do not require parsing or evaluating source text.
     */
    auto descriptor = engine.ToObject(
        Value::Object({
            {"enumerable", true}
    }));
    descriptor.Bind("get", [weak] {
        auto owner = Lock(weak);
        return owner->Wrap(owner->root_);
    });
    auto object = engine.GetGlobalObject("Object");
    object.CallMethod<void>("defineProperty", api, "root", descriptor);
    api.Bind("Get", [weak](std::string id) -> NodeRef {
        auto owner = Lock(weak);
        return owner->root_ ? owner->Wrap(owner->root_)->Find(std::move(id)) : nullptr;
    });
    api.Bind("Mount", [weak](const Arguments& args) {
        if (args.Size() != 1) {
            throw std::invalid_argument("mount expects XML or an element");
        }
        auto owner = Lock(weak);
        auto node =
            args.IsString(0) ? owner->FromXml(args.Get<std::string_view>(0)) : args.Get<NodeRef>(0);
        owner->Mount(owner->Resolve(node));
        return node;
    });
    BindWindows(engine, api, weak);
#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
    BindAlerts(api, weak);
#endif
    object.CallMethod<void>("freeze", api);
    engine.Bind("UI", api);
}

/**
 * @brief Disconnect callbacks and close the owned window before engine teardown.
 */
Session::~Session() {
    context_->active_ = false;
    context_->listeners_.clear();
    context_->actions_.clear();
#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
    context_->alert_callback_.reset();
    if (auto alert = context_->alert_.lock()) {
        alert->Close();
    }
#endif
    if (auto window = context_->host_ ? context_->host_->GetWindow() : nullptr) {
        window->Close();
    }

    /*
     * Wrapper destruction can update the index. Iterate an independent snapshot.
     */
    auto nodes = std::move(context_->nodes_);
    for (auto& [key, weak] : nodes) {
        if (auto node = weak.lock()) {
            node->element_.reset();
        }
    }
}

/**
 * @brief Access constructors shared by XML and script-created elements.
 * @return The registry owned by this session.
 */
ViewFactory& Session::Factory() {
    return context_->factory_;
}

/**
 * @brief Keep relative asset resolution local to this interpreter context.
 * @param directory Resource base for newly constructed component trees.
 */
void Session::SetResourceDirectory(std::filesystem::path directory) {
    context_->directory_ = std::move(directory);
}

/**
 * @brief Inspect the current document.
 * @return Shared root or null before mounting and after window closure.
 */
std::shared_ptr<Element> Session::Root() const {
    return context_->root_;
}

/**
 * @brief Replace the current content after checking the candidate root.
 * @param root Shared top-level element to retain.
 * @throws std::exception If the root is null, parented or rejected by the host.
 */
void Session::Mount(std::shared_ptr<Element> root) {
    context_->Mount(std::move(root));
}

/**
 * @brief Publish a native element using its existing wrapper when possible.
 * @param name Unused global name in the current context.
 * @param element Shared element, or null to publish JavaScript null.
 * @throws std::exception If the interpreter rejects the binding.
 */
void Session::Expose(std::string_view name, const std::shared_ptr<Element>& element) {
    engine_.Bind(name, context_->Wrap(element));
}

/**
 * @brief Recover a shared element after checking context ownership.
 * @param object Script handle belonging to this session.
 * @return The original native element.
 * @throws std::exception If the handle is foreign, invalid or disposed.
 */
std::shared_ptr<Element> Session::Resolve(const Interpreter::Object& object) const {
    return context_->Resolve(object.GetValue<NodeRef>());
}

/**
 * @brief Replace the event error sink on the UI thread.
 * @param handler Owned receiver of a borrowed message, or empty to ignore errors.
 */
void Session::OnError(std::function<void(std::string_view)> handler) {
    context_->report_ = std::move(handler);
}
}
