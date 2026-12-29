/**
 * @file toast.h
 * @brief Display and dismiss temporary in-window messages without taking focus.
 */

#ifndef XOS_UI_VIEW_X_TOAST_H
#define XOS_UI_VIEW_X_TOAST_H

#include "../base/element-group.h"

#include <chrono>

namespace XOS::UI {

/**
 * @brief Text, progress and actions copied into a transient notification.
 */
struct ToastOptions {
    /**
     * @brief Main notification heading.
     */
    std::string title_;

    /**
     * @brief Optional detail displayed below the heading.
     */
    std::string message_;

    /**
     * @brief Auxiliary text displayed alongside the message.
     */
    std::string meta_;

    /**
     * @brief Semantic presentation used to choose the status icon and accent.
     */
    enum class Kind {
        /**
         * @brief Info kind for the toast.
         */
        INFO,

        /**
         * @brief Success kind for the toast.
         */
        SUCCESS,

        /**
         * @brief Backup kind for the toast.
         */
        BACKUP,

        /**
         * @brief Invite kind for the toast.
         */
        INVITE
    } kind_ = Kind::INFO;

    /**
     * @brief Optional completion fraction between zero and one.
     */
    std::optional<float> progress_;

    /**
     * @brief Text for the primary action, empty to omit it.
     */
    std::string action_;

    /**
     * @brief Text for the alternate action, empty to omit it.
     */
    std::string secondary_;

    /**
     * @brief Zero pins the card. Unspecified keeps interactive cards and progress visible.
     */
    std::optional<std::chrono::milliseconds> duration_;
};

/**
 * @brief In-app notification. Declarative cards stay inline until dismissed.
 */
class Toast final : public ElementGroup {
public:

    /**
     * @brief Reason reported to the completion callback when the UI is dismissed.
     */
    enum class Result {
        /**
         * @brief The surface was dismissed without selecting an action.
         */
        CLOSED,

        /**
         * @brief The user chose the main action.
         */
        PRIMARY,

        /**
         * @brief The user chose the alternate action.
         */
        SECONDARY,

        /**
         * @brief The configured time limit elapsed.
         */
        TIMEOUT,

        /**
         * @brief A newer request superseded the active one.
         */
        REPLACED
    };
    using Callback = std::function<void(Result)>;

    /**
     * @brief Initialize the toast.
     */
    Toast();

    /**
     * @brief Attach a transient notification to the owner window.
     * @param owner Owner associated with the operation.
     * @param options Configuration for this request.
     * @param callback Handler for subsequent notifications.
     * @return Shared toast attached to the owner, or null if it cannot be shown.
     */
    static std::shared_ptr<Toast>
    Show(Element& owner, ToastOptions options, Callback callback = {});

    /**
     * @brief Attach a transient notification to the owner window.
     * @param owner Owner associated with the operation.
     * @param title User-visible title.
     * @return Shared toast attached to the owner, or null if it cannot be shown.
     */
    static std::shared_ptr<Toast> Show(Element& owner, std::string_view title);

    /**
     * @brief Apply a declarative property or delegate an inherited attribute to the base view.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @return True if the property was recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Update the progress.
     * @param value Progress to apply.
     * @return True if the change to progress was accepted.
     */
    bool SetProgress(std::optional<float> value);

    /**
     * @brief Read the options.
     * @return The current options.
     */
    [[nodiscard]] const ToastOptions& GetOptions() const noexcept {
        return options_;
    }

    /**
     * @brief Request dismissal of the active transient message.
     */
    void Dismiss();

protected:

    /**
     * @brief Advance pending work at the host frame timestamp.
     * @param timestamp Frame timestamp supplied by the host.
     * @return True when another animation frame is needed.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Apply the interaction state for a pointer entering the view.
     */
    void OnPointerEnter() noexcept override;

    /**
     * @brief Clear transient hover feedback when the pointer leaves.
     */
    void OnPointerLeave() noexcept override;

private:

    struct Content;

    /**
     * @brief Update the notification surface for the active appearance.
     * @param appearance Active system or application appearance.
     */
    void ApplySurface(WindowAppearance appearance);

    /**
     * @brief Refresh the visible card using its current appearance.
     */
    void Refresh();

    /**
     * @brief Remove the toast and complete its dismissal callback.
     * @param result Receives the result of the operation.
     */
    void Finish(Result result);

    /**
     * @brief Update the duration.
     * @param duration Duration for duration.
     */
    void SetDuration(std::chrono::milliseconds duration);

    /**
     * @brief Owned copy of the notification settings.
     */
    ToastOptions options_;

    /**
     * @brief Child controls and drawing resources retained while the card is visible.
     */
    std::shared_ptr<Content> content_;

    /**
     * @brief Completion handler receiving the final dismissal reason.
     */
    Callback callback_;

    /**
     * @brief Deadline for automatic dismissal when the card is timed.
     */
    Window::Clock::time_point expiry_{};

    /**
     * @brief Whether automatic dismissal is temporarily suspended.
     */
    Window::Clock::time_point paused_{};

    /**
     * @brief Prevents delivering the dismissal result more than once.
     */
    bool finished_ = false;
};

}

#endif  // XOS_UI_VIEW_X_TOAST_H
