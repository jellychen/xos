/**
 * @file mesh-builder.cc
 * @brief Builds indexed triangles from FBX per-corner attributes and normalized skin weights.
 */

#include "mesh-builder.h"
#include "blend-shapes.h"
#include "skin-data.h"
#include "transform.h"
#include "../geometry/triangulate.h"
#include "../../scene/mesh.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Interpret an FBX UV, normal, or polygon-material layer.
 */
class Layer final {
public:

    /**
     * @brief Decode the mapping, direct values, and any indirection in the first layer.
     * @param layer Layer selected for the draw or copy.
     * @param values Values read by this operation.
     * @param indices Triangle or draw indices referenced by the operation.
     * @param width Width of the affected image or rendering region.
     */
    Layer(const Element* layer, std::string_view values, std::string_view indices, unsigned width)
        : width_(width) {
        if (!layer) {
            return;
        }
        const auto* mapping   = layer->Find("MappingInformationType");
        const auto* reference = layer->Find("ReferenceInformationType");
        mapping_              = mapping ? mapping->String() : "ByPolygonVertex";
        const auto* data      = layer->Find(values);
        if (data) {
            values_ = data->Numbers();
        }
        if (!values_.empty() && values_.size() % width_ != 0) {
            throw std::invalid_argument("FBX layer has an incomplete attribute");
        }
        if (reference &&
            (reference->String() == "IndexToDirect" || reference->String() == "Index")) {
            if (const auto* index = layer->Find(indices)) {
                indices_ = index->Integers();
            } else if (indices == "NormalsIndex") {
                if (const auto* alternate = layer->Find("NormalIndex")) {
                    indices_ = alternate->Integers();
                }
            }
        }
    }

    /**
     * @brief Borrow the attribute corresponding to one face corner, if supplied.
     * @param point Position in the coordinate space of the operation.
     * @param corner Polygon corner being read or emitted.
     * @param polygon Source polygon being processed.
     * @return Borrowed view of the selected attribute values.
     */
    [[nodiscard]] std::span<const double>
    At(std::size_t point, std::size_t corner, std::size_t polygon) const {
        if (values_.empty()) {
            return {};
        }
        std::size_t index{};
        if (mapping_ == "ByPolygonVertex") {
            index = corner;
        } else if (mapping_ == "ByVertex" || mapping_ == "ByVertice") {
            index = point;
        } else if (mapping_ == "ByPolygon") {
            index = polygon;
        } else if (mapping_ != "AllSame") {
            throw std::invalid_argument("Unsupported FBX polygon attribute mapping");
        }
        if (!indices_.empty()) {
            if (index >= indices_.size() || indices_[index] < 0) {
                throw std::invalid_argument("FBX attribute index is outside the index array");
            }
            index = static_cast<std::size_t>(indices_[index]);
        }
        if (index >= values_.size() / width_) {
            throw std::invalid_argument("FBX attribute index is outside the value array");
        }
        return std::span{values_}.subspan(index * width_, width_);
    }

private:

    /**
     * @brief Width of one unpacked element.
     */
    unsigned width_;

    /**
     * @brief Original mapping from an FBX control point, corner, or polygon.
     */
    std::string_view mapping_;

    /**
     * @brief Expanded attribute payload.
     */
    std::vector<double> values_;

    /**
     * @brief Optional index-to-direct lookup.
     */
    std::vector<std::int64_t> indices_;
};

/**
 * @brief Accumulate the triangles that reference one material slot.
 */
struct Primitive {
    /**
     * @brief UV and normal seams retain distinct vertices.
     */
    std::vector<Vertex> vertices_;
    /**
     * @brief Triangle indices after clipping polygon ears.
     */
    std::vector<std::uint32_t> indices_;
    /**
     * @brief Original control point for each vertex, used to expand deformations.
     */
    std::vector<std::size_t> points_;
    /**
     * @brief Base normal normalization factors for transforming authored normal deltas.
     */
    std::vector<float> normal_scales_;
};

/**
 * @brief Convert a finite numeric layer value without silently overflowing float coordinates.
 * @param value Source value used by the conversion or output written by the reader.
 * @return A float representation of the input attribute value.
 */
float Float(double value) {
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
        throw std::invalid_argument("FBX mesh coordinate exceeds the renderer's numeric range");
    }
    return static_cast<float>(value);
}

/**
 * @brief Read XYZ from a three-component point or attribute.
 * @param values Values read by this operation.
 * @return Three-component vector reconstructed from the source attributes.
 */
glm::vec3 XYZ(std::span<const double> values) {
    return {Float(values[0]), Float(values[1]), Float(values[2])};
}

