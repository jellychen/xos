/**
 * @file v.h
 * @brief Scrub the azimuth directly on the environment photograph.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_PANORAMA_DRAG_V_H
#define APP_SR3D_COMPONENTS_MODULE_PANORAMA_DRAG_V_H
#include "../base/base.h"
#include "app/sr3d/event/window.h"
#include "app/sr3d/model/lighting.h"

namespace XOS::Sr3d::Detail {

/** @brief A single capture spanning live drafts, cancellation and one history commit. */
class PanoramaDrag final : public UI::Element {
public:

    PanoramaDrag(const Lighting& rig, const Dispatch& send, bool animate);
    /** @brief Bind only after the owning layout and the hint label are mounted. */
    void Connect(UI::ElementGroup& root, const std::shared_ptr<WindowEvents>& events);

private:

    using Clock = UI::Window::Clock;
    bool OnPointer(const UI::PointerEvent& event) override;
    void OnPointerLeave() noexcept override;
    void OnFocusChanged(bool focused) override;
    bool OnKeyInput(const UI::KeyEvent& key) override;
    bool OnTextInput(const UI::TextInputEvent& event) override;
    bool OnFrame(Clock::time_point now) override;
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    void Reveal(bool show);
    void Preview(int rotation);
    void Cancel();
    void Turn(int rotation);

    Lighting                    rig_;
    Dispatch                    send_;
    std::weak_ptr<WindowEvents> events_;
    std::weak_ptr<UI::Element>  hint_;
    std::weak_ptr<UI::Element>  caption_;
    Clock::time_point           start_{};
    SkPoint                     down_{};
    int                         angle_      = 0;
    float                       from_       = 0;
    float                       visibility_ = 0;
    bool                        animate_    = false;
    bool                        revealed_   = false;
    bool                        pressed_    = false;
    bool                        dragging_   = false;
};
}
#endif
