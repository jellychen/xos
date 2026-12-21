/**
 * @file shader-input.h
 * @brief Accept literal values and previous outputs in the material authoring helpers.
 */

#ifndef NXR_NERION_RENDER_SHADER_SHADER_INPUT_H
#define NXR_NERION_RENDER_SHADER_SHADER_INPUT_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Supply a number, a scene-linear color or an output of the same graph.
 * @details Implicit construction permits expressions such as graph.Mix({1, 0, 0},
 * {0, 0, 1}, graph.Facing()). Values own their data and never borrow node addresses.
 */
class ShaderInput final {
    friend class ShaderGraph;

public:

    /**
     * @brief Supply a uniform scalar.
     * @param value Number in the receiving socket's units.
     */
    ShaderInput(float value) : value_(ShaderValue{value}) {
    }

    /**
     * @brief Supply a uniform color.
     * @param value Linear RGBA value.
     */
    ShaderInput(Color value) : value_(ShaderValue{value}) {
    }

    /**
     * @brief Supply a literal vector without requiring an intermediate node.
     * @param value Components in the destination socket's coordinate system.
     */
    ShaderInput(glm::vec3 value) : value_(ShaderValue{value}) {
    }

    /**
     * @brief Supply an inline color with optional alpha.
     * @param red Linear red channel.
     * @param green Linear green channel.
     * @param blue Linear blue channel.
     * @param alpha Straight coverage.
     */
    ShaderInput(float red, float green, float blue, float alpha = 1)
        : ShaderInput(Color{red, green, blue, alpha}) {
    }

    /**
     * @brief Reuse a computed value, preserving the exact producer socket.
     * @param output Node identity and output port from the receiving graph.
     */
    ShaderInput(ShaderLink output) : value_(std::move(output)) {
    }

private:

    /**
     * @brief Convert a numeric literal to the vector domain of Vector Math.
     * @return Three component values or an unchanged graph output.
     */
    [[nodiscard]] std::variant<ShaderValue, ShaderLink> Vector() const {
        if (const auto* literal = std::get_if<ShaderValue>(&value_)) {
            if (const auto* gray = std::get_if<float>(literal)) {
                return ShaderValue{glm::vec3{*gray}};
            }
            if (const auto* color = std::get_if<Color>(literal)) {
                return ShaderValue{
                    glm::vec3{color->r_, color->g_, color->b_}
                };
            }
        }
        return value_;
    }

    /**
     * @brief Convert scalar literals to grayscale just like a connected scalar.
     * @return Color argument for a tint socket or an unchanged output link.
     */
    [[nodiscard]] std::variant<ShaderValue, ShaderLink> Tint() const {
        if (const auto* literal = std::get_if<ShaderValue>(&value_)) {
            if (const auto* vector = std::get_if<glm::vec3>(literal)) {
                return ShaderValue{
                    Color{vector->x, vector->y, vector->z}
                };
            }
            if (const auto* gray = std::get_if<float>(literal)) {
                return ShaderValue{
                    Color{*gray, *gray, *gray}
                };
            }
        }
        return value_;
    }

    /**
     * @brief Owned binding validated by ShaderGraph when the expression is attached.
     */
    std::variant<ShaderValue, ShaderLink> value_;
};

}

#endif
