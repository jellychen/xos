/**
 * @file theme-bindings.h
 * @brief Refreshes colors assigned by XML layouts without replacing their views.
 */

#ifndef NXR_UI_VIEW_ATTR_THEME_BINDINGS_H
#define NXR_UI_VIEW_ATTR_THEME_BINDINGS_H

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::UI {

class Element;
class Theme;

/**
 * @brief Retains weak bindings for an application's recolorable layout trees.
 * @details Use on the UI thread. A bound property follows the palette until its view is removed.
 */
class ThemeBindings final {
public:

    /**
     * @brief Track a color resource applied successfully by the XML builder.
     * @param view View receiving the color.
     * @param property Declarative attribute name.
     * @param resource Original color resource reference.
     * @param applied Initial value already installed by the caller, when known.
     */
    void Add(
        const std::shared_ptr<Element>& view,
        std::string_view                property,
        std::string_view                resource,
        std::optional<std::string_view> applied = {});

    /**
     * @brief Update live colors and prune bindings for destroyed views.
     * @param theme Compatible theme with the same resource names.
     * @return False if a bound resource is missing or a live view rejects its new value.
     */
    [[nodiscard]] bool Apply(const Theme& theme);

private:

    /**
     * @brief A color reference whose view may be replaced independently of the theme.
     */
    struct Binding {
        /**
         * @brief Weak view owner.
         */
        std::weak_ptr<Element> view_;

        /**
         * @brief Attribute receiving the resolved color.
         */
        std::string property_;

        /**
         * @brief Unresolved color reference used by this attribute.
         */
        std::string resource_;

        /**
         * @brief Last accepted value, used to skip redundant updates and restore prior colors.
         */
        std::optional<std::string> applied_;
    };

    /**
     * @brief Resource bindings in the order their properties were originally applied.
     */
    std::vector<Binding> bindings_;

    /**
     * @brief True while callbacks can append new bindings but must not re-enter application.
     */
    bool applying_ = false;
};

}

#endif
