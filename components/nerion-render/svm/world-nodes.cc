/**
 * @file world-nodes.cc
 * @brief Compile immutable world radiance and prefiltered lighting from the editable node pool.
 */

#include "../shader/shader-graph.h"
#include "compiled-graph.h"
#include "world-cache.h"
#include "group-state.h"
#include "nodes/expression.h"
#include "nodes/preetham-sky.h"
#include "../core/parallel-work.h"
#include "../scene/ibl/environment.h"
#include "../scene/image-sampler.h"

#include <glm/common.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Resample an untransformed equirectangular texture directly in panorama space.
 * @param image Unmodified scene-linear or sRGB source.
 * @param strength Constant Background multiplier.
 * @param size Resolution requested for the world.
 * @return Prefiltered sky matching the default linear environment sampler.
 * @throws std::invalid_argument For invalid radiance.
 */
std::shared_ptr<const Environment>
BakePanorama(const Texture& image, float strength, PixelSize size) {
    /*
     * The default world direction projects back to the input UV. Eliminate
     * both trigonometric transforms and all per-pixel graph lookups.
     */
    TextureSampling sampling;
    sampling.wrap_u_ = sampling.wrap_v_ = TextureSampling::Wrap::REPEAT;
    std::vector<float> radiance(std::size_t(size.width_) * size.height_ * 3);
    Detail::ParallelForRanges(0, size.height_, 4, [&](int begin, int end) {
        auto* pixel = radiance.data() + std::size_t(begin) * size.width_ * 3;
        for (int y = begin; y < end; ++y) {
            const float v = (y + 0.5f) / size.height_;
            for (int x = 0; x < size.width_; ++x) {
                const glm::vec2 uv{(x + 0.5f) / size.width_, v};
                const auto rgb = Detail::SampleProjectedImage(image, uv, sampling, false, false);
                *pixel++       = rgb.r * strength;
                *pixel++       = rgb.g * strength;
                *pixel++       = rgb.b * strength;
            }
        }
    });
    return Environment::FromEquirectangular(size, radiance);
}

/**
 * @brief One operation in a frozen world, with closure sockets resolved before sampling.
 */
struct WorldStep {
    /**
     * @brief Numeric nodes reuse the ordinary expression evaluator.
     */
    enum class Op {
        /**
         * @brief Scalar, vector or color production.
         */
        EXPRESSION,

        /**
         * @brief Convert a sky color and strength to linear radiance.
         */
        RADIANCE,

        /**
         * @brief Sum two weighted contributions.
         */
        ADD,

        /**
         * @brief Interpolate two contributions with a saturated weight.
         */
        MIX
    };

    /**
     * @brief Operation, destination and dense closure operands. An absent input reads black.
     */
    Op          op_ = Op::EXPRESSION;
    std::size_t index_{}, first_{}, second_{};

    /**
     * @brief Evaluate a single expression or closure once for the current texel.
     * @param inputs Frozen node and values of all earlier steps.
     * @param uv Coordinate in the equirectangular panorama.
     * @param direction Projection-space direction, null for uniform expressions.
     * @return Numeric result or scene-linear radiance.
     * @throws std::domain_error For a surface-only expression or invalid connection.
     */
    [[nodiscard]] Detail::Operand
    Evaluate(const Detail::Inputs& inputs, glm::vec2 uv, const glm::vec3* direction) const {
        if (op_ == Op::EXPRESSION) {
            return Detail::EvaluateExpression(inputs, uv, false, direction);
        }
        if (op_ == Op::RADIANCE) {
            std::shared_ptr<const Texture> unused;
            const auto fallback = inputs.node_.type_ == "background" ? 0.8f : 1.f;
            const auto color    = inputs.Tint("color", unused, Color{fallback, fallback, fallback});
            return glm::vec3{color.r_, color.g_, color.b_} * inputs.Scalar("strength", 1.f);
        }

        /*
         * Addition retains the full energy of both branches. Only a Mix
         * bounds the weight, including when driven by a texture or Math.
         */
        const auto& a = std::get<glm::vec3>(inputs.values_[first_]);
        const auto& b = std::get<glm::vec3>(inputs.values_[second_]);
        if (op_ == Op::ADD) {
            return a + b;
        }
        return glm::mix(a, b, std::clamp(inputs.Scalar("factor", 0.5f), 0.f, 1.f));
    }
};