/**
 * @brief Build vertex attributes for one FBX polygon corner.
 * @param point Position in the coordinate space of the operation.
 * @param corner Polygon corner being read or emitted.
 * @param polygon Source polygon being processed.
 * @param position Position in the coordinate space used by the operation.
 * @param normalTransform Transform for bringing imported normals into the output space.
 * @param normalLayer Source layer containing the imported normal data.
 * @param uvLayer Layer supplying the vertex texture coordinates.
 * @param normalScale Receives the factor used to normalize an authored transformed normal.
 * @return Packed renderer vertex with the selected attributes.
 */
Vertex BuildVertex(
    std::size_t      point,
    std::size_t      corner,
    std::size_t      polygon,
    const glm::vec3& position,
    const glm::mat3& normalTransform,
    const Layer&     normalLayer,
    const Layer&     uvLayer,
    float&           normalScale) {
    Vertex vertex;
    vertex.position_ = {position.x, position.y, position.z};
    if (const auto uv = uvLayer.At(point, corner, polygon); !uv.empty()) {
        vertex.uv_ = {Float(uv[0]), 1 - Float(uv[1])};
    }
    if (const auto normal = normalLayer.At(point, corner, polygon); !normal.empty()) {
        const auto  transformed = normalTransform * XYZ(normal);
        const float magnitude   = glm::length(transformed);
        if (magnitude > 0) {
            normalScale     = 1 / magnitude;
            const auto unit = transformed / magnitude;
            vertex.normal_  = {unit.x, unit.y, unit.z};
        }
    }
    return vertex;
}

}  // namespace

/**
 * @brief Attach the model's material groups and shared joint palettes to its scene node.
 * @param graph Connection index for the parsed FBX document.
 * @param nodes Mapping from FBX model IDs to scene nodes.
 * @param model FBX model whose attachments or authored transforms are used.
 * @param geometry Parsed FBX geometry record associated with the model.
 * @param materials Importer material library resolving connected material IDs.
 * @param morphBindings Animation destinations keyed by the original FBX channel IDs.
 */
