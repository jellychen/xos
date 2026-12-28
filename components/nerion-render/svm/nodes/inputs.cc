/**
 * @file inputs.cc
 * @brief Resolve uniform factors, constant tints and deferred texture samples.
 */

#include "inputs.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Read dimensionality without copying property strings in the texel loop.
 * @return Active axis count, defaulting to three.
 */
int Inputs::Dimensions() const noexcept {
    /*
     * The catalog permits only the identifiers 1D through 4D.
     */
    const auto field = node_.properties_.find("dimensions");
    return field == node_.properties_.end() ? 3
                                            : std::get<std::string>(field->second).front() - '0';
}

namespace {

/**
 * @brief Decode a multi-output sample before implicit socket conversion.
 * @param value Upstream operand borrowed for one read.
 * @param socket Active socket verified when the graph was frozen.
 * @return Three channels or a broadcast scalar, empty for other operand types.
 */
std::optional<glm::vec3> Pattern(const Operand& value, std::string_view socket) noexcept {
    if (const auto* world = std::get_if<WorldCoordinates>(&value)) {
        return socket == "generated" ? world->direction_ : glm::vec3{world->uv_, 0.f};
    }
    if (const auto* partial = std::get_if<PartialVector>(&value)) {
        return partial->value_;
    }
    if (const auto* cell = std::get_if<VoronoiSample>(&value)) {
        if (socket == "color") {
            return cell->color_;
        }
        if (socket == "position") {
            return glm::vec3{cell->position_};
        }
        return glm::vec3{socket == "w" ? cell->position_.w : cell->distance_};
    }
    if (const auto* sector = std::get_if<RadialSegment>(&value)) {
        if (socket == "vector") {
            return glm::vec3{sector->coordinates_, 0};
        }
        return glm::vec3{
            socket == "id"      ? sector->id_
            : socket == "width" ? sector->width_
                                : sector->rotation_};
    }
    return {};
}

/**
 * @brief Select a three-channel sample or its independent scalar output.
 * @param sample Linear color or normal followed by a factor or dot product.
 * @param socket Validated output name.
 * @return Scalar outputs broadcast to all components.
 */
glm::vec3 Channels(glm::vec4 sample, std::string_view socket) noexcept {
    return socket == "color" || socket == "normal" ? glm::vec3{sample} : glm::vec3{sample.w};
}

/**
 * @brief Select the requested component of a separate node or retain the full vector.
 * @param value Uniform vector result.
 * @param socket Output identifier.
 * @return XYZ or a replicated scalar.
 * @throws std::domain_error For an inactive output.
 */
glm::vec3 Select(glm::vec3 value, std::string_view socket) {
    if (socket == "vector" || socket == "uv") {
        return value;
    }
    if (socket == "x" || socket == "y" || socket == "z") {
        return glm::vec3{value[socket.front() - 'x']};
    }
    if (socket == "value" || socket == "phase" || socket == "intensity") {
        return glm::vec3{socket == "value" ? value.x : socket == "phase" ? value.y : value.z};
    }
    if (socket == "red" || socket == "green" || socket == "blue") {
        return glm::vec3{socket == "red" ? value.x : socket == "green" ? value.y : value.z};
    }
    throw std::domain_error(std::string{socket});
}

}

/**
 * @brief Check all explicit settings and incoming connections against a lowering rule.
 * @param sockets Supported input socket names.
 * @param properties Supported property names.
 * @throws std::domain_error If an authored setting would otherwise be dropped.
 */
void Inputs::Require(
    std::initializer_list<std::string_view> sockets,
    std::initializer_list<std::string_view> properties) const {
    /*
     * Only explicitly authored fields require representation. Unset sockets keep the
     * standard closure's defaults, including implicit shading normals.
     */
    const auto check = [](const auto& entries, const auto& allowed) {
        for (const auto& entry : entries) {
            if (std::find(allowed.begin(), allowed.end(), entry.first) == allowed.end()) {
                throw std::domain_error(entry.first);
            }
        }
    };
    check(node_.properties_, properties);
    check(node_.inputs_, sockets);
    check(node_.links_, sockets);
}

