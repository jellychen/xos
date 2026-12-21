/**
 * @file material-attributes.cc
 * @brief Publish validated named material values without mutating compiled graphs.
 */

#include "material-attributes.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Broadcast a scalar into all color components.
 * @param name Property to update.
 * @param value Scalar before replication.
 * @throws std::invalid_argument For an invalid property.
 */
void MaterialAttributes::Set(std::string_view name, float value) {
    Set(name, glm::vec4{value, value, value, 1.f});
}

/**
 * @brief Store a vector with opaque alpha.
 * @param name Property to update.
 * @param value Three components in the authored space.
 * @throws std::invalid_argument For an invalid property.
 */
void MaterialAttributes::Set(std::string_view name, glm::vec3 value) {
    Set(name, glm::vec4{value, 1.f});
}

/**
 * @brief Validate before replacing a value or adding a new entry.
 * @param name Property to update.
 * @param value Linear four-channel data.
 * @throws std::invalid_argument For empty or embedded-null names and nonfinite channels.
 */
void MaterialAttributes::Set(std::string_view name, glm::vec4 value) {
    if (name.empty() || name.find('\0') != std::string_view::npos || !std::isfinite(value.x) ||
        !std::isfinite(value.y) || !std::isfinite(value.z) || !std::isfinite(value.w)) {
        throw std::invalid_argument("Invalid shader attribute name or value");
    }
    const auto it = std::ranges::lower_bound(entries_, name, {}, &Entry::first);
    if (it != entries_.end() && it->first == name) {
        it->second = value;
    } else {
        entries_.emplace(it, std::string{name}, value);
    }
}

/**
 * @brief Look up a value without exposing storage to the caller.
 * @param name Exact property name.
 * @return A copy if present.
 */
std::optional<glm::vec4> MaterialAttributes::Get(std::string_view name) const noexcept {
    const auto it = std::ranges::lower_bound(entries_, name, {}, &Entry::first);
    if (it == entries_.end() || it->first != name) {
        return std::nullopt;
    }
    return it->second;
}

/**
 * @brief Erase a single property without changing the remaining names.
 * @param name Exact property name.
 * @return True if the property was found.
 */
bool MaterialAttributes::Remove(std::string_view name) noexcept {
    const auto it = std::ranges::lower_bound(entries_, name, {}, &Entry::first);
    if (it == entries_.end() || it->first != name) {
        return false;
    }
    entries_.erase(it);
    return true;
}

}  // namespace XOS::Nerion
