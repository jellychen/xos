/**
 * @file v.h
 * @brief The window-wide tab strip, drag feedback, inline editor and overflow list.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TABS_V_H
#define APP_SR3D_COMPONENTS_MODULE_TABS_V_H

#include "../base/base.h"
#include "app/sr3d/event/tabs.h"
#include "app/sr3d/event/window.h"
#include "components/ui/view/controller/basic/text-field.h"
#include "layout.h"

namespace XOS::Sr3d::Detail {

/** @brief The strip owns transient UI only. Documents live outside this module. */
class TabsView final : public UI::ElementGroup {
public:

    TabsView(const std::shared_ptr<UI::Window>& window, std::shared_ptr<WindowEvents> events);
    void Present(TabList list, bool force = false);
    void ShowList(bool canTransfer);
    void Hover(UI::Window::PointerPhase phase, const UI::PointerEvent& event);
    void Confirm(TabId id);
    void Dismiss();
    void Rename(TabId id);
    /**
     * @brief Show a local sort or reserve a slot for an arriving document.
     * @param x Pointer in receiver coordinates, or empty to clear feedback.
     * @param incoming Title from the sending strip for cross-window previews only.
     */
    void MarkDrop(std::optional<float> x, Key incoming = {});

    /**
     * @brief Borrow the displayed title without sharing a viewport image across hosts.
     * @param id Stable document identifier.
     * @return Title valid until the strip receives another document list.
     */
    [[nodiscard]] Key Title(TabId id) const;
    void              CancelDrag(bool restore = true);
    /**
     * @brief Resolve a live drag against the layout captured on press.
     * @param x Logical pointer coordinate.
     * @param id Stable document identifier.
     * @param previous Most recently applied document index.
     * @return Destination index, or -1 after removal.
     */
    [[nodiscard]] int SortIndex(float x, TabId id, int previous) const;
    void              Settle(float x);
    bool              Shortcut(const UI::KeyEvent& key, bool reserveNumber = false);

    [[nodiscard]] bool Confirming() const {
        return confirm_ != 0;
    }

    /**
     * @brief Resolve cross-window insertion using the same boundary on preview and release.
     * @param x Pointer position in the receiver.
     * @return Destination index after the preview's reverse tolerance.
     */
    [[nodiscard]] int IncomingSlot(float x) const {
        return layout_.IncomingSlot(x, incoming_.value_or(-1));
    }

    /**
     * @brief Allow a small downward drift while tracking an existing drop.
     * @param y Pointer position relative to the top of the client.
     * @return True while the receiving strip owns the pointer.
     */
    [[nodiscard]] bool AcceptsDrop(float y) const {
        return y >= 0 && y < kTabHeight + (incoming_ ? 6 : 0);
    }

    [[nodiscard]] int Insertion(float x) const {
        return layout_.Insertion(x);
    }

private:

    using Clock = std::chrono::steady_clock;
    using Kind  = TabIntent::Kind;
    std::weak_ptr<UI::Window>      window_;
    std::shared_ptr<WindowEvents>  events_;
    std::shared_ptr<UI::Element>   strip_, overlay_, active_card_;
    std::shared_ptr<UI::TextField> editor_;
    bool                           animate_{}, client_{}, dragging_{};
    TabList                        list_;
    TabLayout                      layout_;
    float                          width_{}, inset_{}, wheel_{};
    TabId                          hovered_{};
    std::shared_ptr<UI::Element>   tooltip_;
    void                           HideTip();
    void                           RevealTip();
    TabId                          pressed_{}, previous_{}, editing_{}, confirm_{};
    Clock::time_point              click_{}, scroll_{};
    SkPoint                        down_{};

    /**
     * @brief Let the compositor own a window move when no desktop origin is available.
     * @param id Stable identifier of the only page.
     * @param point Press location in strip points.
     * @return True if the compositor or rename action owns the gesture.
     */
    bool BeginCompositorMove(TabId id, SkPoint point);

    std::optional<int> marker_, incoming_, preview_origin_;
    std::string        incoming_title_;
    /**
     * @brief Sample each card before replacing a moving row.
     * @param before Source document order.
     * @param old Original layout without any preview.
     * @param display Final layout including a possible incoming page.
     * @return Remaining offsets in new document order followed by the new-tab control.
     */
    [[nodiscard]] std::vector<float>
    MotionOffsets(const TabList& before, TabLayout old, TabLayout display) const;
    /**
     * @brief Finish interrupted motion from the sampled frame.
     * @param offsets Remaining distances in logical points.
     */
    void SettleRow(const std::vector<float>& offsets);
    /**
     * @brief Animate a tab or control from its current position, respecting reduced motion.
     * @param id Identifier of the visual group.
     * @param dx Target translation relative to that group's layout position.
     * @param travel Limit the animated tail after skipping slots, or zero for full travel.
     */
    void Slide(Key id, float dx, float travel = 0);
    /**
     * @brief Retarget the existing preview and move only the newly crossed tabs.
     * @param slot Destination in the unmodified strip.
     */
    void MovePreview(int slot);
    /**
     * @brief Move neighbours into their projected positions without changing document ownership.
     * @param slot Destination boundary, or empty on leaving the strip.
     * @param title Display name of the arriving page.
     */
    void               Preview(std::optional<int> slot, Key title);
    float              grab_{};
    void               ShiftCards(std::optional<int> next);
    std::vector<TabId> matches_;
    int                match_{};
    void               OnLayout() override;
    void               OnDraw(SkCanvas& canvas, const SkRect& rect) override;
    bool               OnPointer(const UI::PointerEvent& event) override;
    void               Compose(const TabList& before, TabLayout old);
    void               Step(int direction);
    void               Filter(std::string query);
    void               Commit(bool accept);
    void               Display(Node node);
    int                Index(TabId id) const;
};
}
#endif
