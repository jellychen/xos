/**
 * @file obj-loader.cc
 * @brief Builds native mesh, line and point drawables from Wavefront OBJ records.
 */

#include "obj-loader.h"
#include "mtl-library.h"
#include "wavefront-text.h"
#include "../geometry/triangulate.h"
#include "../../renderable/line.h"
#include "../../renderable/points.h"
#include "../../scene/mesh.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Resolved position, texture coordinate and normal indices in OBJ field order.
 */
using Corner = std::array<int, 3>;

/**
 * @brief Convert an absolute or relative OBJ reference to a zero-based index.
 * @param text One signed integer field in a point, line or face record.
 * @param count Number of available entries in the referenced attribute array.
 * @return Resolved index in that array.
 */
int ParseIndex(std::string_view text, std::size_t count) {
    // from_chars accepts a leading minus, but its integer grammar excludes a leading plus.
    if (text.starts_with('+') && text.size() > 1 && text[1] >= '0' && text[1] <= '9') {
        text.remove_prefix(1);
    }
    int        value  = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    const auto index =
        value < 0 ? static_cast<std::int64_t>(count) + value : static_cast<std::int64_t>(value) - 1;
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || index < 0 ||
        static_cast<std::size_t>(index) >= count || index > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("OBJ index is outside its attribute array");
    }
    return static_cast<int>(index);
}

/**
 * @brief Decode the position and optional UV and normal fields in a face or line reference.
 * @param expression Slash-separated corner reference as authored in the OBJ.
 * @param counts Attribute counts in field order. Lines support only positions and UVs.
 * @return Resolved indices and -1 for each omitted attribute.
 */
Corner ParseCorner(std::string_view expression, std::span<const std::size_t> counts) {
    Corner corner{-1, -1, -1};
    // OBJ indexes position, UV and normal separately. Missing slash fields leave the corresponding
    // attribute unset.
    for (std::size_t field = 0; field < counts.size(); ++field) {
        const auto separator = expression.find('/');
        const auto text      = expression.substr(0, separator);
        if (!text.empty()) {
            corner[field] = ParseIndex(text, counts[field]);
        }
        if (separator == std::string_view::npos) {
            break;
        }
        if (field + 1 == counts.size()) {
            throw std::invalid_argument("OBJ corner has too many index fields");
        }
        expression.remove_prefix(separator + 1);
    }
    if (corner[0] < 0) {
        throw std::invalid_argument("OBJ corner is missing a position");
    }
    return corner;
}

/**
 * @brief Adapt a named MTL tint and texture to the screen-sized OBJ point material.
 * @param source Declared material, or null for an unmaterialized point cloud.
 * @param vertexColors Whether the source supplies per-point RGB.
 * @return Point settings with the Three.js OBJLoader fallback sizes.
 */
PointsMaterial PointStyle(const MeshPhongMaterial* source, bool vertexColors) {
    PointsMaterial result;
    result.size_attenuation_ = false;
    result.vertex_colors_    = vertexColors;
    if (source) {
        result.size_        = 10;
        result.color_       = source->color_;
        result.map_         = source->map_;
        result.opacity_     = source->opacity_;
        result.transparent_ = source->transparent_;
    }
    return result;
}

/**
 * @brief Materialize per-face normals for displacement when an OBJ omits corner normals.
 * @param vertices Indexed positions, UVs and optional authored normals.
 * @param indices Triangles grouped by material and object.
 * @param colors Optional per-vertex colors that follow any expansion.
 */
void PrepareDisplacementNormals(
    std::vector<Vertex>&        vertices,
    std::vector<std::uint32_t>& indices,
    std::vector<Color>&         colors) {
    const auto needsNormal = [](const Vertex& vertex) {
        const auto normal = vertex.normal_;
        return normal.x_ == 0 && normal.y_ == 0 && normal.z_ == 0;
    };
    if (std::ranges::none_of(vertices, needsNormal)) {
        return;
    }
    const auto point = [&](std::uint32_t index) {
        const auto value = vertices[index].position_;
        return glm::vec3(value.x_, value.y_, value.z_);
    };
    std::vector<Vertex> expanded;
    std::vector<Color>  expandedColors;
    expanded.reserve(indices.size());
    if (!colors.empty()) {
        expandedColors.reserve(indices.size());
    }
    // Displacement executes before the fragment shader can derive a geometric normal. An OBJ
    // position can belong to multiple faces, so assign the fallback normal per triangle corner.
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        const auto a      = point(indices[i]);
        const auto cross  = glm::cross(point(indices[i + 1]) - a, point(indices[i + 2]) - a);
        const auto length = glm::length(cross);
        const auto normal = length > 0 ? cross / length : glm::vec3{0};
        for (std::size_t j = i; j < i + 3; ++j) {
            auto vertex = vertices[indices[j]];
            if (needsNormal(vertex)) {
                vertex.normal_ = {normal.x, normal.y, normal.z};
            }
            expanded.push_back(vertex);
            if (!colors.empty()) {
                expandedColors.push_back(colors[indices[j]]);
            }
        }
    }
    vertices = std::move(expanded);
    colors   = std::move(expandedColors);
    indices.clear();
}

}  // namespace

