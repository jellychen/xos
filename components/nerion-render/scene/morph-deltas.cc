/**
 * @file morph-deltas.cc
 * @brief Packs immutable vertex displacement streams and sparse per-frame influences.
 */

#include "morph-deltas.h"

#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Shader sentinel meaning that a target has no deltas for this attribute.
 */
constexpr auto absent = std::numeric_limits<std::uint32_t>::max();

/**
 * @brief Tag a mesh RGBA record while preserving all three vector offsets of ordinary targets.
 */
constexpr auto colorRecord = absent - 1;

/**
 * @brief Tag the leading record that scales base RGB before adding any morph deltas.
 */
constexpr auto tintRecord = absent - 2;

/**
 * @brief Visit existing attribute arrays in their exact packed order.
 * @param target Render target receiving the pass output.
 * @return Views of the source morph streams in shader attribute order.
 */
auto Attributes(const MorphTarget& target) {
    return std::array{
        std::span{target.positions_}, std::span{target.normals_}, std::span{target.tangents_}};
}

/**
 * @brief Compute target offsets in the same order as the immutable backend atlas.
 * @param geometry Geometry contributing the target streams.
 * @param visit Receives the target index and four native offsets.
 * @throws std::length_error When a GPU offset would reach a reserved record tag.
 */
void VisitMorphOffsets(const Geometry& geometry, const auto& visit) {
    /*
     * Empty streams consume no atlas space and have an explicit shader sentinel.
     */
    std::uint32_t offset    = 0;
    const auto    addStream = [&](std::size_t size) {
        if (!size) {
            return absent;
        }
        if (size >= tintRecord - offset) {
            throw std::length_error("Morph displacement offsets exceed the GPU layout range");
        }
        const auto first = offset;
        offset += static_cast<std::uint32_t>(size);
        return first;
    };

    /*
     * The original order determines both the stream address and FP32 accumulation order.
     */
    const auto targets = geometry.MorphTargets();
    for (std::size_t index = 0; index < targets.size(); ++index) {
        const auto& target = targets[index];
        visit(
            index,
            glm::uvec4{
                addStream(target.positions_.size()),
                addStream(target.normals_.size()),
                addStream(target.tangents_.size()),
                addStream(target.colors_.size())});
    }
}

/**
 * @brief Emit the backend's vector and optional RGBA records for one active target.
 * @param active Owned pose records being collected.
 * @param target Attribute offsets in position, normal, tangent and RGBA order.
 * @param value Nonzero resolved influence, in shader accumulation order.
 * @param points Whether the normal lane carries RGBA for this primitive.
 */
void AppendMorph(MorphInfluences& active, const glm::uvec4& target, float value, bool points) {
    /*
     * Meshes can morph normals and RGBA independently. Points use the normal lane for RGBA.
     */
    const auto normal = points ? target.w : target.y;
    const auto weight = std::bit_cast<std::uint32_t>(value);
    if (target.x != absent || normal != absent || target.z != absent) {
        active.emplace_back(target.x, normal, target.z, weight);
    }
    if (!points && target.w != absent) {
        active.emplace_back(absent, target.w, colorRecord, weight);
    }
}

/**
 * @brief Check whether flushing the input or result in a native shader could change the pose.
 * @param value Component in the float32 vertex layout.
 * @return True for zero and finite normal values.
 */
bool ShaderFloat(float value) noexcept {
    return value == 0 ||
           (std::isfinite(value) && std::abs(value) >= std::numeric_limits<float>::min());
}

/**
 * @brief Apply one channel only when fused and separate shader operations agree.
 * @param value Base component updated on success.
 * @param delta Displacement component read from a target.
 * @param weight Resolved target coefficient.
 * @return False when this pose must use the device's original arithmetic.
 */
bool AccumulateMorph(float& value, float delta, float weight) noexcept {
    if (!ShaderFloat(value) || !ShaderFloat(delta)) {
        return false;
    }
    /*
     * The double product is exact for two float32 operands, forcing an explicit split rounding.
     */
    constexpr double kMax    = std::numeric_limits<float>::max();
    const double     product = double(delta) * weight;
    if (std::abs(product) > kMax) {
        return false;
    }
    const float  rounded = static_cast<float>(product);
    const double sum     = double(value) + rounded;
    if (!ShaderFloat(rounded) || std::abs(sum) > kMax) {
        return false;
    }
    const auto separate = static_cast<float>(sum);
    if (!ShaderFloat(separate) ||
        std::bit_cast<std::uint32_t>(separate) !=
            std::bit_cast<std::uint32_t>(std::fma(delta, weight, value))) {
        return false;
    }
    value = separate;
    return true;
}

/**
 * @brief Apply a single multiplication as used by the base RGB prefix record.
 * @param value Color channel updated on success.
 * @param factor Float32 tint factor decoded from the packed record.
 * @return True when the multiplication is well defined with or without subnormal flushing.
 */
bool MultiplyMorphColor(float& value, float factor) noexcept {
    const double product = double(value) * factor;
    if (!ShaderFloat(value) || !ShaderFloat(factor) ||
        std::abs(product) > std::numeric_limits<float>::max()) {
        return false;
    }
    value = static_cast<float>(product);
    return ShaderFloat(value);
}

}  // namespace

