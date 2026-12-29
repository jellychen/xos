/**
 * @file theme-session.cc
 * @brief Publishes a shared live palette and delivers committed theme events.
 */

#include "theme-session.h"

#include "../base/element.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace XOS::UI {

/**
 * @brief Retain the palette used by subsequent builds.
 * @param theme Initial owned palette.
 */
ThemeSession::ThemeSession(Theme theme) : theme_(std::move(theme)) {
}

/**
 * @brief Read the current palette.
 * @return Theme used to resolve new layouts.
 */
const Theme& ThemeSession::GetTheme() const noexcept {
    return theme_;
}

/**
 * @brief Return the session's live color collector.
 * @return Bindings retained by this session.
 */
ThemeBindings& ThemeSession::GetBindings() noexcept {
    return bindings_;
}

/**
 * @brief Retain a weak notification target without retaining its tree.
 * @param root Root of a completed layout.
 */
void ThemeSession::TrackRoot(const std::shared_ptr<Element>& root) {
    if (root) {
        if (--registrations_until_prune_ == 0) {
            std::erase_if(roots_, [](const auto& entry) { return entry.expired(); });
            registrations_until_prune_ = std::max<std::size_t>(64, roots_.size());
        }
        roots_.emplace(root);
    }
}

/**
 * @brief Activate an ordinary theme and clear the package selection.
 * @param theme Next owned palette.
 * @return True when installed.
 */
bool ThemeSession::SetTheme(Theme theme) {
    return Commit(std::move(theme), {}, {});
}

/**
 * @brief Resolve and install a package variant.
 * @param package Source package.
 * @param variant Requested identifier, or empty for the default.
 * @return True on success.
 */
bool ThemeSession::SetPackage(
    std::shared_ptr<const ThemePackage> package,
    std::string_view                    variant) {
    const auto* theme = package ? package->GetTheme(variant) : nullptr;
    if (!theme) {
        return false;
    }
    const auto selected = std::string(variant.empty() ? package->GetDefaultVariant() : variant);
    return (package_ == package && variant_ == selected) ||
           Commit(*theme, std::move(package), selected);
}

/**
 * @brief Select a variant of the retained bundle.
 * @param variant Target identifier, or empty for the default.
 * @return True on success.
 */
bool ThemeSession::SetVariant(std::string_view variant) {
    return SetPackage(package_, variant);
}

/**
 * @brief Borrow the active package selection.
 * @return Variant identifier.
 */
std::string_view ThemeSession::GetVariant() const noexcept {
    return variant_;
}

/**
 * @brief Publish a palette and emit one notification per live layout.
 * @param theme Prepared theme.
 * @param package Optional source package.
 * @param variant Package variant, or empty for an ordinary theme.
 * @return True when all known bindings accepted the palette.
 */
bool ThemeSession::Commit(
    Theme                               theme,
    std::shared_ptr<const ThemePackage> package,
    std::string                         variant) {
    if (committing_) {
        return false;
    }
    if (package_ == package && variant_ == variant && theme_ == theme) {
        return true;
    }
    {
        committing_ = true;
        const Common::ScopeExit finish([&]() noexcept { committing_ = false; });

        /*
         * Layouts built by a binding callback resolve against the incoming palette.
         */
        auto              previous = std::exchange(theme_, std::move(theme));
        Common::ScopeExit restore([&]() noexcept { theme_ = std::move(previous); });
        if (!bindings_.Apply(theme_)) {
            return false;
        }
        restore.Release();
        package_ = std::move(package);
        variant_ = std::move(variant);
    }

    const auto revision = ++revision_;
    std::erase_if(roots_, [](const auto& entry) { return entry.expired(); });
    std::vector<std::shared_ptr<Element>> targets;
    for (const auto& weak : roots_) {
        if (auto root = weak.lock();
            root && !root->GetParent() && root->HasEventSubscriber("theme-changed")) {
            targets.push_back(std::move(root));
        }
    }
    for (const auto& root : targets) {
        if (revision != revision_) {
            break;
        }
        if (!root->GetParent()) {
            static_cast<void>(root->EmitEvent("theme-changed", variant_));
        }
    }
    return true;
}

}
