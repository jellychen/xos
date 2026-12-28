#pragma once

#include "view/base/element-group.h"

namespace XOS::UI {

/** Ancestor links with a non-interactive current location and optional overflow menu. */
class Breadcrumb final : public ElementGroup {
public:

    Breadcrumb();
    bool SetAttribute(std::string_view name, std::string_view value) override;
    bool SetItems(std::vector<std::string> items);

    [[nodiscard]] std::span<const std::string> GetItems() const noexcept {
        return items_;
    }

    bool SetMaxVisible(std::size_t count);
    void SetOnNavigate(std::function<void(std::size_t)> callback);

private:

    void                                              Rebuild();
    void                                              Navigate(std::size_t index);
    void                                              UpdateColors();
    std::vector<std::string>                          items_;
    std::size_t                                       max_visible_ = 4;
    SkColor                                           ink_         = 0xFF636977;
    SkColor                                           current_     = 0xFF20242D;
    std::shared_ptr<std::function<void(std::size_t)>> navigate_;
};

}
