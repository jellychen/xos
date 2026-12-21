/**
 * @file material-attributes.h
 * @brief Sparse named values read by shader graphs during scene capture.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_ATTRIBUTES_H
#define NXR_RENDER_SCENE_MATERIAL_ATTRIBUTES_H

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Store numeric attributes on an object, a scene or an instance.
 * @details No heap storage until the first edit. Changes apply on the next capture.
 */
class MaterialAttributes final {
public:

    /**
     * @brief A copied property name and a linear four-channel value.
     */
    using Entry = std::pair<std::string, glm::vec4>;

    /**
     * @brief Publish a scalar replicated to RGB with alpha one.
     * @param name Nonempty property name.
     * @param value Finite scalar, without clipping.
     * @throws std::invalid_argument For an invalid name or value.
     */
    void Set(std::string_view name, float value);

    /**
     * @brief Publish a signed vector with alpha one.
     * @param name Nonempty property name.
     * @param value Finite XYZ, without clipping.
     * @throws std::invalid_argument For an invalid name or value.
     */
    void Set(std::string_view name, glm::vec3 value);

    /**
     * @brief Publish four independent components.
     * @param name Nonempty property name.
     * @param value Finite RGBA, without clipping or premultiplication.
     * @throws std::invalid_argument For an invalid name or value.
     */
    void Set(std::string_view name, glm::vec4 value);

    /**
     * @brief Resolve an exact property name without allocating.
     * @param name Property requested by the graph.
     * @return A copy or an empty optional for an absent property.
     */
    [[nodiscard]] std::optional<glm::vec4> Get(std::string_view name) const noexcept;

    /**
     * @brief Remove a property and restore fallback behavior on the next draw.
     * @param name Exact property name.
     * @return True if the name was present.
     */
    bool Remove(std::string_view name) noexcept;

    /**
     * @brief Inspect the properties in lexical order.
     * @return Entries valid until the next edit.
     */
    [[nodiscard]] std::span<const Entry> Entries() const noexcept {
        return entries_;
    }

private:

    /**
     * @brief Sorted by name so lookups never construct temporary strings.
     */
    std::vector<Entry> entries_;
};

}  // namespace XOS::Nerion

#endif
