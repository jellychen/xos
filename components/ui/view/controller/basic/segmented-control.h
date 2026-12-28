#pragma once

#include "view/base/element-group.h"

namespace XOS::UI {

/** Single-choice toolbar control with one keyboard tab stop. */
class SegmentedControl final : public ElementGroup {
public:

    SegmentedControl();
    bool SetAttribute(std::string_view name, std::string_view value) override;
    bool SetItems(std::vector<std::string> items);

    [[nodiscard]] std::span<const std::string> GetItems() const noexcept {
        return items_;
    }

    bool SetSelectedIndex(std::size_t index);

    [[nodiscard]] std::optional<std::size_t> GetSelectedIndex() const noexcept {
        return selected_;
    }

    void SetOnSelectionChanged(std::function<void(std::size_t)> callback);

private:

    class Segment;
    void                                              Refresh(std::size_t index);
    std::vector<std::string>                          items_;
    std::optional<std::size_t>                        selected_;
    SkColor                                           ink_          = 0xFF555C69;
    SkColor                                           accent_       = 0xFF2865E6;
    SkColor                                           selected_ink_ = SK_ColorWHITE;
    std::shared_ptr<std::function<void(std::size_t)>> changed_;
};

}
