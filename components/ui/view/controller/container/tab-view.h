/**
 * @file tab-view.h
 * @brief Declares a Skia tab selector and Yoga page container.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TAB_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TAB_VIEW_H

#include "../../base/element-group.h"

namespace XOS::UI {

class TabPage;

/**
 * @brief Hosts titled TabPage children and keeps the selected page in the layout.
 */
class TabView final : public ElementGroup {
public:

    /**
     * @brief Construct a tab view with a horizontal selector.
     */
    TabView();

    /**
     * @brief Release the selector strip and pages.
     */
    ~TabView() override;

    /**
     * @brief Apply selected-index and other declarative layout attributes.
     * @param name Declarative property name.
     * @param value Property value.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Insert a titled page in the tab sequence.
     * @param index Requested logical page index.
     * @param child Detached TabPage.
     * @return True if the page was accepted.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Reorder two page positions and retain the selection by identity.
     * @param from Current page index.
     * @param to Destination page index.
     * @return True when both indices are valid.
     */
    bool MoveChild(std::size_t from, std::size_t to) override;

    /**
     * @brief Remove a page and its generated tab selector.
     * @param child Direct TabPage child to detach.
     * @return The detached page or null.
     */
    [[nodiscard]] std::shared_ptr<Element> RemoveChild(const Element& child) override;

    /**
     * @brief Select a tab by page index.
     * @param index Zero-based page position.
     * @return True for a valid page index.
     */
    bool Select(std::size_t index);

    /**
     * @brief Read the selected page index.
     * @return Zero-based index, or no value if there are no pages.
     */
    [[nodiscard]] std::optional<std::size_t> GetSelectedIndex() const noexcept;

private:

    /**
     * @brief Refresh the selector and apply page visibility.
     */
    void RefreshSelection();

    /**
     * @brief Publish the current page index once after a committed selection change.
     */
    void NotifySelectionChanged();

    /**
     * @brief Generated horizontal selector retained as the first child.
     */
    std::shared_ptr<ElementGroup> bar_;

    /**
     * @brief Page index chosen by XML or an application gesture.
     */
    std::size_t selected_ = 0;

    /**
     * @brief Generated selector panel fill.
     */
    SkColor tab_track_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Selected tab's raised fill.
     */
    std::string tab_color_ = "#285BC2";

    /**
     * @brief Secondary caption color.
     */
    SkColor tab_text_color_ = 0xFF1F3662;

    /**
     * @brief Selected caption color.
     */
    SkColor selected_tab_text_color_ = SK_ColorWHITE;

    /**
     * @brief Keyboard focus ring tint passed to the button.
     */
    std::string tab_focus_color_ = "#285BC2";

    /**
     * @brief Subtle inset outline around the selected tab.
     */
    SkColor tab_border_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Caption size of generated selector buttons in logical pixels.
     */
    float tab_font_size_ = 13;

    /**
     * @brief Whether raised tabs is active for the tab view.
     */
    bool raised_tabs_ = false;
};

}

#endif
