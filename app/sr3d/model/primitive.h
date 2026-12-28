/**
 * @file primitive.h
 * @brief Shared generator parameters in model units for the eight built-in objects.
 */

#ifndef APP_SR3D_MODEL_PRIMITIVE_H
#define APP_SR3D_MODEL_PRIMITIVE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep an independent, serializable set of values per generated object.
 */
struct Primitive {
    /**
     * @brief Generator index in the Add menu and its ordered dimensions or resolution.
     */
    int                  kind_ = -1;
    std::array<float, 3> values_{};

    /**
     * @brief Compare snapshots before scheduling another mesh build.
     * @param other Candidate generator values.
     * @return Whether the geometry is unchanged.
     */
    bool operator==(const Primitive& other) const = default;

    /**
     * @brief Resolve a localized parameter caption from the generator schema.
     * @param field Parameter slot in the range zero to two.
     * @return Resource key, empty for unused fields.
     */
    [[nodiscard]] std::string_view Label(int field) const noexcept {
        constexpr std::string_view kNames[][3] = {
            {      "@width",      "@depth",   "@height"},
            {     "@radius",     "@height", "@segments"},
            {     "@radius",   "@segments",    "@rings"},
            {     "@radius",     "@height", "@segments"},
            {"@majorRadius", "@tubeRadius", "@segments"},
            {     "@radius",     "@height",          ""},
            {      "@width",      "@depth",   "@height"},
            {     "@radius", "@bodyHeight", "@segments"}
        };
        if (kind_ < 0 || kind_ >= 8 || field < 0 || field >= 3) {
            return {};
        }
        return kNames[kind_][field];
    }

    /**
     * @brief Distinguish subdivision counters from printable dimensions.
     * @param field Generator parameter index.
     * @return True for integer controls with step arrows.
     */
    [[nodiscard]] bool IsCount(int field) const noexcept {
        const auto label = Label(field);
        return label == "@segments" || label == "@rings";
    }

    /**
     * @brief Clamp tessellation work and reject degenerate lengths before generation.
     * @param field Parameter slot.
     * @param value Requested positive dimension or subdivision count.
     * @return True for an accepted value.
     */
    bool Set(int field, float value) noexcept {
        const auto key = Label(field);
        if (key.empty() || !std::isfinite(value) || value <= 0) {
            return false;
        }
        if (IsCount(field)) {
            value = std::clamp(std::round(value), 4.f, 192.f);
        } else if (
            value < .001f || value > 1.e6f ||
            (kind_ == 4 && (field == 0 ? value <= values_[1] : value >= values_[0]))) {
            return false;
        }
        values_[field] = value;
        return true;
    }
};

/**
 * @brief Match the original eight catalog silhouettes at creation.
 * @param kind Generator index, zero through seven.
 * @param span Nominal diameter or edge length.
 * @return Generator with dimensions and resolution ready for editing.
 */
[[nodiscard]] inline Primitive DefaultPrimitive(int kind, float span) noexcept {
    switch (kind) {
    case 0:
    case 6:
        return {
            kind, {span, span, span}
        };
    case 1:
    case 3:
        return {
            kind, {span * .5f, span, 64}
        };
    case 2:
        return {
            kind, {span * .5f, 64, 32}
        };
    case 4:
        return {
            kind, {span * .36f, span * .14f, 80}
        };
    case 5:
        return {
            kind, {span * .5f, span, 0}
        };
    case 7:
        return {
            kind, {span * .32f, span * .64f, 64}
        };
    default: return {};
    }
}

}

#endif