/**
 * @brief Find a color record in the current mesh pose.
 * @param records Active influence records.
 * @return True when the instance tint must be applied before processing the pose.
 */
bool HasMorphColor(std::span<const glm::uvec4> records) noexcept {
    return std::ranges::any_of(
        records, [](const glm::uvec4& record) { return record.z == colorRecord; });
}

/**
 * @brief Borrow just the active positional data from the native morph layout.
 * @param geometry Source of relative position deltas and immutable attribute offsets.
 * @param records Trivially captured influence records using that geometry.
 * @return Positional inputs without copying any vertex stream or reading live weights.
 */
PositionMorphs DecodePositionMorphs(const Geometry& geometry, std::span<const glm::uvec4> records) {
    PositionMorphs result;
    if (records.empty()) {
        return result;
    }
    VisitMorphOffsets(geometry, [&](std::size_t target, const glm::uvec4& offsets) {
        if (offsets.x == absent) {
            return;
        }
        /*
         * Position offsets are monotonic. Skip the base tint, RGBA and vector-only records.
         */
        while (!records.empty() && (records.front().z == tintRecord ||
                                    records.front().x == absent || records.front().x < offsets.x)) {
            records = records.subspan(1);
        }
        if (!records.empty() && records.front().x == offsets.x) {
            result.emplace_back(
                std::span{geometry.MorphTargets()[target].positions_},
                std::bit_cast<float>(records.front().w));
            records = records.subspan(1);
        }
    });
    return result;
}

/**
 * @brief Encode the additional RGB multiplier on the base vertex in the leading record.
 * @param records Active influence records to prefix.
 * @param geometry Geometry describing which authored colors use absolute weighting.
 * @param weights Resolved coefficients in that geometry's target order.
 * @param tint Instance RGB used by the base vertex before morphing.
 */
void PrependMorphColorTint(
    MorphInfluences&       records,
    const Geometry&        geometry,
    std::span<const float> weights,
    Vec3                   tint) {
    /*
     * Deltas already subtract the untinted base for absolute targets. Correct its share so
     * B * (tint * (1 - sum) + sum) + sum((T - B) * w) matches the tinted absolute blend.
     */
    const double sum  = geometry.SumAbsoluteMorphColorWeights(weights);
    const auto   bits = [sum](float channel) {
        return std::bit_cast<std::uint32_t>(static_cast<float>(channel * (1 - sum) + sum));
    };
    records.insert(
        records.begin(), glm::uvec4{bits(tint.x_), bits(tint.y_), tintRecord, bits(tint.z_)});
}

/**
 * @brief Return the number of RGBA32F elements needed by the supplied attribute streams.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @return Number of RGBA32F elements required by the packed streams.
 */
std::size_t MorphTexelCount(const Geometry& geometry) {
    std::size_t count = 0;
    for (const auto& target : geometry.MorphTargets()) {
        for (const auto size :
             {target.positions_.size(),
              target.normals_.size(),
              target.tangents_.size(),
              target.colors_.size()}) {
            if (size >= tintRecord - count) {
                throw std::length_error("Morph displacement offsets exceed the GPU layout range");
            }
            count += size;
        }
    }
    return count;
}

/**
 * @brief Pack existing position, normal, tangent and RGBA streams once per target.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @param destination Caller-provided storage receiving the result.
 */
void PackMorphDeltas(const Geometry& geometry, std::span<glm::vec4> destination) {
    auto output = destination.begin();
    for (const auto& target : geometry.MorphTargets()) {
        for (const auto stream : Attributes(target)) {
            output = std::ranges::transform(stream, output, [](Vec3 delta) {
                         return glm::vec4{delta.x_, delta.y_, delta.z_, 0};
                     }).out;
        }
        output = std::ranges::transform(target.colors_, output, [](Color delta) {
                     return glm::vec4{delta.r_, delta.g_, delta.b_, delta.a_};
                 }).out;
    }
}

/**
 * @brief Compute only active channels while preserving the submitted vertex and index order.
 * @param geometry Base mesh whose targets back the original raster packet.
 * @param records Active vectors and tagged color records in shader order.
 * @param preserveSkin Retain joint weights for later CPU skinning.
 * @return Immutable raster substitute, or null for incompatible arithmetic or input.
 */
