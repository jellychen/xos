/**
 * @file windows.h
 * @brief Coordinate native hosts without sharing document state or history.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_AIO_WINDOWS_H
#define APP_SR3D_COMPONENTS_ACT_AIO_WINDOWS_H

#include "c.h"
#include "../../module/tabs/v.h"

namespace XOS::Sr3d::Detail {
class AioWindows final {
public:

    [[nodiscard]] bool Run(UI::Application& app, const UI::WindowOptions& options);

private:

    /**
     * @brief Compositor-routed pointer position for desktops without global coordinates.
     */
    struct SurfaceDrop {
        TabId                        id_;
        UI::Window::SurfaceDragPhase phase_;
        std::weak_ptr<UI::Window>    target_;
        SkPoint                      point_;
    };

    struct Frame {
        std::shared_ptr<UI::ElementGroup>           root_ = std::make_shared<UI::ElementGroup>();
        std::shared_ptr<UI::ElementHost>            host_;
        std::shared_ptr<WindowEvents>               events_;
        std::shared_ptr<TabsView>                   tabs_;
        std::vector<std::unique_ptr<AioController>> pages_;
        AioController*                              current_{};
        bool                                        closing_{};
        Subscriber::Subscription                    requests_, actions_, drag_, surface_;

        [[nodiscard]] std::shared_ptr<UI::Window> Window() const {
            return host_->GetWindow();
        }

        [[nodiscard]] int Index(TabId id) const;
        void              Reorder(int from, int to);
    };

    using Owner = std::shared_ptr<Frame>;
    UI::Application*   app_{};
    UI::WindowOptions  options_;
    std::vector<Owner> frames_;
    TabId              next_{};
    int                untitled_{};
    bool               failed_{};

    /**
     * @brief Preserve the original order and active page until release, even through tear-off.
     */
    struct TabGesture {
        TabId                id_{};
        TabId                previous_{};
        int                  index_{};
        std::weak_ptr<Frame> floating_;

        /**
         * @brief A sole tab carries its host. A torn-off tab instead owns a new floating host.
         * @details Preserve the initial desktop origin for Escape and the raised drop
         * target without extending the lifetime of either window.
         */
        std::optional<SkPoint>    home_;
        std::weak_ptr<UI::Window> preview_;
    } gesture_;

    /**
     * @brief Update mounted workspaces without waking inactive documents.
     * @param mode User selection.
     * @param systemDark Native appearance of the notifying window.
     * @param sender Tab already refreshing its own menu, zero for desktop notifications.
     */
    void SetTheme(ThemeMode mode, bool systemDark, TabId sender = 0);

    Owner  CreateFrame(bool floating = false, UI::WindowMetrics source = {});
    void   Create(Frame& frame, bool sample = false);
    Frame* Locate(TabId id);
    void   Present(Frame& frame, bool force = false);
    void   Activate(Frame& frame, AioController* page);
    void   Handle(Frame& frame, const TabIntent& action);
    void   Remove(Frame& frame, int index);
    void   RequestClose(Frame& frame);
    /**
     * @brief Restore the active tab, order and placement after a cancelled press.
     * @param frame Source window for this drag.
     */
    void CancelTransfer(Frame& frame);

    /**
     * @brief Route a captured gesture between the original strip and eligible destinations.
     * @param frame Host where the pointer went down.
     * @param drag Document and pointer sample, or a zero identifier to cancel.
     * @param drop True on final release.
     */
    void Drag(Frame& frame, const TabDrag& drag, bool drop);
    void Transfer(Frame& from, int index, Frame& to, int insert, bool raise = true);

    /**
     * @brief Pass the current drag to a positionless desktop.
     * @param frame Original window retaining the input gesture.
     * @param drag Last captured sample with document identity and grip.
     * @return True if further updates will arrive via the compositor.
     */
    bool HandOff(Frame& frame, const TabDrag& drag);

    /**
     * @brief Route a compositor preview or terminal event back into the window transaction.
     * @param frame Host at the time of the press.
     * @param event Target surface and pointer location.
     */
    void ReceiveDrop(Frame& frame, const SurfaceDrop& event);
};
}
#endif
