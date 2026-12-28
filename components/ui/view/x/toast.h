#pragma once

#include "view/base/element-group.h"

#include <chrono>

namespace XOS::UI {

struct ToastOptions {
    std::string title_;
    std::string message_;
    std::string meta_;
    enum class Kind {
        INFO,
        SUCCESS,
        BACKUP,
        INVITE
    } kind_ = Kind::INFO;
    std::optional<float> progress_;
    std::string          action_;
    std::string          secondary_;
    /** Zero pins the card. Unspecified keeps interactive cards and progress visible. */
    std::optional<std::chrono::milliseconds> duration_;
};

/** In-app notification. Declarative cards stay inline until dismissed. */
class Toast final : public ElementGroup {
public:

    enum class Result {
        CLOSED,
        PRIMARY,
        SECONDARY,
        TIMEOUT,
        REPLACED
    };
    using Callback = std::function<void(Result)>;

    Toast();
    static std::shared_ptr<Toast>
    Show(Element& owner, ToastOptions options, Callback callback = {});
    static std::shared_ptr<Toast> Show(Element& owner, std::string_view title);
    bool SetAttribute(std::string_view name, std::string_view value) override;
    bool SetProgress(std::optional<float> value);

    [[nodiscard]] const ToastOptions& GetOptions() const noexcept {
        return options_;
    }

    void Dismiss();

protected:

    bool OnFrame(Window::Clock::time_point timestamp) override;
    void OnPointerEnter() noexcept override;
    void OnPointerLeave() noexcept override;

private:

    struct Content;
    void                      ApplySurface(WindowAppearance appearance);
    void                      Refresh();
    void                      Finish(Result result);
    void                      SetDuration(std::chrono::milliseconds duration);
    ToastOptions              options_;
    std::shared_ptr<Content>  content_;
    Callback                  callback_;
    Window::Clock::time_point expiry_{};
    Window::Clock::time_point paused_{};
    bool                      finished_ = false;
};

}