/**
 * @brief Validate the incoming ray sockets that a pair of panoramas can represent.
 * @param nodes World graph after expanding nested groups.
 * @return True if separate camera and incident fields are needed.
 * @throws std::domain_error For unsupported path state or missing surface data.
 */
bool UsesCameraRay(std::span<const ShaderNode> nodes) {
    bool split = false;
    for (const auto& node : nodes) {
        if (node.type_ == "geometry" || node.type_ == "vertexColor" || node.type_ == "objectInfo" ||
            node.type_ == "vectorTransform" || node.type_ == "displacement" ||
            node.type_ == "wireframe" || node.type_ == "tangent" || node.type_ == "attribute" ||
            node.type_ == "ambientOcclusion" || node.type_ == "raycast" || node.type_ == "bevel" ||
            node.type_ == "vectorDisplacement" || node.type_ == "cameraData" ||
            node.type_ == "fresnel" || node.type_ == "layerWeight") {
            throw std::domain_error(node.type_ + " requires a surface hit");
        }
        for (const auto& [name, link] : node.links_) {
            if (nodes[link.first].type_ == "lightPath") {
                if (link.second != "isCameraRay") {
                    throw std::domain_error("Cannot prefilter world ray state " + link.second);
                }
                split = true;
            }
        }
    }
    return split;
}

/**
 * @brief Fold constant sky closures and execute only reachable directional operations.
 * @param nodes Dependency-ordered graph ending in a Background or World Output.
 * @param camera Whether Is Camera Ray should evaluate to one.
 * @param previous Earlier publication at the same resolution, or null.
 * @param next Pending publication receiving the selected closure identity.
 * @return Prefiltered environment containing the field for this ray class.
 * @throws std::domain_error For an incompatible operator or link.
 * @throws std::invalid_argument For invalid radiance samples.
 */
