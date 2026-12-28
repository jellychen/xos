/**
 * @file v.h
 * @brief Constrain the single-column brush library to an independent scroll view.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BRUSH_RAIL_V_H
#define APP_SR3D_COMPONENTS_MODULE_BRUSH_RAIL_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::UI {
class TextField;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief Constrain the single-column brush library to an independent scroll view.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node BrushRail(const State& state, const Dispatch& send);

class BrushShelf final : public UI::ElementGroup {
public:

    explicit BrushShelf(Dispatch send);
    void Open(const State& state, SkRect canvas, SkPoint pointer);
    void Close();
    bool HandleKey(const UI::KeyEvent& key);
    void Validate(const State& state, SkRect canvas);

private:

    void Filter(std::string query, int group);
    void Refresh();
    void Choose(int id);

    Dispatch                       send_;
    std::shared_ptr<UI::Element>   frame_, list_;
    std::shared_ptr<UI::TextField> search_;
    SkRect                         canvas_{}, card_{};
    std::vector<int>               matches_;
    int                            active_ = 0, group_ = 0, cursor_ = 0;
    bool                           levels_ = false;
};

}

#endif
