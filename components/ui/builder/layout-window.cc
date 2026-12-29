/**
 * @file layout-window.cc
 * @brief Builds an XML desktop scene before creating its native window.
 */

#include "layout-window.h"

#include "../assets/assets.h"

#include "../view/attr/theme-package.h"
#include "../view/attr/theme-session.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Build a themed view tree and open the native scene which owns it.
 * @param app Application which owns the window.
 * @param file Local UTF-8 layout.
 * @param options Native frame, layout and optional theme file settings.
 * @param error Cleared on success, or set to a file-aware diagnostic.
 * @return Shared scene, or null if building or opening fails.
 */
std::shared_ptr<ElementHost> OpenLayoutWindow(
    Application&                 app,
    const std::filesystem::path& file,
    const LayoutWindowOptions&   options,
    std::string&                 error) {
    error.clear();
    auto                                layout = options.layout_;
    std::optional<Theme>                theme;
    std::shared_ptr<const ThemePackage> package;
    if (!options.theme_package_.empty()) {
        if (!options.theme_file_.empty()) {
            error = "choose either a theme file or a theme package";
            return {};
        }
        package =
            LoadThemePackage(Assets::Resolve(Assets::Parent(file), options.theme_package_), error);
        if (!package) {
            return {};
        }
        layout.theme_ = package->GetTheme(options.theme_variant_);
        if (!layout.theme_) {
            error = "unknown theme package variant: " + options.theme_variant_;
            return {};
        }
    } else if (!options.theme_variant_.empty()) {
        error = "a theme package is required to select a variant";
        return {};
    } else if (!options.theme_file_.empty()) {
        const auto source = Assets::Resolve(Assets::Parent(file), options.theme_file_);
        theme             = LoadThemeFile(source, error);
        if (!theme) {
            return {};
        }
        layout.theme_ = &*theme;
    }
    if (package && !layout.theme_bindings_) {
        layout.theme_session_ = std::make_shared<ThemeSession>();
        if (!layout.theme_session_->SetPackage(package, options.theme_variant_)) {
            error = "could not activate the initial theme package variant";
            return {};
        }
    } else if (theme && !layout.theme_bindings_) {
        layout.theme_session_ = std::make_shared<ThemeSession>(std::move(*theme));
    } else if (!layout.theme_session_ && !layout.theme_bindings_) {
        layout.theme_session_ =
            std::make_shared<ThemeSession>(layout.theme_ ? *layout.theme_ : Theme{});
    } else if (package || theme) {
        /*
         * An explicit file with a legacy collector remains local to this window.
         */
        layout.theme_session_.reset();
    }
    auto root = BuildLayoutFile(file, layout, error);
    if (!root) {
        return {};
    }
    auto host = ElementHost::OpenWindow(app, options.window_, std::move(root));
    if (!host) {
        const auto path = file.u8string();
        error = std::string(path.begin(), path.end()) + ": could not open the native window";
    } else {
        host->SetThemeSession(std::move(layout.theme_session_));
    }
    return host;
}

}