std::shared_ptr<const Environment> BakeWorld(
    std::span<const ShaderNode> nodes,
    bool                        camera,
    const Detail::WorldCache*   previous,
    Detail::WorldCache&         next) {
    const auto size = next.size_;
    /*
     * The final operand is a permanent black closure for unconnected
     * shader sockets. Aliases preserve shared subgraphs across nested mixes.
     */
    const auto                   black = nodes.size();
    std::vector<Detail::Operand> constants(black + 1);
    constants[black] = glm::vec3{0};
    std::vector<std::size_t> aliases(black);
    std::vector<bool>        varying(black + 1);
    std::vector<WorldStep>   steps;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node   = nodes[i];
        const auto  source = [&](std::string_view socket) {
            const auto it = node.links_.find(socket);
            return it == node.links_.end() ? black : aliases[it->second.first];
        };
        aliases[i] = i;
        if (node.type_ == "outputWorld") {
            aliases[i] = source("surface");
            continue;
        }
        if (node.type_ == "lightPath") {
            constants[i] = float(camera);
            continue;
        }
        WorldStep step;
        step.index_ = i;
        const Detail::Inputs inputs{node, constants};
        varying[i] = node.spatial_;
        if (node.type_ == "background" || node.type_ == "emission") {
            step.op_   = WorldStep::Op::RADIANCE;
            varying[i] = varying[source("color")] || varying[source("strength")];
        } else if (node.type_ == "mixSurface" || node.type_ == "addSurface") {
            const bool mix            = node.type_ == "mixSurface";
            step.op_                  = mix ? WorldStep::Op::MIX : WorldStep::Op::ADD;
            step.first_               = source("first");
            step.second_              = source("second");
            const bool variableWeight = mix && varying[source("factor")];

            /*
             * A camera switch must not turn a uniform camera background
             * into a panorama just because the other branch reads an HDR.
             */
            if (mix && (step.first_ == step.second_ || !variableWeight)) {
                const float weight = variableWeight ? 0.f : inputs.Scalar("factor", 0.5f);
                if (step.first_ == step.second_ || weight <= 0.f || weight >= 1.f) {
                    aliases[i] = weight >= 1.f ? step.second_ : step.first_;
                    continue;
                }
            }
            varying[i] = variableWeight || varying[step.first_] || varying[step.second_];
        }
        if (varying[i]) {
            steps.push_back(step);
        } else {
            constants[i] = step.Evaluate(inputs, {}, nullptr);
        }
    }
    /*
     * The effective root excludes a discarded camera branch. Its revision
     * includes every producer still driving the selected closure. Compare
     * like ray classes only, since numeric expressions can also read camera.
     */
    const auto root = aliases.back();
    auto&      key  = camera ? next.background_ : next.lighting_;
    if (root != black) {
        key = {nodes[root].id_, nodes[root].revision_};
    }
    if (previous && key == (camera ? previous->background_ : previous->lighting_)) {
        return camera ? previous->fields_.background_ : previous->fields_.lighting_;
    }
    if (!varying[root]) {
        const auto                 rgb = std::get<glm::vec3>(constants[root]);
        const std::array<float, 3> pixel{rgb.x, rgb.y, rgb.z};
        return Environment::FromEquirectangular({1, 1}, pixel);
    }

    /*
     * Preserve the direct panorama fast path through a World Output
     * and through any number of folded camera switches.
     */
    const auto& output = nodes[root];
    if ((output.type_ == "background" || output.type_ == "emission") &&
        output.links_.contains("color")) {
        const auto& link  = output.links_.at("color");
        const auto& image = nodes[link.first];
        if (image.sky_ && link.second == "color" && !image.inputs_.contains("vector")) {
            /*
             * Unmapped daylight has one elevation per row and one azimuth
             * per column. Keep the full graph when either the direction
             * or the background multiplier needs per-texel evaluation.
             */
            const auto vector = image.links_.find("vector");
            const auto gain   = output.links_.find("strength");
            const bool direct = vector == image.links_.end() ||
                                (vector->second.second == "generated" &&
                                 nodes[vector->second.first].type_ == "coordinates");
            if (direct && (gain == output.links_.end() || !varying[gain->second.first])) {
                const auto strength = Detail::Inputs{output, constants}.Scalar("strength", 1.f);
                const auto radiance = image.sky_->Panorama(size, strength);
                return Environment::FromEquirectangular(size, radiance);
            }
        }
        if (image.type_ == "environmentTexture" && image.image_ && image.properties_.empty() &&
            link.second == "color" && !image.links_.contains("vector") &&
            !image.inputs_.contains("vector") && !output.links_.contains("strength")) {
            const auto strength = Detail::Inputs{output, constants}.Scalar("strength", 1.f);
            return BakePanorama(*image.image_, strength, size);
        }
    }

    /*
     * Mark reachable producers in reverse order before distributing rows.
     * Numeric sockets retain their original indices. Closure aliases are
     * already flattened, so discarded siblings never execute per texel.
     */
    std::vector<bool> live(black + 1);
    live[root] = true;
    for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
        if (live[it->index_]) {
            for (const auto& [name, link] : nodes[it->index_].links_) {
                live[aliases[link.first]] = true;
            }
        }
    }
    std::erase_if(steps, [&](const WorldStep& step) { return !live[step.index_]; });
    constexpr auto         kPi = std::numbers::pi_v<float>;
    std::vector<glm::vec2> longitude(size.width_);
    for (int x = 0; x < size.width_; ++x) {
        const float angle = (2.f * (x + 0.5f) / size.width_ - 1.f) * kPi;
        longitude[x]      = {std::cos(angle), -std::sin(angle)};
    }
    std::vector<float> radiance(std::size_t(size.width_) * size.height_ * 3);
    Detail::ParallelForRanges(0, size.height_, 4, [&](int begin, int end) {
        auto values = constants;
        for (int y = begin; y < end; ++y) {
            /*
             * The texture's first row is the north pole. Express a Y-up ray
             * in the projection frame as (x, -z, -y) so an unmodified panorama
             * matches Environment::FromEquirectangular in every direction.
             */
            const float v      = (y + 0.5f) / size.height_;
            const float ring   = std::sin(kPi * v);
            const float height = -std::cos(kPi * v);
            auto*       pixel  = radiance.data() + std::size_t(y) * size.width_ * 3;
            for (int x = 0; x < size.width_; ++x) {
                const glm::vec2 uv{(x + 0.5f) / size.width_, v};
                const glm::vec3 direction{longitude[x] * ring, height};
                for (const auto& step : steps) {
                    values[step.index_] =
                        step.Evaluate({nodes[step.index_], values}, uv, &direction);
                }
                const auto& color = std::get<glm::vec3>(values[root]);
                *pixel++          = color.r;
                *pixel++          = color.g;
                *pixel++          = color.b;
            }
        }
    });
    return Environment::FromEquirectangular(size, radiance);
}

}  // namespace

