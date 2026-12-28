/** @file rig-sheet.h
 * @brief The action view of the document timeline. Selection and zoom outlive inspector rebuilds.
 */
#ifndef APP_SR3D_TIMELINE_RIG_SHEET_H
#define APP_SR3D_TIMELINE_RIG_SHEET_H
#include "app/sr3d/model/rig-view.h"
#include "app/sr3d/event/window.h"
#include "components/ui/view/base/element.h"
#include <set>
#include <chrono>

namespace XOS::Sr3d::Detail {
class RigSheet {
public:

    explicit RigSheet(std::weak_ptr<WindowEvents> bus) : bus_(std::move(bus)) {
    }

    void  Sync(std::shared_ptr<const RigView> rig);
    void  Draw(SkCanvas& canvas, SkRect area);
    void  Pointer(const UI::PointerEvent& event);
    bool  Key(const UI::KeyEvent& event);
    bool  Selection(RigOp operation);
    float Height(float limit) const;

    bool Modal() const {
        return modal_;
    }

private:

    enum class Drag {
        NONE,
        SEEK,
        BOX,
        PAN,
        MOVE,
        CURVE,
        STRIP,
        RANGE
    };
    using Id = std::pair<int, int>;
    void        Send(RigRequest request);
    void        Window(float left, float span);
    void        Edit(RigOp op, int shift, int at);
    int         Time(float x) const;
    float       X(int f) const;
    int         Lane(float y) const;
    void        Cancel();
    int         Destination(int frame) const;
    void        FinishMove();
    void        MoveCurve(bool precise = false);
    void        FinishCurve();
    void        MoveStrip();
    void        FinishStrip();
    int         curve_axis_ = -1;
    bool        CurvePointer(const UI::PointerEvent& e);
    void        DrawCurves(SkCanvas& c);
    void        FitCurves();
    float       Y(double value) const;
    bool        modal_ = false, scaling_ = false;
    int         pivot_  = 0;
    double      factor_ = 1;
    std::string number_;
    int         channel_ = 3, knot_ = -1, handle_ = 0;
    double      low_ = -1, high_ = 1;
    RigKnot     preview_;
    RigStrip    strip_;
    bool        StripPointer(const UI::PointerEvent& e);

    bool curve_changed_ = false;

    bool                           Conflict(int shift, bool copy) const;
    std::weak_ptr<WindowEvents>    bus_;
    std::shared_ptr<const RigView> rig_;
    std::set<Id>                   chosen_, initial_;
    float                  width_ = 1, height_ = 1, left_ = 0, span_ = 1, scroll_ = 0, origin_ = 0;
    float                  label_ = 130;
    SkPoint                down_{}, cursor_{};
    int                    anchor_ = 0, delta_ = 0, pending_ = -1;
    Drag                   drag_      = Drag::NONE;
    bool                   duplicate_ = false, blocked_ = false, reveal_ = false;
    static constexpr float header = 0, ruler = 24, row = 23, pad = 16;
    float                  lanes = ruler;
    std::vector<int>       summary_, rows_;
    std::chrono::steady_clock::time_point last_click_{};
    int                                   last_strip_ = -1;
    SkPoint                               last_point_{};
    float                                 saved_left_ = 0, saved_span_ = 0;
};
}
#endif