/**
 * @brief Resolve a factor in dependency order, promoting a scalar link over the default.
 * @param name Input socket.
 * @param fallback Default value for unset inputs.
 * @return Uniform factor.
 * @throws std::domain_error If a varying texture or non-scalar feeds this socket.
 */
float Inputs::Scalar(std::string_view name, float fallback) const {
    if (const auto link = node_.links_.find(name); link != node_.links_.end()) {
        const auto& [index, socket] = link->second;
        if (const auto* scalar = std::get_if<float>(&values_[index]);
            scalar && socket != "vector") {
            return *scalar;
        }
        if (const auto* vector = std::get_if<glm::vec3>(&values_[index])) {
            const auto xyz = Select(*vector, socket);
            return (xyz.x + xyz.y + xyz.z) / 3.f;
        }
        if (const auto* tint = std::get_if<Color>(&values_[index])) {
            if (socket == "alpha") {
                return tint->a_;
            }
            return tint->r_ * 0.2126f + tint->g_ * 0.7152f + tint->b_ * 0.0722f;
        }
        if (const auto* sample = std::get_if<glm::vec4>(&values_[index])) {
            if (socket == "color") {
                return sample->r * 0.2126f + sample->g * 0.7152f + sample->b * 0.0722f;
            }
            return socket == "normal" ? (sample->x + sample->y + sample->z) / 3 : sample->w;
        }
        if (const auto signal = Pattern(values_[index], socket)) {
            if (socket == "color") {
                return glm::dot(*signal, glm::vec3{0.2126f, 0.7152f, 0.0722f});
            }
            if (socket == "position" || socket == "vector" || socket == "generated" ||
                socket == "uv") {
                return (signal->x + signal->y + signal->z) / 3.f;
            }
            return signal->x;
        }
        throw std::domain_error(std::string{name});
    }
    const auto input = node_.inputs_.find(name);
    return input == node_.inputs_.end() ? fallback : std::get<float>(input->second);
}

/**
 * @brief Keep local transform parameters independent of per-hit coordinates.
 * @param name Input identifier.
 * @param fallback Default vector when no override is authored.
 * @param missing Optional mask receiving missing components through vector arithmetic.
 * @return Constant vector.
 * @throws std::domain_error For varying inputs.
 */
glm::vec3 Inputs::Vector(std::string_view name, glm::vec3 fallback, unsigned* missing) const {
    if (const auto link = node_.links_.find(name); link != node_.links_.end()) {
        const auto& [index, socket] = link->second;
        if (const auto* vector = std::get_if<glm::vec3>(&values_[index])) {
            return Select(*vector, socket);
        }
        if (const auto* scalar = std::get_if<float>(&values_[index]);
            scalar && socket != "vector") {
            return glm::vec3{*scalar};
        }
        if (const auto* tint = std::get_if<Color>(&values_[index])) {
            return socket == "alpha" ? glm::vec3{tint->a_}
                                     : glm::vec3{tint->r_, tint->g_, tint->b_};
        }
        if (const auto* sample = std::get_if<glm::vec4>(&values_[index])) {
            return Channels(*sample, socket);
        }
        if (missing && socket == "vector") {
            if (const auto* segment = std::get_if<RadialSegment>(&values_[index])) {
                *missing |= segment->missing_;
            } else if (const auto* partial = std::get_if<PartialVector>(&values_[index])) {
                *missing |= partial->missing_;
            }
        }
        if (const auto signal = Pattern(values_[index], socket)) {
            return *signal;
        }
        throw std::domain_error(std::string{name});
    }
    const auto input = node_.inputs_.find(name);
    if (input == node_.inputs_.end()) {
        return fallback;
    }
    if (const auto* color = std::get_if<Color>(&input->second)) {
        return {color->r_, color->g_, color->b_};
    }
    return std::get<glm::vec3>(input->second);
}

/**
 * @brief Check that the device's affine view is sufficient for a Mapping node.
 * @return True when the source and transform leave the result in the UV plane.
 * @throws std::domain_error For varying transform parameters.
 */