/**
 * @brief Create a Preetham daylight node for a background or a surface material.
 * @param sunDirection Direction to the sun in the node's Z-up frame. Normalized on publication.
 * @param turbidity Atmospheric haze, clamped to the model's range from 1 to 10.
 * @param direction Optional vector output in the same frame. Defaults to Generated().
 * @return Linear HDR color. The world maps scene axes (x, y, z) to (x, -z, y).
 * @throws std::invalid_argument For a zero sun vector, nonfinite input or incompatible link.
 * @throws std::out_of_range For a stale direction producer.
 */
ShaderLink
ShaderGraph::SkyTexture(glm::vec3 sunDirection, float turbidity, const ShaderLink& direction) {
    const auto id = direction.first
                        ? Add(NodeKind::SKY_TEXTURE,
                              {
                                  {"sunDirection", sunDirection},
                                  {   "turbidity",    turbidity},
                                  {      "vector",    direction}
    })
                        : Add(NodeKind::SKY_TEXTURE,
                              {{"sunDirection", sunDirection}, {"turbidity", turbidity}});
    return {id, "color"};
}

/**
 * @brief Bind a projected image and optionally connect an authored direction.
 * @param image Retained image, or null for the missing-image color.
 * @param direction Explicit vector output, or an empty link for world directions.
 * @return A reusable color socket.
 * @throws std::invalid_argument For an incompatible direction.
 * @throws std::out_of_range For a stale producer.
 */
ShaderLink ShaderGraph::EnvironmentTexture(
    std::shared_ptr<const Texture> image,
    const ShaderLink&              direction) {
    const auto id = direction.first ? Add(NodeKind::ENVIRONMENT_TEXTURE,
                                          {
                                              {"vector", direction}
    })
                                    : Add(NodeKind::ENVIRONMENT_TEXTURE);
    SetImage(id, std::move(image));
    return {id, "color"};
}

/**
 * @brief Select the closure socket without exposing a second authoring API for worlds.
 * @param node Producer in the current pool.
 * @return Canonical output consumed by world and shader combiners.
 * @throws std::out_of_range For an unknown handle.
 */
ShaderLink ShaderGraph::ClosureLink(ShaderNodeId node) const {
    const auto& type = Get(node).type_;
    if (type == "volumeAbsorption" || type == "volumeScatter" || type == "volumeCoefficients" ||
        type == "principledVolume") {
        return {node, "volume"};
    }
    return {node, type == "background" ? "background" : "surface"};
}

/**
 * @brief Add a World Output without modifying the active material terminal.
 * @param surface Closure or composition of closures.
 * @return Terminal handle owned by this graph.
 * @throws std::invalid_argument For a non-closure producer.
 * @throws std::out_of_range For a stale or foreign handle.
 */
ShaderNodeId ShaderGraph::WorldOutput(ShaderNodeId surface) {
    return Add(
        NodeKind::OUTPUT_WORLD,
        {
            {"surface", ClosureLink(surface)}
    });
}

/**
 * @brief Create a composable background in the current pool.
 * @param color Constant or expression for the sky tint.
 * @param strength Linear radiance multiplier.
 * @return Closure handle for a world terminal, addition or mixing.
 * @throws std::invalid_argument For incompatible inputs.
 * @throws std::out_of_range For a stale or foreign handle.
 */
