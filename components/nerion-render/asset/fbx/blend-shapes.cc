/**
 * @file blend-shapes.cc
 * @brief Decodes FBX sparse shape deltas and progressive channel percentages.
 */

#include "blend-shapes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Borrow the linked object when both the object kind and subtype match.
 * @param graph Source connection index.
 * @param link Connection to resolve.
 * @param type Object kind such as Geometry or Deformer.
 * @param subtype Required role within the object kind.
 * @return Linked object, or null for property links and other object types.
 */
const Element* LinkedObject(
    const Graph&      graph,
    const Connection& link,
    std::string_view  type,
    std::string_view  subtype) {
    const auto* object = link.property_.empty() ? graph.Object(link.object_, type) : nullptr;
    return object && object->String(2) == subtype ? object : nullptr;
}

/**
 * @brief Convert a shape value to the finite range used by the renderer.
 * @param value Authored or transformed value.
 * @return Finite float.
 */
float Float(double value) {
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
        throw std::invalid_argument("FBX blend shape exceeds the renderer's numeric range");
    }
    return static_cast<float>(value);
}

/**
 * @brief Read an optional numeric child array.
 * @param object Parent record.
 * @param name Child field name.
 * @return Decoded real values, or an empty array when the field is absent.
 */
std::vector<double> Numbers(const Element& object, std::string_view name) {
    const auto* field = object.Find(name);
    return field ? field->Numbers() : std::vector<double>{};
}

/**
 * @brief Transform a relative sparse delta without applying geometry translation.
 * @param source Real XYZ components in source connection order.
 * @param offset Index of this sparse entry.
 * @param transform Linear geometric or normal transform.
 * @param weight Relative per-point weight for Blender-style shape records.
 * @return Delta in the same coordinates as the base primitive.
 */
Vec3 Delta(
    std::span<const double> source,
    std::size_t             offset,
    const glm::dmat3&       transform,
    double                  weight) {
    const auto xyz   = source.subspan(offset * 3, 3);
    const auto value = transform * glm::dvec3{xyz[0], xyz[1], xyz[2]} * weight;
    return {Float(value.x), Float(value.y), Float(value.z)};
}

/**
 * @brief Append one shape to each linked geometry primitive using a reusable sparse lookup.
 * @param shape FBX Shape geometry with control-point indices and deltas.
 * @param name Channel or intermediate shape name in the public morph API.
 * @param points Control-point maps in primitive order.
 * @param normalScales Length corrections in primitive vertex order.
 * @param linear Baked linear transform for position deltas.
 * @param normalTransform Baked inverse transpose for normal deltas.
 * @param vertexWeights Optional exporter-specific percentages for each offset.
 * @param lookup Scratch table from original points to sparse indices, zero when unused.
 * @param primitives Per-material morph target lists that receive the new target.
 */
void AppendShape(
    const Element&                                shape,
    std::string_view                              name,
    std::span<const std::span<const std::size_t>> points,
    std::span<const std::span<const float>>       normalScales,
    const glm::mat3&                              linear,
    const glm::mat3&                              normalTransform,
    std::span<const double>                       vertexWeights,
    std::vector<std::size_t>&                     lookup,
    std::vector<std::vector<MorphTarget>>&        primitives) {
    const auto* indexField = shape.Find("Indexes");
    const auto  indices    = indexField ? indexField->Integers() : std::vector<std::int64_t>{};
    const auto  positions  = Numbers(shape, "Vertices");
    const auto  normals    = Numbers(shape, "Normals");
    if (positions.size() != indices.size() * 3 ||
        (!normals.empty() && normals.size() != positions.size()) ||
        (!vertexWeights.empty() && vertexWeights.size() != indices.size())) {
        throw std::invalid_argument("FBX blend shape has inconsistent sparse arrays");
    }

    // Decode the sparse deltas once, even if a source point has material or UV seams.
    const glm::dmat3  positionMatrix{linear};
    const glm::dmat3  normalMatrix{normalTransform};
    std::vector<Vec3> positionDeltas(indices.size());
    std::vector<Vec3> normalDeltas(normals.size() / 3);
    for (std::size_t offset = 0; offset < indices.size(); ++offset) {
        const auto authored = indices[offset];
        if (authored < 0 || static_cast<std::uint64_t>(authored) >= lookup.size()) {
            throw std::invalid_argument("FBX blend shape references a nonexistent control point");
        }
        const auto point = static_cast<std::size_t>(authored);
        if (lookup[point] != 0) {
            throw std::invalid_argument("FBX blend shape repeats a control point");
        }
        lookup[point]          = offset + 1;
        const double weight    = vertexWeights.empty() ? 1.0 : vertexWeights[offset] / 100.0;
        positionDeltas[offset] = Delta(positions, offset, positionMatrix, weight);
        if (!normals.empty()) {
            normalDeltas[offset] = Delta(normals, offset, normalMatrix, weight);
        }
    }

    for (std::size_t primitive = 0; primitive < points.size(); ++primitive) {
        auto& target   = primitives[primitive].emplace_back();
        target.name_   = name;
        const auto map = points[primitive];
        // Lazily allocate each dense stream so empty or unaffected primitives cost no GPU bytes.
        for (std::size_t vertex = 0; vertex < map.size(); ++vertex) {
            const auto entry = lookup[map[vertex]];
            if (entry == 0) {
                continue;
            }
            const auto position = positionDeltas[entry - 1];
            if (position.x_ != 0 || position.y_ != 0 || position.z_ != 0) {
                if (target.positions_.empty()) {
                    target.positions_.resize(map.size());
                }
                target.positions_[vertex] = position;
            }
            if (!normalDeltas.empty()) {
                const auto normal = normalDeltas[entry - 1];
                const auto scale  = normalScales[primitive][vertex];
                if (scale > 0 && (normal.x_ != 0 || normal.y_ != 0 || normal.z_ != 0)) {
                    if (target.normals_.empty()) {
                        target.normals_.resize(map.size());
                    }
                    // Keep the delta in units of the normalized transformed base normal.
                    target.normals_[vertex] = {
                        Float(double(normal.x_) * scale),
                        Float(double(normal.y_) * scale),
                        Float(double(normal.z_) * scale)};
                }
            }
        }
    }
    // Clear only the touched control points before decoding the next target.
    for (const auto point : indices) {
        lookup[static_cast<std::size_t>(point)] = 0;
    }
}

}  // namespace

