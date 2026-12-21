/**
 * @file post-graph.cc
 * @brief Compile a pointwise image transform independently of scene shading.
 */

#include "post-graph.h"
#include "../svm/nodes/expression.h"
#include "../core/parallel-work.h"
#include "../svm/compiled-graph.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Fold uniform branches and sample only nodes downstream of the image input.
 * @param output Final graph socket.
 * @param size Number of lattice samples along each axis.
 * @param white Upper bound of the RGB input cube.
 * @return Half-float LUT with red varying fastest.
 */
std::shared_ptr<const ColorLut>
PostGraph::Compile(const ShaderLink& output, unsigned size, float white) const {
    if (size < 2 || size > 256 || !std::isfinite(white) || white <= 0) {
        throw std::invalid_argument("Invalid postprocess color domain or resolution");
    }
    const auto                   link    = nodes_.Output(output, output.second);
    const auto                   program = nodes_.Freeze(link.first, link.second);
    const auto&                  nodes   = program->nodes_;
    std::vector<Detail::Operand> constants(nodes.size());
    std::vector<unsigned char>   varying(nodes.size());
    std::vector<std::size_t>     active;
    std::size_t                  image = nodes.size();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        if (node.id_ == image_) {
            image      = i;
            varying[i] = 1;
            continue;
        }
        if (node.spatial_ || node.type_ == "fresnel" || node.type_ == "layerWeight" ||
            node.type_ == "lightFalloff" || node.type_ == "lightPath" || node.image_ || node.ies_) {
            throw std::domain_error("Postprocess color graph cannot sample " + node.type_);
        }
        varying[i] = std::ranges::any_of(
            node.links_, [&](const auto& edge) { return varying[edge.second.first] != 0; });
        if (varying[i]) {
            active.push_back(i);
        } else {
            constants[i] = Detail::EvaluateExpression({node, constants}, {0, 0});
        }
    }

    /*
     * Resolve the requested socket through the same scalar and color conversions
     * used by a material. A disconnected image is a valid constant grade.
     */
    ShaderNode sink;
    sink.links_.emplace("color", program->terminal_);
    std::vector<Vec3> samples(size * size * size);
    const float       step = white / float(size - 1);
    Detail::ParallelForRanges(0u, size, 1u, [&](unsigned begin, unsigned end) {
        auto                           values = constants;
        const Detail::Inputs           inputs{sink, values};
        std::shared_ptr<const Texture> unused;
        for (unsigned z = begin; z < end; ++z) {
            for (unsigned y = 0; y < size; ++y) {
                auto* dst = samples.data() + (z * size + y) * size;
                for (unsigned x = 0; x < size; ++x) {
                    if (image < values.size()) {
                        values[image] = Color{x * step, y * step, z * step};
                    }
                    for (const auto i : active) {
                        values[i] = Detail::EvaluateExpression({nodes[i], values}, {0, 0});
                    }
                    const auto rgb = inputs.Tint("color", unused);
                    dst[x]         = {rgb.r_, rgb.g_, rgb.b_};
                }
            }
        }
    });
    return ColorLut::FromSamples(size, samples, {}, {white, white, white});
}

}  // namespace XOS::Nerion