/**
 * @brief Decode a local OBJ into named groups of meshes, line segments and points.
 * @param path Path to a local Wavefront OBJ. Resolve referenced MTL files relative to this
 * file.
 * @return Scene group ready to pass to Scene::Add().
 */
std::shared_ptr<Group> OBJLoader::Load(const std::filesystem::path& path) const {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Could not open OBJ: " + path.string());
    }

    auto root   = std::make_shared<Group>();
    root->name_ = path.stem().string();
    std::shared_ptr<Group> group;
    Detail::MtlLibrary     materials;
    const auto             directory = path.parent_path();
    std::string            materialName;
    std::vector<Vec3>      positions, normals;
    std::vector<Vec2>      coordinates;
    // Allocate colors on demand so the ordinary OBJ path retains its compact vertex stream.
    std::vector<Color>              positionColors, vertexColors;
    constexpr Color                 white{1, 1, 1, 1};
    std::map<Corner, std::uint32_t> decoded;
    std::vector<Vertex>             vertices;
    std::vector<PointVertex>        points;
    std::vector<std::uint32_t>      indices, element;
    auto                            topology = PrimitiveTopology::TRIANGLES;

    // Batches share a material and topology. Flush in source order so a compound group retains
    // separate drawables for each consecutive set of faces, lines or points.
    const auto flush = [&] {
        if (indices.empty() && points.empty()) {
            return;
        }
        const auto*               material = materials.Find(materialName);
        std::shared_ptr<Object3D> node;
        if (topology == PrimitiveTopology::POINTS) {
            auto geometry = std::make_shared<const Geometry>(std::move(points));
            node          = std::make_shared<Points>(
                std::move(geometry), PointStyle(material, !positionColors.empty()));
            points.clear();
        } else {
            if (topology == PrimitiveTopology::TRIANGLES && material &&
                material->displacement_map_) {
                PrepareDisplacementNormals(vertices, indices, vertexColors);
            }
            auto geometry = std::make_shared<const Geometry>(
                topology,
                std::move(vertices),
                std::move(indices),
                std::vector<SkinVertex>{},
                std::vector<MorphTarget>{},
                std::vector<Geometry::SecondaryUv>{},
                std::move(vertexColors));
            if (topology == PrimitiveTopology::LINE_SEGMENTS) {
                LineBasicMaterial line;
                if (material) {
                    // OBJLoader carries the tint and opacity into its unlit line material.
                    // Retain authored line UVs on the geometry for application-provided maps.
                    line.color_       = material->color_;
                    line.opacity_     = material->opacity_;
                    line.transparent_ = material->transparent_;
                }
                node = std::make_shared<Line>(std::move(geometry), line);
            } else {
                static const MeshPhongMaterial fallback;
                node = std::make_shared<Mesh>(std::move(geometry), material ? *material : fallback);
            }
            vertices.clear();
            vertexColors.clear();
            indices.clear();
            decoded.clear();
        }
        node->name_ = materialName;
        (group ? *group : *root).Add(std::move(node));
    };
    const auto begin = [&](PrimitiveTopology next) {
        if (topology != next) {
            flush();
            topology = next;
        }
    };
    const auto appendPoint = [&](std::size_t index) {
        points.push_back(
            {positions[index], positionColors.empty() ? white : positionColors[index]});
    };
    const auto appendCorner = [&](const Corner& corner) {
        const auto existing = decoded.lower_bound(corner);
        if (existing != decoded.end() && existing->first == corner) {
            return existing->second;
        }
        if (vertices.size() == std::numeric_limits<std::uint32_t>::max()) {
            throw std::length_error("OBJ draw exceeds the index range");
        }
        const auto index = static_cast<std::uint32_t>(vertices.size());
        if (!positionColors.empty()) {
            vertexColors.resize(vertices.size(), white);
            vertexColors.push_back(positionColors[corner[0]]);
        }
        vertices.push_back({
            positions[corner[0]],
            corner[1] >= 0 ? coordinates[corner[1]] : Vec2{0, 1},
            corner[2] >= 0 ? normals[corner[2]] : Vec3{},
            {},
            0
        });
        decoded.emplace_hint(existing, corner, index);
        return index;
    };

    std::size_t lineNumber = 0;
    try {
        for (std::string line; Detail::ReadWavefrontLine(input, line, lineNumber);) {
            std::istringstream statement(std::move(line));
            std::string        record;
            statement >> record;
            if (record == "v" || record == "vn") {
                Vec3 value;
                if (!(statement >> value.x_ >> value.y_ >> value.z_) || !std::isfinite(value.x_) ||
                    !std::isfinite(value.y_) || !std::isfinite(value.z_)) {
                    throw std::invalid_argument("Invalid OBJ position or normal");
                }
                if (record == "vn") {
                    normals.push_back(value);
                } else {
                    positions.push_back(value);
                    Color color = white;
                    // Blender's RGB extension supplies three components after xyz. A lone
                    // homogeneous weight must not turn on the color attribute.
                    if (statement >> color.r_ >> color.g_ >> color.b_) {
                        color = {
                            Detail::DecodeWavefrontColor(color.r_),
                            Detail::DecodeWavefrontColor(color.g_),
                            Detail::DecodeWavefrontColor(color.b_),
                            1};
                        positionColors.resize(positions.size() - 1, white);
                    } else {
                        color = white;
                    }
                    if (!positionColors.empty() || color.r_ != 1 || color.g_ != 1 ||
                        color.b_ != 1) {
                        positionColors.push_back(color);
                    }
                }
            } else if (record == "vt") {
                Vec2 value;
                if (!(statement >> value.x_)) {
                    throw std::invalid_argument("Invalid OBJ texture coordinate");
                }
                statement >> value.y_;
                value.y_ = 1 - value.y_;
                coordinates.push_back(value);
            } else if (record == "o" || record == "g") {
                flush();
                group        = std::make_shared<Group>();
                group->name_ = Detail::WavefrontRemainder(statement);
                root->Add(group);
            } else if (record == "mtllib") {
                auto       name    = Detail::WavefrontRemainder(statement);
                const auto library = directory / Detail::WavefrontPath(name);
                if (!name.empty() && std::filesystem::is_regular_file(library)) {
                    materials.Load(library);
                } else if (!name.empty()) {
                    std::istringstream libraries(std::move(name));
                    while (libraries >> std::quoted(name, '"', '\0')) {
                        materials.Load(directory / Detail::WavefrontPath(name));
                    }
                }
            } else if (record == "usemtl") {
                flush();
                materialName = Detail::WavefrontRemainder(statement);
            } else if (record == "f" || record == "l") {
                const bool line = record == "l";
                begin(line ? PrimitiveTopology::LINE_SEGMENTS : PrimitiveTopology::TRIANGLES);
                const std::array counts{positions.size(), coordinates.size(), normals.size()};
                const auto       fields = std::span{counts}.first(line ? 2 : 3);
                element.clear();
                for (std::string token; statement >> token;) {
                    element.push_back(appendCorner(ParseCorner(token, fields)));
                }
                if (line) {
                    if (element.size() < 2) {
                        throw std::invalid_argument("OBJ line requires at least two vertices");
                    }
                    // Expand each statement's adjacency to index pairs. Adjacent records
                    // then batch together without a stray segment joining their endpoints.
                    for (std::size_t i = 1; i < element.size(); ++i) {
                        indices.push_back(element[i - 1]);
                        indices.push_back(element[i]);
                    }
                } else {
                    Detail::Triangulate(element, vertices, indices);
                }
            } else if (record == "p") {
                begin(PrimitiveTopology::POINTS);
                const auto first = points.size();
                for (std::string token; statement >> token;) {
                    appendPoint(ParseIndex(token, positions.size()));
                }
                if (points.size() == first) {
                    throw std::invalid_argument("OBJ point record requires at least one vertex");
                }
            }
        }
        if (input.bad()) {
            throw std::runtime_error("Reading the OBJ failed");
        }
        flush();
        if (!group && root->Children().empty() && !positions.empty()) {
            // Bare vertex-only files use the same one-pixel fallback as Three.js OBJLoader.
            topology = PrimitiveTopology::POINTS;
            materialName.clear();
            points.reserve(positions.size());
            for (std::size_t i = 0; i < positions.size(); ++i) {
                appendPoint(i);
            }
            flush();
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(
            path.string() + ":" + std::to_string(lineNumber) + ": " + error.what());
    }
    return root;
}

}  // namespace XOS::Nerion
