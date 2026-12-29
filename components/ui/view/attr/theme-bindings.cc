/**
 * @file theme-bindings.cc
 * @brief Applies new palette values to existing component trees.
 */

#include "theme-bindings.h"

#include "theme.h"
#include "../base/element.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <map>
#include <utility>

namespace XOS::UI {

/**
 * @brief Register a color binding and trim expired entries before growing storage.
 * @param view Component owning the attribute.
 * @param property Attribute name.
 * @param resource Original color reference.
 * @param applied Initial value already installed, when available.
 */
void ThemeBindings::Add(
    const std::shared_ptr<Element>& view,
    std::string_view                property,
    std::string_view                resource,
    std::optional<std::string_view> applied) {
    if (!applying_ && bindings_.size() == bindings_.capacity()) {
        std::erase_if(bindings_, [](const auto& binding) { return binding.view_.expired(); });
    }
    bindings_.push_back(
        {view,
         std::string(property),
         std::string(resource),
         applied ? std::optional(std::string(*applied)) : std::nullopt});
}

/**
 * @brief Resolve all live references before changing colors in the tree.
 * @param theme A palette with the resources used by the layout.
 * @return True when every live color was accepted.
 */
bool ThemeBindings::Apply(const Theme& theme) {
    if (applying_) {
        return false;
    }
    applying_ = true;
    const Common::ScopeExit finish([&]() noexcept { applying_ = false; });
    std::erase_if(bindings_, [](const auto& binding) { return binding.view_.expired(); });
    std::map<std::string, std::string, std::less<>>         palette;
    std::vector<std::pair<std::size_t, const std::string*>> changes;
    for (std::size_t index = 0; index < bindings_.size(); ++index) {
        const auto& binding = bindings_[index];
        auto        found   = palette.find(binding.resource_);
        if (found == palette.end()) {
            auto color = theme.Resolve(binding.resource_);
            if (!color) {
                return false;
            }
            found = palette.emplace(binding.resource_, std::move(*color)).first;
        }
        if (binding.applied_ != found->second) {
            changes.emplace_back(index, &found->second);
        }
    }
    auto next = changes.begin();
    for (; next != changes.end(); ++next) {
        const auto [index, color] = *next;

        /*
         * Copy the property while a setter can grow the live registry.
         */
        if (const auto view = bindings_[index].view_.lock()) {
            const auto property = bindings_[index].property_;
            if (!view->ApplyThemeBinding(property, *color)) {
                break;
            }
        }
    }
    if (next != changes.end()) {
        /*
         * Roll back earlier setters in reverse registration order when their original value is
         * known.
         */
        while (next != changes.begin()) {
            const auto index = (--next)->first;
            const auto old   = bindings_[index].applied_;
            if (const auto view = bindings_[index].view_.lock(); view && old) {
                const auto property = bindings_[index].property_;
                static_cast<void>(view->ApplyThemeBinding(property, *old));
            }
        }
        return false;
    }
    for (const auto& [index, color] : changes) {
        bindings_[index].applied_ = *color;
    }
    return true;
}

}
