/**
 * @file alert.h
 * @brief Declares asynchronous owner-modal desktop alerts.
 */

#ifndef NXR_UI_VIEW_X_ALERT_H
#define NXR_UI_VIEW_X_ALERT_H

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace XOS::UI {
class Application;
class Window;

/**
 * @brief Selects the status symbol and destructive action policy.
 */
enum class AlertKind {
    /**
     * @brief General information.
     */
    INFO,

    /**
     * @brief Successful completion.
     */
    SUCCESS,

    /**
     * @brief A choice requiring attention.
     */
    WARNING,

    /**
     * @brief An irreversible action. Focus defaults to cancel.
     */
    DANGER
};

/**
 * @brief Content copied into a native modal window before Show returns.
 */
struct AlertOptions {
    /**
     * @brief Semantic status and default action policy.
     */
    AlertKind kind_ = AlertKind::INFO;

    /**
     * @brief Required plain UTF-8 heading.
     */
    std::string title_;

    /**
     * @brief Optional wrapping body, displayed below the heading.
     */
    std::string message_;

    /**
     * @brief Primary caption. Empty selects a localized default.
     */
    std::string primary_;

    /**
     * @brief Optional cancel caption. Danger always supplies a cancel action.
     */
    std::string cancel_;

    /**
     * @brief Optional leading text action, for example discarding an edit.
     */
    std::string alternative_;

    /**
     * @brief Optional appearance override, otherwise inherit the owner preference.
     */
    std::optional<bool> dark_;
};

/**
 * @brief Creates an application-owned modal without a nested event loop.
 */
class Alert final {
public:

    /**
     * @brief A single terminal decision delivered after owner input is restored.
     */
    enum class Result {
        /**
         * @brief The primary action was explicitly selected.
         */
        PRIMARY,

        /**
         * @brief Cancel, Escape or window dismissal.
         */
        CANCEL,

        /**
         * @brief The optional leading action was selected.
         */
        ALTERNATIVE
    };

    /**
     * @brief Called once on normal dismissal, omitted during application teardown.
     */
    using Completion = std::function<void(Result)>;

    /**
     * @brief Show a compact one-button notification.
     * @param app Desktop application on its UI thread.
     * @param owner Live parent in this application.
     * @param title Nonempty UTF-8 notification.
     * @param completed Optional decision receiver.
     * @return Modal window or null on failure.
     */
    static std::shared_ptr<Window> Show(
        Application&                   app,
        const std::shared_ptr<Window>& owner,
        std::string                    title,
        Completion                     completed = {});

    /**
     * @brief Show a themed alert and block input to its owner until dismissal.
     * @param app Desktop application on its UI thread.
     * @param owner Live, unblocked parent in this application.
     * @param options Content and action captions borrowed during construction.
     * @param completed Optional decision receiver.
     * @return Modal window or null on failure.
     */
    static std::shared_ptr<Window> Show(
        Application&                   app,
        const std::shared_ptr<Window>& owner,
        const AlertOptions&            options,
        Completion                     completed = {});
};
}
#endif
