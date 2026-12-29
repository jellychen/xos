/**
 * @file layout-builder.h
 * @brief Builds themed desktop view trees from C++ or XML.
 */

#ifndef NXR_UI_BUILDER_LAYOUT_BUILDER_H
#define NXR_UI_BUILDER_LAYOUT_BUILDER_H

#include "layout-node.h"
#include "../intl/localization-manager.h"
#include "../view/attr/theme.h"
#include "../view/attr/theme-package.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI {

class Element;
class ViewEvent;
class ViewFactory;
class ThemeBindings;
class ThemeSession;
class Bindings;
using LayoutComponents = std::map<std::string, LayoutNode, std::less<>>;

/**
 * @brief Controls theme, custom components, local assets and event bindings during loading.
 */
struct LayoutOptions {
    /**
     * @brief Optional theme borrowed until building finishes.
     */
    const Theme* theme_ = nullptr;

    /**
     * @brief Optional factory borrowed until building finishes.
     */
    const ViewFactory* factory_ = nullptr;

    /**
     * @brief Base path for relative asset paths in string-loaded XML.
     */
    std::filesystem::path directory_;

    /**
     * @brief Optional owned callback for events registered as on-* attributes.
     * @details The name is the attribute value, such as submit in on-click="submit".
     */
    std::function<void(std::string_view, ViewEvent&)> on_event_;

    /**
     * @brief Values borrowed when resolving templates referenced by the layout.
     */
    const LocalizationManager::Arguments* string_arguments_ = nullptr;

    /**
     * @brief Optional collector for live @color/ references in this tree.
     */
    ThemeBindings* theme_bindings_ = nullptr;

    /**
     * @brief Shared runtime palette. When present it supplies the theme and live color collector.
     */
    std::shared_ptr<ThemeSession> theme_session_;

    /**
     * @brief Connect a named bind-controller attribute to application code after building the tree.
     * @details Called once per binding, in document order, before the root is returned. Return
     * false to reject an unknown name or component type. Both arguments are borrowed for the call.
     */
    std::function<bool(std::string_view, Element&)> bind_controller_;

    /**
     * @brief Optional named actions borrowed during construction. Installed handlers are owned by
     * views.
     */
    const LayoutActions* actions_ = nullptr;

    /**
     * @brief Optional development observer. Called during construction, before commit.
     * Borrowed node and element are valid for this call only. Discard on build failure.
     */
    std::function<void(const LayoutNode&, Element&)> inspect_;

    /**
     * @brief Optional local templates. Expanded only during BuildLayout.
     */
    const LayoutComponents* components_ = nullptr;

    /**
     * @brief Shared model, selection, command and drag bindings for both layout sources.
     */
    std::shared_ptr<Bindings> bindings_;
};

/**
 * @brief Parse an XML theme document.
 * @param xml UTF-8 theme document.
 * @param error Output diagnostic on failure.
 * @return The resulting theme or no value when declarations are invalid.
 */
[[nodiscard]] std::optional<Theme> LoadThemeXml(std::string_view xml, std::string& error);

/**
 * @brief Parse a local XML theme file.
 * @param file Path to a UTF-8 theme file.
 * @param error Output diagnostic on failure.
 * @return Parsed theme or no value when loading fails.
 */
[[nodiscard]] std::optional<Theme> LoadThemeFile(
    const std::filesystem::path& file,
    std::string&                 error);

/**
 * @brief Load every variant declared by a local versioned theme package.
 * @param path Package directory containing theme-package.xml, or its manifest path.
 * @param error Output file-aware diagnostic, cleared on success.
 * @return Shared immutable bundle, or null when any declaration or theme fails to load.
 */
[[nodiscard]] std::shared_ptr<const ThemePackage> LoadThemePackage(
    const std::filesystem::path& path,
    std::string&                 error);

/**
 * @brief Parse UTF-8 once for reuse. Components, attributes and bindings are checked by
 * BuildLayout.
 * @param xml XML text containing the declaration.
 * @param error Receives diagnostic text on failure.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] std::optional<LayoutNode> ParseLayoutXml(std::string_view xml, std::string& error);

/**
 * @brief Export a portable declaration. Inline callbacks must first be replaced by named actions.
 * @param root Root of the hierarchy.
 * @param error Receives diagnostic text on failure.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] std::optional<std::string> SerializeLayoutXml(
    const LayoutNode& root,
    std::string&      error);

/**
 * @brief Build a detached tree with the same registry, themes and event stages as XML.
 * @param root Root of the hierarchy.
 * @param options Configuration for this request.
 * @param error Receives diagnostic text on failure.
 * @return Shared element, or null if unavailable.
 */
[[nodiscard]] std::shared_ptr<Element>
BuildLayout(const LayoutNode& root, const LayoutOptions& options, std::string& error);

/**
 * @brief Build a detached view tree from XML.
 * @param xml UTF-8 layout document.
 * @param options Theme, asset root, registry and event bindings.
 * @param error Output diagnostic on failure.
 * @return Root view or null when any component, attribute or binding is invalid.
 */
[[nodiscard]] std::shared_ptr<Element>
BuildLayoutXml(std::string_view xml, const LayoutOptions& options, std::string& error);

/**
 * @brief Load and build a local layout file, resolving assets relative to that file.
 * @param file Local UTF-8 layout document.
 * @param options Theme, registry and event bindings. A supplied directory overrides the file's.
 * @param error Output diagnostic on failure.
 * @return Built root view or null on error.
 */
[[nodiscard]] std::shared_ptr<Element> BuildLayoutFile(
    const std::filesystem::path& file,
    const LayoutOptions&         options,
    std::string&                 error);

}

#endif
