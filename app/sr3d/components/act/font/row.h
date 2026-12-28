/**
 * @file row.h
 * @brief Reusable virtual row with a pre-shaped font name.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_ROW_H
#define APP_SR3D_COMPONENTS_ACT_FONT_ROW_H

#include "sample.h"
#include "components/ui/view/base/element-group.h"
#include "components/ui/view/controller/basic/label.h"

namespace XOS::Sr3d::Detail {

class FontRow final : public UI::ElementGroup {
public:

    static constexpr float kHeight    = 29;
    static constexpr float kNameWidth = 176;
    explicit FontRow(std::function<void(std::size_t)> activate);
    /** @brief Discard the old name before a reused row becomes visible. */
    void Bind(std::size_t index, const FontFamily& family, bool selected, const FontSample* sample);

protected:

    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
    bool OnPointer(const UI::PointerEvent& event) override;

private:

    std::function<void(std::size_t)> activate_;
    std::shared_ptr<UI::Label>       fallback_ = std::make_shared<UI::Label>();
    std::shared_ptr<UI::Label>       count_    = std::make_shared<UI::Label>();
    sk_sp<SkPicture>                 picture_;
    float                            width_    = 0;
    std::size_t                      index_    = 0;
    bool                             pressed_  = false;
    bool                             selected_ = false;
};

}

#endif