bool Inputs::PlanarMapping() const {
    const auto source = node_.links_.find("vector");
    if (source == node_.links_.end() || source->second.second != "uv" ||
        Property<std::string>("transform", "POINT") != "POINT") {
        return false;
    }
    /*
     * Checker parity depends on Z even when an image sibling ignores it.
     */
    const auto rotation = Vector("rotation", glm::vec3{0});
    return rotation.x == 0 && rotation.y == 0 && Vector("offset", glm::vec3{0}).z == 0;
}

/**
 * @brief Require a UV source or the Vector output of an affine mapping.
 * @return UV transform in native texture order.
 * @throws std::domain_error For other spaces or unlinked inputs.
 */
TextureCoordinates Inputs::Coordinates() const {
    const auto source = node_.links_.find("vector");
    if (source == node_.links_.end()) {
        throw std::domain_error("missing UV source");
    }

    /*
     * A coordinate node has several outputs with distinct frames. Only UV follows
     * interpolated mesh coordinates. A mapping node exposes a single Vector output.
     */
    const auto& [index, socket] = source->second;
    const auto* coordinates     = std::get_if<TextureCoordinates>(&values_[index]);
    if (!coordinates || (socket != "uv" && socket != "vector")) {
        throw std::domain_error(socket);
    }
    return *coordinates;
}

/**
 * @brief Preserve a texture binding so each device samples it at interpolated coordinates.
 * @param name Color input identifier.
 * @param map Texture owner in the compiled surface.
 * @param fallback Default tint for unconnected sockets.
 * @return RGB multiplier. Coverage is authored on a separate input.
 * @throws std::domain_error For unsupported conversions.
 */
Color Inputs::Tint(std::string_view name, std::shared_ptr<const Texture>& map, Color fallback)
    const {
    if (const auto link = node_.links_.find(name); link != node_.links_.end()) {
        const auto& value = values_[link->second.first];
        if (const auto* tile = std::get_if<CheckerBinding>(&value)) {
            if (link->second.second != "color") {
                throw std::domain_error(link->second.second);
            }
            if (node_.type_ == "normalMap") {
                map = tile->data_;
                return {1, 1, 1, 1};
            }
            map = tile->color_;
            return tile->gain_;
        }
        if (const auto* image = std::get_if<std::shared_ptr<const Texture>>(&value)) {
            if (link->second.second != "color") {
                throw std::domain_error(link->second.second);
            }
            map = *image;
            return {1, 1, 1, 1};
        }
        if (const auto* vector = std::get_if<glm::vec3>(&value)) {
            const auto xyz = Select(*vector, link->second.second);
            return {xyz.x, xyz.y, xyz.z, 1};
        }
        if (const auto* scalar = std::get_if<float>(&value);
            scalar && link->second.second != "vector") {
            return {*scalar, *scalar, *scalar, 1};
        }
        if (const auto* color = std::get_if<Color>(&value)) {
            if (link->second.second == "alpha") {
                return {color->a_, color->a_, color->a_, 1};
            }
            fallback = *color;
        } else if (const auto* sample = std::get_if<glm::vec4>(&value)) {
            const auto c = Channels(*sample, link->second.second);
            return {c.x, c.y, c.z, 1};
        } else if (const auto signal = Pattern(value, link->second.second)) {
            return {signal->x, signal->y, signal->z, 1};
        } else {
            throw std::domain_error(std::string{name});
        }
    } else if (const auto input = node_.inputs_.find(name); input != node_.inputs_.end()) {
        fallback = std::get<Color>(input->second);
    }
    fallback.a_ = 1;
    return fallback;
}

/**
 * @brief Require an actual closure on a shader input.
 * @param name Input socket.
 * @return Surface owned by the compiled prefix.
 * @throws std::domain_error For an unconnected input.
 */
const MeshStandardMaterial& Inputs::Surface(std::string_view name) const {
    const auto link = node_.links_.find(name);
    if (link == node_.links_.end()) {
        throw std::domain_error(std::string{name});
    }
    return *std::get<std::shared_ptr<MeshStandardMaterial>>(values_[link->second.first]);
}

}
