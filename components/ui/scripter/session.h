/**
 * @file session.h
 * @brief Exposes explicit lifetime management for JavaScript UI bindings.
 */

#ifndef COMPONENTS_UI_SCRIPTER_SESSION_H
#define COMPONENTS_UI_SCRIPTER_SESSION_H

#include "../../interpreter/interpreter.h"

#include <filesystem>
#include <memory>
#include <functional>

namespace XOS::UI {
class Application;
class Element;
class ViewFactory;

namespace Scripter {
namespace Detail {
struct Context;
}

/**
 * @brief Owns one UI registration on the interpreter thread. Destroy before the engine.
 */
class Session final {
public:

    /**
     * @brief Install UI bindings once in a fresh interpreter context.
     * @param engine Borrowed UI-thread engine that must outlive this session.
     * @param application Optional borrowed desktop application, required for UI.OpenWindow.
     * @throws std::exception If the interpreter cannot register the bindings.
     */
    explicit Session(Interpreter::Interpreter& engine, Application* application = nullptr);

    /**
     * @brief Disconnect callbacks and close the owned window before engine teardown.
     */
    ~Session();

    /**
     * @brief Prevent copying the session registration.
     * @param other Context owner that cannot be copied.
     */
    Session(const Session& other) = delete;

    /**
     * @brief Prevent replacing a session by copy assignment.
     * @param other Context owner that cannot be copied.
     */
    Session& operator=(const Session& other) = delete;

    /**
     * @brief Access constructors shared by XML and script-created elements.
     * @return The registry owned by this session.
     */
    [[nodiscard]] ViewFactory& Factory();

    /**
     * @brief Resolve relative component assets for subsequent script and XML builds.
     * @param directory Base directory to retain. Empty uses the working directory.
     */
    void SetResourceDirectory(std::filesystem::path directory);

    /**
     * @brief Inspect the current document.
     * @return Shared root or null before mounting and after window closure.
     */
    [[nodiscard]] std::shared_ptr<Element> Root() const;

    /**
     * @brief Replace the current content after checking the candidate root.
     * @param root Shared top-level element to retain.
     * @throws std::exception If the root is null, parented or rejected by the host.
     */
    void Mount(std::shared_ptr<Element> root);

    /**
     * @brief Publish a native element using its existing wrapper when possible.
     * @param name Unused global name in the current context.
     * @param element Shared element, or null to publish JavaScript null.
     * @throws std::exception If the interpreter rejects the binding.
     */
    void Expose(std::string_view name, const std::shared_ptr<Element>& element);

    /**
     * @brief Recover a shared element after checking context ownership.
     * @param object Script handle belonging to this session.
     * @return The original native element.
     * @throws std::exception If the handle is foreign, invalid or disposed.
     */
    [[nodiscard]] std::shared_ptr<Element> Resolve(const Interpreter::Object& object) const;

    /**
     * @brief Replace the event error sink on the UI thread.
     * @param handler Owned receiver of a borrowed message, or empty to ignore errors.
     */
    void OnError(std::function<void(std::string_view)> handler);

private:

    /**
     * @brief Interpreter borrowed from the caller on the UI thread.
     */
    Interpreter::Interpreter& engine_;

    /**
     * @brief Session-local registry and listener lifetime owner.
     */
    std::shared_ptr<Detail::Context> context_;
};
}
}

#endif