std::shared_ptr<const Geometry>
BakeMeshMorph(const Geometry& geometry, std::span<const glm::uvec4> records, bool preserveSkin) {
    if (records.empty() || geometry.Topology() != PrimitiveTopology::TRIANGLES ||
        (!preserveSkin && !geometry.SkinVertices().empty())) {
        return {};
    }
    const auto          base = geometry.Vertices();
    const auto          rgba = geometry.Colors();
    std::vector<Vertex> vertices{base.begin(), base.end()};
    std::vector<Color>  colors{rgba.begin(), rgba.end()};
    if (records.front().z == tintRecord) {
        /*
         * The original mesh already has a white base stream when a color target needs one.
         */
        const auto tint = records.front();
        for (auto& color : colors) {
            if (!MultiplyMorphColor(color.r_, std::bit_cast<float>(tint.x)) ||
                !MultiplyMorphColor(color.g_, std::bit_cast<float>(tint.y)) ||
                !MultiplyMorphColor(color.b_, std::bit_cast<float>(tint.w))) {
                return {};
            }
        }
        records = records.subspan(1);
    }

    /*
     * Walk the immutable streams once. No dense copy of inactive target data is needed.
     */
    constexpr std::array kMember{&Vertex::position_, &Vertex::normal_, &Vertex::tangent_};
    std::size_t          offset = 0;
    for (const auto& target : geometry.MorphTargets()) {
        const auto streams = Attributes(target);
        glm::uvec3 axes{absent};
        for (unsigned lane = 0; lane < streams.size(); ++lane) {
            if (!streams[lane].empty()) {
                axes[lane] = static_cast<std::uint32_t>(offset);
                offset += streams[lane].size();
            }
        }
        if (!records.empty() && axes != glm::uvec3{absent} && glm::uvec3{records.front()} == axes) {
            const auto weight = std::bit_cast<float>(records.front().w);
            if (!ShaderFloat(weight)) {
                return {};
            }
            for (unsigned lane = 0; lane < streams.size(); ++lane) {
                for (std::size_t vertex = 0; vertex < streams[lane].size(); ++vertex) {
                    const auto& delta = streams[lane][vertex];
                    auto&       value = vertices[vertex].*kMember[lane];
                    if (!AccumulateMorph(value.x_, delta.x_, weight) ||
                        !AccumulateMorph(value.y_, delta.y_, weight) ||
                        !AccumulateMorph(value.z_, delta.z_, weight)) {
                        return {};
                    }
                }
            }
            records = records.subspan(1);
        }
        if (!records.empty() && !target.colors_.empty() && records.front().z == colorRecord &&
            records.front().y == offset) {
            const auto weight = std::bit_cast<float>(records.front().w);
            if (colors.size() != vertices.size() || !ShaderFloat(weight)) {
                return {};
            }
            for (std::size_t vertex = 0; vertex < colors.size(); ++vertex) {
                const auto& delta = target.colors_[vertex];
                auto&       value = colors[vertex];
                if (!AccumulateMorph(value.r_, delta.r_, weight) ||
                    !AccumulateMorph(value.g_, delta.g_, weight) ||
                    !AccumulateMorph(value.b_, delta.b_, weight) ||
                    !AccumulateMorph(value.a_, delta.a_, weight)) {
                    return {};
                }
            }
            records = records.subspan(1);
        }
        offset += target.colors_.size();
    }
    if (!records.empty()) {
        return {};
    }
    const auto indices = geometry.Indices();
    const auto uvs     = geometry.SecondaryUvs();
    const auto skin    = geometry.SkinVertices();
    return std::make_shared<const Geometry>(
        std::move(vertices),
        std::vector<std::uint32_t>{indices.begin(), indices.end()},
        std::vector<SkinVertex>{skin.begin(), skin.end()},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{uvs.begin(), uvs.end()},
        std::move(colors));
}

/**
 * @brief Index the attribute streams in the same order as PackMorphDeltas().
 * @param geometry Geometry contributing the immutable targets.
 * @throws std::length_error When a native offset would reach the reserved record tags.
 */
MorphLayout::MorphLayout(const Geometry& geometry)
    : points_(geometry.Topology() == PrimitiveTopology::POINTS) {
    streams_.reserve(geometry.MorphTargets().size());
    VisitMorphOffsets(
        geometry, [&](std::size_t, const glm::uvec4& offsets) { streams_.push_back(offsets); });
}

/**
 * @brief Apply a pose's coefficients without rescanning the target vertex descriptors.
 * @param values Resolved coefficients in the same order as the prepared targets.
 * @return Sparse records in the attribute and accumulation order used by the shaders.
 */
MorphInfluences MorphLayout::Capture(std::span<const float> values) const {
    MorphInfluences active;
    for (std::size_t i = 0; i < streams_.size(); ++i) {
        /*
         * Most key-shape interpolation activates only two targets. Skip inactive fetches.
         */
        if (values[i] != 0) {
            AppendMorph(active, streams_[i], values[i], points_);
        }
    }
    return active;
}

/**
 * @brief Pack a single pose for an independently collected primitive.
 * @param geometry Geometry defining the native atlas layout.
 * @param values Resolved weight per target in geometry order.
 * @return Owned influences for the primitive's DrawPose.
 */
MorphInfluences ActiveMorphs(const Geometry& geometry, std::span<const float> values) {
    MorphInfluences active;
    const bool      points = geometry.Topology() == PrimitiveTopology::POINTS;
    /*
     * A standalone pose can pack directly with no intermediate target layout.
     */
    VisitMorphOffsets(geometry, [&](std::size_t index, const glm::uvec4& offsets) {
        if (values[index] != 0) {
            AppendMorph(active, offsets, values[index], points);
        }
    });
    return active;
}

}  // namespace XOS::Nerion::Detail
