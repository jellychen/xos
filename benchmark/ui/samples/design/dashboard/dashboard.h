/**
 * @file dashboard.h
 * @brief Binds the interactions and local typefaces used by the Figma dashboard preview.
 */

#ifndef NXR_BENCHMARK_UI_SAMPLES_DESIGN_DASHBOARD_DASHBOARD_H
#define NXR_BENCHMARK_UI_SAMPLES_DESIGN_DASHBOARD_DASHBOARD_H

#include <filesystem>
#include <string_view>

namespace XOS::UI {

class ElementGroup;
class ElementHost;
class ViewEvent;

namespace Sample {

/**
 * @brief Install the same Inter faces used in the source frame before constructing the view tree.
 * @param directory Directory containing the fixture's assets.
 * @return True when all required faces could be loaded.
 */
[[nodiscard]] bool ConfigureDashboardFonts(const std::filesystem::path& directory);

/**
 * @brief Apply an XML-bound dashboard interaction to the view tree.
 * @param root Dashboard view tree.
 * @param directory Directory containing the fixture's assets.
 * @param action Action name from the layout.
 * @param event Original view event with any edited text.
 */
void HandleDashboardAction(
    ElementGroup&                root,
    const std::filesystem::path& directory,
    std::string_view             action,
    const ViewEvent&             event);

/**
 * @brief Verify the displayed dashboard's focus, search, disclosure and scrolling.
 * @param root Complete dashboard view tree.
 * @param host Input host of the laid-out native window.
 * @return True when the normal host input paths update the visible fixture as expected.
 */
[[nodiscard]] bool CheckDashboardInteractions(ElementGroup& root, ElementHost& host);

}
}

#endif