ShaderNodeId ShaderGraph::BackgroundNode(ShaderInput color, ShaderInput strength) {
    return Add(
        NodeKind::BACKGROUND,
        {
            {   "color",    color.Tint()},
            {"strength", strength.value_}
    });
}

/**
 * @brief Build the terminal world node and publish only a successfully filtered environment.
 * @param color Authored tint or graph output.
 * @param strength Linear gain or a linked scalar.
 * @return Sky and lighting resource for a scene.
 * @throws std::invalid_argument For invalid bindings or radiance.
 * @throws std::domain_error For incompatible operators.
 * @throws std::out_of_range For a stale producer.
 */
std::shared_ptr<const Environment> ShaderGraph::Background(
    ShaderInput color,
    ShaderInput strength) {
    const auto root = BackgroundNode(std::move(color), std::move(strength));
    try {
        return CompileEnvironment(root);
    } catch (...) {
        Remove(root);
        throw;
    }
}

/**
 * @brief Return the visible part of the same publication as CompileWorld.
 * @param root World terminal or zero to reuse the last one.
 * @param size Requested working panorama dimensions.
 * @return Retained camera environment.
 * @throws std::invalid_argument For invalid dimensions, root or radiance.
 * @throws std::domain_error For unsupported operators.
 * @throws std::out_of_range For a removed or foreign handle.
 */
std::shared_ptr<const Environment> ShaderGraph::CompileEnvironment(
    ShaderNodeId root,
    PixelSize    size) const {
    return CompileWorld(root, size).background_;
}

/**
 * @brief Reuse an unchanged world even when unrelated material nodes have been edited.
 * @param root World Output or Background handle, zero for the previous successful root.
 * @param size Requested working panorama dimensions.
 * @return A retained sky and its filtered lighting.
 * @throws std::invalid_argument For an invalid root, resolution or radiance.
 * @throws std::domain_error For mesh-only graph operators.
 * @throws std::out_of_range For a removed or foreign handle.
 */
WorldLighting ShaderGraph::CompileWorld(ShaderNodeId root, PixelSize size) const {
    if (!root) {
        root = world_ ? world_->root_ : 0;
    }
    if (!root || (Get(root).type_ != "background" && Get(root).type_ != "outputWorld")) {
        throw std::invalid_argument("Expected a World Output or Background node");
    }
    if (size.width_ <= 0 || size.height_ <= 0 || size.width_ > 4096 || size.height_ > 4096) {
        throw std::invalid_argument("Invalid world panorama dimensions");
    }
    RefreshGroups(true);
    const bool cached =
        world_ && world_->fields_.background_ && world_->root_ == root && world_->size_ == size;
    if (cached && world_->epoch_ == revision_) {
        return world_->fields_;
    }
    const auto program  = Freeze(root);
    const auto revision = program->nodes_.back().revision_;
    if (cached && world_->revision_ == revision) {
        world_->epoch_ = revision_;
        return world_->fields_;
    }

    /*
     * Finish both fields before replacing the last successful publication.
     * A failed edit cannot pair a new camera sky with the preceding lighting.
     */
    Detail::WorldCache next;
    next.root_               = root;
    next.size_               = size;
    next.revision_           = revision;
    next.epoch_              = revision_;
    const bool  split        = UsesCameraRay(program->nodes_);
    const auto* previous     = cached ? world_.get() : nullptr;
    next.fields_.background_ = BakeWorld(program->nodes_, true, previous, next);
    if (split) {
        next.fields_.lighting_ = BakeWorld(program->nodes_, false, previous, next);
    } else {
        next.fields_.lighting_ = next.fields_.background_;
        next.lighting_         = next.background_;
    }
    if (!world_) {
        world_ = std::make_unique<Detail::WorldCache>();
    }
    *world_ = std::move(next);
    if (groups_) {
        groups_->world_ = program->source_;
    }
    return world_->fields_;
}

}  // namespace XOS::Nerion
