/**
 * @file list.h
 * @brief Resolves feature defaults using a caller-owned configuration snapshot.
 */

#ifndef COMMON_FEATURE_LIST_H
#define COMMON_FEATURE_LIST_H

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Common {

/**
 * @brief Describes a feature with a stable, case-sensitive name and default state.
 */
struct Feature {
    /**
     * @brief Identifier borrowed for each lookup, typically stored in a string literal.
     */
    std::string_view name_;

    /**
     * @brief State used when no override is present.
     */
    bool enabled_by_default_ = false;
};

/**
 * @brief Resolves feature state from an immutable set of overrides.
 * @details Concurrent reads are safe. Set a new configuration by constructing a new instance.
 */
class FeatureList final {
public:

    /**
     * @brief Owned feature names and their explicitly configured states.
     */
    using Overrides = std::map<std::string, bool, std::less<>>;

    /**
     * @brief Build a feature configuration from optional overrides.
     * @param overrides Owned mapping of names to their configured states.
     */
    explicit FeatureList(Overrides overrides = {}) : overrides_(std::move(overrides)) {
    }

    /**
     * @brief Resolve a feature state by its exact name.
     * @param feature Name and default to use when an override is absent.
     * @return Effective enabled state.
     */
    [[nodiscard]] bool IsEnabled(Feature feature) const {
        const auto found = overrides_.find(feature.name_);
        return found == overrides_.end() ? feature.enabled_by_default_ : found->second;
    }

private:

    /**
     * @brief Configuration applied before feature defaults.
     */
    const Overrides overrides_;
};

}  // namespace XOS::Common

#endif  // COMMON_FEATURE_LIST_H
