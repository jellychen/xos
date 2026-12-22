/**
 * @file window-handle.h
 * @brief Declares a script handle scoped to one open native window.
 */

#ifndef COMPONENTS_UI_SCRIPTER_WINDOW_HANDLE_H
#define COMPONENTS_UI_SCRIPTER_WINDOW_HANDLE_H

#include "context.h"
#include "../backend/window.h"

namespace XOS::UI::Scripter::Detail {

/**
 * @brief Weak link to one session. A retained handle cannot operate on a later window.
 */
struct WindowHandle {
    /**
     * @brief Registry checked on every call, including after reentrant closure.
     */
    WeakContext context_;

    /**
     * @brief Resolve the live window and pin it during a native operation.
     * @return Shared native window for this call.
     * @throws std::runtime_error If the session or window has ended.
     */
    [[nodiscard]] std::shared_ptr<Window> Require() const;

    /**
     * @brief Forward an allowlisted method after checking window ownership.
     * @param args Interpreter-converted arguments.
     * @return Native result, including platform-specific refusal.
     */
    template <class T, auto Method, class... Args>
    auto Invoke(Args... args) const {
        auto window = Require();
        return (window.get()->*Method)(args...);
    }

    /**
     * @brief Check for closure without dereferencing a stale native window.
     * @return True after a close request is accepted or the session expires.
     */
    [[nodiscard]] bool IsClosed() const;

    /**
     * @brief Read the current document after any successful remount.
     * @return Shared element wrapper.
     */
    [[nodiscard]] NodeRef Root() const;

    /**
     * @brief Snapshot physical and logical client dimensions.
     * @return Window metrics including refresh rate and drawable state.
     */
    [[nodiscard]] Value Metrics() const;

    /**
     * @brief Request placement in the current monitor work area.
     * @param anchor One of nine named locations.
     * @return Whether the backend accepted placement.
     */
    bool Place(std::string_view anchor);

    /**
     * @brief Inspect window policy before enabling a caption command.
     * @param action Named native frame action.
     * @return Whether the requested action is permitted.
     */
    [[nodiscard]] bool Allows(std::string_view action) const;

    /**
     * @brief Execute a caption command through native policy.
     * @param action Named native frame action.
     * @return Whether the platform accepted the request.
     */
    bool Perform(std::string_view action);

    /**
     * @brief Query the configured rendering preference.
     * @return CPU or GPU mode, independent of fallback.
     */
    [[nodiscard]] std::string RenderModeName() const;

    /**
     * @brief Read the role resolved by the native window factory.
     * @return The portable role name, normal or tool.
     */
    [[nodiscard]] std::string RoleName() const;
};

}

#endif