void BuildMesh(
    const Graph&      graph,
    const ModelNodes& nodes,
    const Element&    model,
    const Element&    geometry,
    MaterialLibrary&  materials,
    MorphBindings&    morphBindings) {
    const auto* sourcePoints   = geometry.Find("Vertices");
    const auto* sourcePolygons = geometry.Find("PolygonVertexIndex");
    if (!sourcePoints || !sourcePolygons) {
        return;
    }
    const auto coordinates = sourcePoints->Numbers();
    const auto corners     = sourcePolygons->Integers();
    if (coordinates.empty() || coordinates.size() % 3 != 0 || corners.empty()) {
        throw std::invalid_argument("Invalid FBX point or polygon array");
    }
    const auto      transform = GeometricMatrix(model);
    const glm::mat3 linear{transform};
    const float     determinant = glm::determinant(linear);
    if (determinant == 0 || !std::isfinite(determinant)) {
        throw std::invalid_argument("FBX geometric transform is singular");
    }
    const auto             normalTransform = glm::transpose(glm::inverse(linear));
    std::vector<glm::vec3> positions;
    positions.reserve(coordinates.size() / 3);
    // Bake FBX geometric transforms into control points because they affect this mesh but not its
    // child nodes.
    for (std::size_t index = 0; index < coordinates.size(); index += 3) {
        positions.emplace_back(
            transform * glm::vec4{XYZ(std::span{coordinates}.subspan(index, 3)), 1});
    }
    const auto& node           = nodes.at(model.Integer());
    const auto  skin           = ReadSkin(graph, nodes, geometry.Integer(), node, positions.size());
    const bool  hasBlendShapes = HasBlendShapes(graph, geometry.Integer());
    const Layer normals{geometry.Find("LayerElementNormal"), "Normals", "NormalsIndex", 3};
    const Layer uv{geometry.Find("LayerElementUV"), "UV", "UVIndex", 2};
    const Layer slots{geometry.Find("LayerElementMaterial"), "Materials", "MaterialIndex", 1};
    std::vector<std::int64_t> materialIds;
    for (const auto& link : graph.Children(model.Integer())) {
        if (graph.Object(link.object_, "Material")) {
            materialIds.push_back(link.object_);
        }
    }
    std::map<std::size_t, Primitive> primitives;
    std::vector<std::uint32_t>       face;
    std::size_t                      polygon = 0;
    for (std::size_t begin = 0; begin < corners.size(); ++polygon) {
        // A negative index terminates its polygon; its bitwise complement is the control point.
        auto end = begin;
        while (end < corners.size() && corners[end] >= 0) {
            ++end;
        }
        if (end == corners.size()) {
            throw std::invalid_argument("Unterminated FBX polygon");
        }
        const auto   material     = slots.At(0, 0, polygon);
        const double authoredSlot = material.empty() ? 0 : material[0];
        if (authoredSlot >= std::numeric_limits<std::uint32_t>::max() || authoredSlot < -1 ||
            !std::isfinite(authoredSlot)) {
            throw std::invalid_argument("Invalid FBX material slot");
        }
        auto& primitive = primitives[static_cast<std::size_t>(std::max(0., authoredSlot))];
        face.clear();
        // Expand polygon corners before triangulation so discontinuous UVs and normals retain their
        // own vertices.
        for (std::size_t corner = begin; corner <= end; ++corner) {
            const auto authored = corners[corner];
            const auto point    = static_cast<std::size_t>(authored < 0 ? ~authored : authored);
            if (point >= positions.size() ||
                primitive.vertices_.size() >= std::numeric_limits<std::uint32_t>::max()) {
                throw std::invalid_argument("FBX polygon references a nonexistent control point");
            }
            // Drop immediately repeated points and explicit endpoint closure before ear clipping.
            if (!face.empty() && (point == primitive.points_[face.back()] ||
                                  (corner == end && point == primitive.points_[face.front()]))) {
                continue;
            }
            face.push_back(static_cast<std::uint32_t>(primitive.vertices_.size()));
            primitive.points_.push_back(point);
            float normalScale = 0;
            primitive.vertices_.push_back(BuildVertex(
                point,
                corner,
                polygon,
                positions[point],
                normalTransform,
                normals,
                uv,
                normalScale));
            if (hasBlendShapes) {
                primitive.normal_scales_.push_back(normalScale);
            }
        }
        if (face.size() >= 3) {
            const auto indexStart = primitive.indices_.size();
            Triangulate(face, primitive.vertices_, primitive.indices_, /*useFbxOrder=*/true);
            // Reverse triangle winding after triangulation so mirroring retains the same diagonals.
            if (determinant < 0) {
                for (std::size_t index = indexStart; index < primitive.indices_.size();
                     index += 3) {
                    std::swap(primitive.indices_[index + 1], primitive.indices_[index + 2]);
                }
            }
        }
        begin = end + 1;
    }
    BlendShapes shapes;
    if (hasBlendShapes) {
        // Read each progressive shape once before any material can consume its point map.
        std::vector<std::span<const std::size_t>> pointMaps;
        std::vector<std::span<const float>>       normalScales;
        for (const auto& [slot, primitive] : primitives) {
            if (!primitive.indices_.empty()) {
                pointMaps.emplace_back(primitive.points_);
                normalScales.emplace_back(primitive.normal_scales_);
            }
        }
        if (!pointMaps.empty()) {
            shapes = BuildBlendShapes(
                graph,
                geometry.Integer(),
                positions.size(),
                pointMaps,
                normalScales,
                linear,
                normalTransform);
            // One registration serves all material primitives of this geometry instance.
            for (const auto& [channel, target] : shapes.bindings_) {
                morphBindings.emplace(channel, std::pair{shapes.weights_, target});
            }
        }
    }
    // Split by the FBX material slot so each draw has a single shading model and texture set.
    std::size_t morphPrimitive = 0;
    for (auto& [slot, primitive] : primitives) {
        if (primitive.indices_.empty()) {
            continue;
        }
        std::vector<SkinVertex> skinVertices;
        if (skin.binding_) {
            skinVertices.reserve(primitive.points_.size());
            // Skin weights follow control points, even where shading attributes caused a point to
            // be duplicated.
            for (const auto point : primitive.points_) {
                skinVertices.push_back(skin.weights_[point]);
            }
        }
        auto triangles = std::make_shared<const Geometry>(
            std::move(primitive.vertices_),
            std::move(primitive.indices_),
            std::move(skinVertices),
            shapes.weights_ ? std::move(shapes.targets_[morphPrimitive++])
                            : std::vector<MorphTarget>{});
        const auto material = slot < materialIds.size() ? materialIds[slot] : 0;
        auto       mesh     = std::make_shared<Mesh>(std::move(triangles), materials.Get(material));
        mesh->name_         = Name(geometry).empty() ? node->name_ : std::string(Name(geometry));
        mesh->skin_         = skin.binding_;
        if (shapes.weights_) {
            mesh->SetMorphWeights(shapes.weights_);
        }
        node->Add(std::move(mesh));
    }
}

}  // namespace XOS::Nerion::Detail::fbx
