#include "breadcrumb.h"

#include "button.h"
#include "choice-items.h"
#include "view/attr/attributes.h"
#include "view/x/menu-window.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::UI {

namespace {
class PathLink final : public Button {
public:
    explicit PathLink(std::string_view title) : Button(title) {
        SetBorderless();
        SetDesktopTransition();
        SetAttribute("focus-ring-color", "#4387F6");
    }

    void OpenPath(std::vector<MenuItem> items) {
        const auto style = MenuStyle::FromAppearance(GetWindowAppearance());
        static_cast<void>(MenuWindow::Open(
            *this, std::move(items), {}, style, {.select_first_ = !HasPointerFocus()}));
    }
};
}

Breadcrumb::Breadcrumb() {
    SetAttribute("flex-direction", "row");
    SetAttribute("align-items", "center");
    SetAttribute("gap", "2");
    SetAttribute("min-height", "32");
}

bool Breadcrumb::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "items") {
        return Detail::ApplyChoiceItems(*this, value);
    }
    if (name == "max-visible") {
        if (value.empty()) {
            return false;
        }
        std::size_t count  = 0;
        const auto  end    = value.data() + value.size();
        const auto  parsed = std::from_chars(value.data(), end, count);
        return parsed.ec == std::errc{} && parsed.ptr == end && SetMaxVisible(count);
    }
    if (name != "text-color" && name != "current-color") {
        return ElementGroup::SetAttribute(name, value);
    }
    const auto color = Detail::ParseColor(value);
    if (!color) {
        return false;
    }
    auto& field = name == "text-color" ? ink_ : current_;
    if (std::exchange(field, *color) != *color) {
        UpdateColors();
    }
    return true;
}

bool Breadcrumb::SetMaxVisible(std::size_t count) {
    if (count < 3) {
        return false;
    }
    if (std::exchange(max_visible_, count) != count) {
        Rebuild();
    }
    return true;
}

bool Breadcrumb::SetItems(std::vector<std::string> items) {
    if (items == items_) {
        return true;
    }
    if (std::ranges::any_of(items, &std::string::empty)) {
        return false;
    }
    items_ = std::move(items);
    Rebuild();
    return true;
}

void Breadcrumb::SetOnNavigate(std::function<void(std::size_t)> callback) {
    navigate_ = callback ? std::make_shared<decltype(callback)>(std::move(callback)) : nullptr;
}

void Breadcrumb::Navigate(std::size_t index) {
    if (items_.empty() || index >= items_.size() - 1 || !IsEnabled()) {
        return;
    }
    const auto handler = navigate_;
    if (HasEventSubscriber("navigate") && !EmitEvent("navigate", std::to_string(index))) {
        return;
    }
    if (handler) {
        (*handler)(index);
    }
}

void Breadcrumb::UpdateColors() {
    const auto children = GetChildren();
    for (const auto& child : children) {
        if (auto* label = dynamic_cast<Label*>(child.get())) {
            label->SetTextColor(child == children.back() ? current_ : ink_);
        }
    }
}

void Breadcrumb::Rebuild() {
    while (!GetChildren().empty()) {
        static_cast<void>(RemoveChild(*GetChildren().back()));
    }
    const auto count = items_.size();
    const auto tail  = count > max_visible_ ? count - max_visible_ + 2 : 1;
    for (std::size_t i = 0; i < count;) {
        if (i) {
            auto sep = std::make_shared<Label>("›");
            sep->SetFontSize(16);
            sep->SetOpacity(.62f);
            AddChild(std::move(sep));
        }
        const bool             overflow = i == 1 && tail > 1;
        std::shared_ptr<Label> label;
        if (i == count - 1) {
            label = std::make_shared<Label>(items_[i]);
            label->SetAttribute("font-weight", "600");
        } else {
            auto link = std::make_shared<PathLink>(overflow ? "…" : items_[i]);
            if (overflow) {
                const auto zh = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
                link->SetAttribute("accessibility-label", zh ? "更多位置" : "More locations");
                link->SetTooltip(zh ? "显示完整路径" : "Show full path");
            }
            // Resolve the current parent from the link. A menu can outlive its path.
            link->SetOnClick([weak = std::weak_ptr(link), i, overflow, tail] {
                const auto button = weak.lock();
                if (!button) {
                    return;
                }
                auto* path = dynamic_cast<Breadcrumb*>(button->GetParent());
                if (!path) {
                    return;
                }
                if (!overflow) {
                    return path->Navigate(i);
                }
                std::vector<MenuItem> rows;
                for (std::size_t j = 1; j < tail && j < path->items_.size(); ++j) {
                    rows.push_back({.text_ = path->items_[j], .on_select_ = [weak, j] {
                                        if (const auto link = weak.lock()) {
                                            if (auto* owner =
                                                    dynamic_cast<Breadcrumb*>(link->GetParent())) {
                                                owner->Navigate(j);
                                            }
                                        }
                                    }});
                }
                button->OpenPath(std::move(rows));
            });
            label = std::move(link);
        }
        label->SetAttribute("padding-horizontal", "7");
        label->SetAttribute("text-overflow", "ellipsis");
        label->SetAttribute("flex-shrink", overflow ? "0" : "1");
        label->SetAttribute("min-width", "0");
        label->SetFontSize(13);
        AddChild(std::move(label));
        i = overflow ? tail : i + 1;
    }
    UpdateColors();
}

}
