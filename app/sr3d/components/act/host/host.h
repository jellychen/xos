/**
 * @file host.h
 * @brief Own modal presentation and restore input after native dismissal.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_HOST_HOST_H
#define APP_SR3D_COMPONENTS_ACT_HOST_HOST_H

#include "../../module/base/base.h"
#include <thread>
#include "app/sr3d/event/action.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Create a shared instance for each native dialog. The window retains it until close.
 */
class Host : public std::enable_shared_from_this<Host> {
public:

    /**
     * @brief Release dialog-specific state on the UI thread.
     */
    virtual ~Host() = default;

    /**
     * @brief Observe palette changes only for the lifetime of this dialog.
     * @param owner Optional document channel, never retained by the observer.
     */
    void ObserveAppearance(const std::shared_ptr<WindowEvents>& owner);
    /**
     * @brief Attach a detached view to a platform modal owned by the caller.
     * @param app Running application.
     * @param options Owner, size and GPU backend.
     * @param route Continuation for opening another window after dismissal.
     */
    std::shared_ptr<UI::ElementHost> Open(
        UI::Application& app, const UI::WindowOptions& options, const Dispatch& route);

protected:

    /**
     * @brief Describe a fresh body using the current model.
     * @param send Weak controller callback.
     * @return One native declaration.
     */
    virtual Node Describe(const Dispatch& send) const = 0;
    /**
     * @brief Process an event from this window.
     * @param command Button intent.
     * @param value Selected option.
     */
    virtual void Handle(Command command, int value) = 0;
    /**
     * @brief Recompose after a discrete model change.
     */
    void Refresh();

    /** @brief Select the editable value once on entry or when validation fails. */
    void FocusInput(Key id) const;
    /** @brief Bind live controls once both the native host and the root exist. */
    virtual void Attached() {}
    /**
     * @brief Dismiss before forwarding a follow-up action.
     * @param command Optional next destination.
     */
    void Close(Command command = Command::DISMISS, int value = 0);
    /**
     * @brief Read an active native field before rebuilding its owner.
     * @param id Input identifier.
     * @return Text, or empty for a retired field.
     */
    [[nodiscard]] std::string Read(Key id) const;

    /**
     * @brief Save a packaged demonstration asset through the native picker.
     * @param filename User-provided base name.
     * @param extension Supported sample extension without a leading dot.
     * @param status Result key owned by the window model for its entire lifetime.
     */
    using Writer = std::function<bool(const std::filesystem::path&)>;
    void SaveOutput(
        const std::string& filename,
        const std::string& extension,
        std::string&       status,
        Writer             writer);
    void SaveSample(const std::string& filename, const std::string& extension, std::string& status);
    /**
     * @brief Borrow the platform-owned host without retaining its content.
     */
    std::weak_ptr<UI::ElementHost> host_;
    /**
     * @brief Borrowed during the event loop, null until attached.
     */
    UI::Application* app_ = nullptr;
    /**
     * @brief Retain the parent and its selected GPU backend for child pickers.
     */
    UI::WindowOptions options_;

private:

    /**
     * @brief Validate a complete tree before replacing visible controls.
     * @param entering Whether to animate first presentation.
     * @return Detached root or null on validation failure.
     */
    [[nodiscard]] std::shared_ptr<UI::Element> Create(bool entering);
    /**
     * @brief Navigation deferred until the parent can receive input.
     */
    std::jthread writer_;
    Command      next_ = Command::DISMISS;
    int          result_ = 0;
    /**
     * @brief Independent channel and lifetime token for this form.
     */
    std::shared_ptr<WindowEvents> events_;
    Subscriber::Subscription      commands_;
    /**
     * @brief Remove the weak palette listener before its owner is released.
     */
    Subscriber::Subscription      appearance_;
};

}

#endif
