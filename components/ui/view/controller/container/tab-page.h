/**
 * @file tab-page.h
 * @brief Declares the titled content of a tab.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TAB_PAGE_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TAB_PAGE_H

#include "../../base/element-group.h"

namespace XOS::UI {

/**
 * @brief Carries a tab caption and hosts the controls of one tab.
 */
class TabPage final : public ElementGroup {
public:

    /**
     * @brief Apply a tab title or inherited container attribute.
     * @param name Declarative attribute name.
     * @param value New attribute value.
     * @return True when the property was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Inspect the visible tab caption.
     * @return Borrowed current title.
     */
    [[nodiscard]] std::string_view GetTitle() const noexcept;

private:

    /**
     * @brief Title displayed for this page in the tab selector.
     */
    std::string title_;
};

}

#endif