/**
 * @brief Check whether the mesh carries a blend deformer through an object connection.
 * @param graph Source connection index.
 * @param geometry Mesh geometry ID.
 * @return Whether shape decoding and preservation of normal scales are needed.
 */
bool HasBlendShapes(const Graph& graph, std::int64_t geometry) {
    return std::ranges::any_of(graph.Children(geometry), [&](const auto& link) {
        return LinkedObject(graph, link, "Deformer", "BlendShape") != nullptr;
    });
}

/**
 * @brief Decode channel defaults and remap each shape to the rendered vertex streams.
 * @param graph Parsed FBX connections.
 * @param geometry Source mesh geometry ID.
 * @param pointCount Number of source control points.
 * @param points Original control points at each expanded vertex.
 * @param normalScales Length corrections in primitive vertex order.
 * @param linear Baked geometric rotation and scale.
 * @param normalTransform Inverse transpose of the baked transform.
 * @return Per-primitive deltas and shared control weights.
 */
BlendShapes BuildBlendShapes(
    const Graph&                                  graph,
    std::int64_t                                  geometry,
    std::size_t                                   pointCount,
    std::span<const std::span<const std::size_t>> points,
    std::span<const std::span<const float>>       normalScales,
    const glm::mat3&                              linear,
    const glm::mat3&                              normalTransform) {
    BlendShapes               result;
    std::vector<std::size_t>  lookup(pointCount);
    std::vector<MorphChannel> channels;
    std::vector<float>        defaults;
    result.targets_.resize(points.size());

    // BlendShape → BlendShapeChannel → Shape are object links. Skin and property links are
    // unrelated.
    for (const auto& deformerLink : graph.Children(geometry)) {
        const auto* deformer = LinkedObject(graph, deformerLink, "Deformer", "BlendShape");
        if (!deformer) {
            continue;
        }
        for (const auto& channelLink : graph.Children(deformerLink.object_)) {
            const auto* channel = LinkedObject(graph, channelLink, "Deformer", "BlendShapeChannel");
            if (!channel) {
                continue;
            }
            std::vector<std::pair<float, const Element*>> shapes;
            for (const auto& link : graph.Children(channelLink.object_)) {
                if (const auto* shape = LinkedObject(graph, link, "Geometry", "Shape")) {
                    shapes.emplace_back(1.0f, shape);
                }
            }
            if (shapes.empty()) {
                continue;
            }
            if (shapes.size() > MorphWeights::capacity_ - defaults.size()) {
                throw std::length_error("FBX morph target count exceeds the supported limit");
            }

            const auto weights = Numbers(*channel, "FullWeights");
            // Older Blender files store a percentage per sparse point in single-shape channels.
            // A single weighted point needs the header to disambiguate its one-entry array.
            const auto* singleShapeIndices =
                shapes.size() == 1 ? shapes.front().second->Find("Indexes") : nullptr;
            const bool singleBlenderWeight = weights.size() == 1 && weights.front() != 100 &&
                                             graph.Creator().starts_with("Blender") &&
                                             singleShapeIndices &&
                                             singleShapeIndices->Integers().size() == 1;
            const bool vertexWeights =
                shapes.size() == 1 && (weights.size() > 1 || singleBlenderWeight);
            if (!vertexWeights && !weights.empty()) {
                if (weights.size() != shapes.size()) {
                    throw std::invalid_argument(
                        "FBX progressive shape count does not match FullWeights");
                }
                for (std::size_t i = 0; i < shapes.size(); ++i) {
                    shapes[i].first = Float(weights[i] / 100.0);
                }
                std::ranges::sort(shapes, {}, &decltype(shapes)::value_type::first);
            }

            MorphChannel mapping{defaults.size(), {}};
            for (std::size_t index = 0; index < shapes.size(); ++index) {
                const auto& [threshold, shape] = shapes[index];
                mapping.thresholds_.push_back(threshold);
                const bool control = index + 1 == shapes.size();
                const auto name =
                    control && !Name(*channel).empty() ? Name(*channel) : Name(*shape);
                const auto perPoint =
                    vertexWeights ? std::span{weights} : std::span<const double>{};
                AppendShape(
                    *shape,
                    name,
                    points,
                    normalScales,
                    linear,
                    normalTransform,
                    perPoint,
                    lookup,
                    result.targets_);
                defaults.push_back(
                    control ? Float(Number(*channel, "DeformPercent", 0) / 100.0) : 0);
            }
            // Ordinary 100% single-shape channels use the direct morph path shared with glTF.
            result.bindings_.emplace_back(channelLink.object_, defaults.size() - 1);
            if (shapes.size() > 1 || shapes.front().first != 1) {
                channels.emplace_back(std::move(mapping));
            }
        }
    }

    if (!defaults.empty()) {
        result.weights_ = std::make_shared<MorphWeights>(defaults.size(), std::move(channels));
        result.weights_->Set(defaults);
    }
    return result;
}

}  // namespace XOS::Nerion::Detail::fbx
