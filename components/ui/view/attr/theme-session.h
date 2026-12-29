/**
 * @file theme-session.h
 * @brief Shares a live palette across XML view trees and desktop windows.
 */

#ifndef NXR_UI_VIEW_ATTR_THEME_SESSION_H
#define NXR_UI_VIEW_ATTR_THEME_SESSION_H

#include "theme-bindings.h"
#include "theme-package.h"

#include <cstdint>
#include <set>

namespace XOS::UI {

/**
 * @brief Changes the palette of attached layouts without rebuilding their elements.
 * @details Create and use on the UI thread. Share one session across windows to switch together.
 */
class ThemeSession final {
public:

    /**
     * @brief Start a session with the theme used to build its initial layouts.
     * @param theme Initial theme owned by this session.
     */
    explicit ThemeSession(Theme theme = {});

    /**
     * @brief Access the current theme for new XML builds.
     * @return Borrowed theme, valid while the session exists.
     */
    [[nodiscard]] const Theme& GetTheme() const noexcept;

    /**
     * @brief Access the collector used by the XML builder and manually themed components.
     * @return Borrowed live palette bindings.
     */
    [[nodiscard]] ThemeBindings& GetBindings() noexcept;

    /**
     * @brief Register a layout root for one theme-changed event per successful switch.
     * @details When the layout is nested inside another tree, only its top-level root is notified.
     * @param root Weakly retained root of an independently built layout.
     */
    void TrackRoot(const std::shared_ptr<Element>& root);

    /**
     * @brief Replace the live palette while retaining every registered component.
     * @param theme Next theme providing the color resource names used by live layouts.
     * @return True when accepted.
     */
    [[nodiscard]] bool SetTheme(Theme theme);

    /**
     * @brief Activate one variant of a loaded local package.
     * @param package Prepared immutable theme package.
     * @param variant Identifier, or empty for the package default.
     * @return True when the variant was installed.
     */
    [[nodiscard]] bool SetPackage(
        std::shared_ptr<const ThemePackage> package,
        std::string_view                    variant = {});

    /**
     * @brief Select another variant of the current package.
     * @param variant Identifier, or empty for the package default.
     * @return True when a package was active and the variant was accepted.
     */
    [[nodiscard]] bool SetVariant(std::string_view variant);

    /**
     * @brief Read the active package variant.
     * @return Borrowed identifier, or empty for a standalone theme.
     */
    [[nodiscard]] std::string_view GetVariant() const noexcept;

private:

    /**
     * @brief Commit a new palette before notifying each registered layout.
     * @param theme Prepared theme snapshot.
     * @param package Package which supplied the theme, if any.
     * @param variant Owned identifier for the event payload.
     * @return True when all known bindings accept the palette.
     */
    bool Commit(Theme theme, std::shared_ptr<const ThemePackage> package, std::string variant);

    /**
     * @brief Theme used for newly created elements.
     */
    Theme theme_;

    /**
     * @brief Current live references to named color resources.
     */
    ThemeBindings bindings_;

    /**
     * @brief Weak layout roots receiving committed theme events.
     */
    std::set<std::weak_ptr<Element>, std::owner_less<void>> roots_;

    /**
     * @brief Remaining registrations before removing expired layout roots.
     */
    std::size_t registrations_until_prune_ = 64;

    /**
     * @brief Optional source package for the active palette.
     */
    std::shared_ptr<const ThemePackage> package_;

    /**
     * @brief Variant identifier in the active package.
     */
    std::string variant_;

    /**
     * @brief Commit sequence used to stop stale root notification after re-entry.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief True while setters are applying the palette to bound elements.
     */
    bool committing_ = false;
};

}

#endif
