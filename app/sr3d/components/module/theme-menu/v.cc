/**
 * @file v.cc
 * @brief Present appearance choices using the same keyboard and focus rules as language.
 */

#include "v.h"
#include "../button/v.h"
#include "../menu-item/v.h"

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Keep the accessible name and menu row text in the same order.
 */
constexpr std::array kLabels{"@uiThemeLight", "@uiThemeDark", "@uiThemeSystem"};

}

/**
 * @brief Describe the preference even when the desktop matches a fixed override.
 * @return Active appearance catalog key.
 */
Key ThemeCaption() noexcept {
    return kLabels[static_cast<std::size_t>(CurrentPalette().mode_)];
}

/**
 * @brief Check the preference itself, including when system and explicit colors coincide.
 * @param send Active window command publisher.
 * @return Localized rows in preference order.
 */
Node ThemeMenu(const Dispatch& send) {
    constexpr std::array icons{"theme-light", "theme-dark", "theme-system"};
    auto                 rows = Build::Column().Gap(2);
    for (std::size_t i = 0; i < kLabels.size(); ++i) {
        const auto mode = static_cast<ThemeMode>(i);
        rows.Children(MenuItem(
                          kLabels[i],
                          icons[i],
                          Bind(send, Command::THEME, int(i)),
                          CurrentPalette().mode_ == mode,
                          16)
                          .Id(icons[i]));
    }
    return rows;
}

}
