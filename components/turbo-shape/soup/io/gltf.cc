/**
 * @file gltf.cc
 * @brief Static glTF 2.0 mesh primitives, scene transforms and embedded buffers.
 */

#include "codec.h"

#include "json.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Alphabet used by binary data URIs.
 */
constexpr Text kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/**
 * @brief Encodes complete binary bytes for a self-contained text scene.
 * @param bytes Binary input.
 * @return Padded base64 string.
 */
std::string Encode(Text bytes) {
    std::string output;
    output.reserve((bytes.size() + 2) / 3 * 4);
    uint32_t bits = 0;
    unsigned size = 0;
    for (unsigned char c : bytes) {
        bits = (bits << 8) | c;
        size += 8;
        while (size >= 6) {
            size -= 6;
            output += kAlphabet[(bits >> size) & 63];
        }
    }
    if (size) {
        output += kAlphabet[(bits << (6 - size)) & 63];
    }
    while (output.size() % 4) {
        output += '=';
    }
    return output;
}

/**
 * @brief Decodes one embedded buffer, disallowing implicit filesystem and network lookups.
 * @param uri Data URI from the scene.
 * @return Owned bytes.
 */
std::string Decode(Text uri) {
    const auto header = Take(uri, ',');
    Check(
        header.starts_with("data:") && header.ends_with(";base64") && uri.size() % 4 == 0,
        "Expected embedded glTF data URI");
    std::string bytes;
    bytes.reserve(uri.size() / 4 * 3);
    uint32_t bits = 0;
    unsigned size = 0;
    for (char c : uri) {
        if (c == '=') {
            break;
        }
        const auto index = kAlphabet.find(c);
        Check(index != Text::npos, "Invalid base64");
        bits = (bits << 6) | uint32_t(index);
        size += 6;
        if (size >= 8) {
            size -= 8;
            bytes.push_back(char(bits >> size));
        }
    }
    return bytes;
}

/**
 * @brief Represents a checked strided accessor into an immutable model buffer.
 */
struct Accessor {
    /**
     * @brief Containing buffer view, scalar code, record count and byte offsets.
     */
    Text     bytes_;
    uint32_t type_, count_, offset_, stride_;

    /**
     * @brief Validates the full last record before traversal.
     * @param root Parsed scene.
     * @param buffers Decoded buffers.
     * @param index Accessor index.
     * @param points Expect float positions instead of integer indices.
     */
    Accessor(const Json& root, const std::vector<Text>& buffers, uint32_t index, bool points) {
        const auto&  a    = root.Get("accessors").children_.at(index);
        const auto&  view = root.Get("bufferViews").children_.at(a.Index("bufferView", UINT32_MAX));
        const auto   buffer = buffers.at(view.Index("buffer", UINT32_MAX));
        const size_t start = view.Index("byteOffset"), length = view.Index("byteLength");
        Check(
            start + length <= buffer.size() && !a.Find("sparse"),
            "Invalid or sparse glTF accessor");
        bytes_           = buffer.substr(start, length);
        type_            = a.Index("componentType");
        count_           = a.Index("count");
        offset_          = a.Index("byteOffset");
        const auto shape = a.Get("type").value_;
        Check(
            points ? (shape == "VEC3" && type_ == 5126)
                   : (shape == "SCALAR" && (type_ == 5121 || type_ == 5123 || type_ == 5125)),
            "Unsupported glTF component type");
        const size_t width = points ? 12 : type_ == 5121 ? 1 : type_ == 5123 ? 2 : 4;
        stride_            = view.Index("byteStride", width);
        Check(
            stride_ >= width && count_ &&
                uint64_t(count_ - 1) * stride_ + offset_ + width <= length,
            "Invalid glTF stride or count");
    }

    /**
     * @brief Decodes a scalar integer index in its declared width.
     * @param i Zero-based element.
     * @return Vertex number relative to the current primitive.
     */
    uint32_t Id(size_t i) const {
        const size_t pos = offset_ + i * stride_;
        if (type_ == 5121) {
            return Read<uint8_t>(bytes_, pos);
        }
        if (type_ == 5123) {
            return Read<uint16_t>(bytes_, pos);
        }
        return Read<uint32_t>(bytes_, pos);
    }
};

/**
 * @brief Composes one column-major node matrix or translation, rotation and scale.
 * @param node Scene node.
 * @return Local affine transform.
 */
glm::dmat4 Local(const Json& node) {
    glm::dmat4 m(1);
    const auto load = [&](const Json& values, auto& destination, size_t count) {
        Check(values.children_.size() == count);
        for (size_t i = 0; i < count; ++i) {
            destination[i] = Number<double>(values.children_[i].value_);
        }
    };
    if (const auto matrix = node.Find("matrix")) {
        std::array<double, 16> values;
        load(*matrix, values, 16);
        for (size_t i = 0; i < values.size(); ++i) {
            m[i / 4][i % 4] = values[i];
        }
        Check(m[0][3] == 0 && m[1][3] == 0 && m[2][3] == 0 && m[3][3] == 1);
        return m;
    }
    glm::dvec3 t(0), s(1);
    glm::dvec4 r(0, 0, 0, 1);
    if (const auto value = node.Find("translation")) {
        load(*value, t, 3);
    }
    if (const auto value = node.Find("scale")) {
        load(*value, s, 3);
    }
    if (const auto value = node.Find("rotation")) {
        load(*value, r, 4);
    }
    const auto q = glm::normalize(glm::dquat(r.w, r.x, r.y, r.z));
    return glm::translate(m, t) * glm::mat4_cast(q) * glm::scale(m, s);
}

}

/**
 * @brief Flattens the default static scene while preserving winding under reflections.
 * @param bytes GLB chunks or UTF-8 glTF JSON.
 * @param format Input encoding.
 * @param mesh Geometry accumulated under the element budget.
 */
void LoadGltf(Text bytes, SoupFormat format, Geometry& mesh) {
    Text json = bytes, bin;
    if (format == SoupFormat::GLB) {
        Check(
            bytes.starts_with("glTF") && Read<uint32_t>(bytes, 4) == 2 &&
                Read<uint32_t>(bytes, 8) == bytes.size(),
            "Invalid GLB header");
        bytes.remove_prefix(12);
        json = {};
        while (!bytes.empty()) {
            const auto length = Read<uint32_t>(bytes, 0), type = Read<uint32_t>(bytes, 4);
            bytes.remove_prefix(8);
            Check(length % 4 == 0 && length <= bytes.size());
            if (type == 0x4e4f534a) {
                Check(json.empty());
                json = bytes.substr(0, length);
            } else if (type == 0x004e4942) {
                Check(bin.empty() && !json.empty());
                bin = bytes.substr(0, length);
            }
            bytes.remove_prefix(length);
        }
    }
    const auto root = Json::Parse(json);
    Check(
        Word(json).empty() && root.Get("asset").Get("version").value_ == "2.0",
        "Expected glTF 2.0");
    if (const auto ext = root.Find("extensionsRequired")) {
        Check(ext->children_.empty(), "Unsupported required glTF extension");
    }
    const auto&              descriptors = root.Get("buffers").children_;
    std::vector<std::string> owned(descriptors.size());
    std::vector<Text>        buffers;
    for (size_t i = 0; i < descriptors.size(); ++i) {
        const auto& buffer = descriptors[i];
        Text        data   = bin;
        if (const auto uri = buffer.Find("uri")) {
            owned[i] = Decode(uri->value_);
            data     = owned[i];
        } else {
            Check(i == 0 && !bin.empty());
        }
        const auto length = buffer.Index("byteLength");
        Check(length && length <= data.size());
        buffers.push_back(data.substr(0, length));
    }
    const auto& meshes = root.Get("meshes").children_;
    const auto  emit   = [&](uint32_t id, const glm::dmat4& m) {
        const double determinant = glm::determinant(glm::dmat3(m));
        Check(determinant != 0 && std::isfinite(determinant), "Singular glTF transform");
        for (const auto& primitive : meshes.at(id).Get("primitives").children_) {
            const auto mode = primitive.Index("mode", 4);
            Check(
                mode >= 4 && mode <= 6 && !primitive.Find("targets"), "Unsupported glTF primitive");
            const Accessor positions(
                root, buffers, primitive.Get("attributes").Index("POSITION", UINT32_MAX), true);
            const size_t base = mesh.points_.size();
            Check(base + positions.count_ <= mesh.limits_.max_elements_);
            for (size_t i = 0; i < positions.count_; ++i) {
                const auto p    = positions.offset_ + i * positions.stride_;
                const auto data = positions.bytes_;
                mesh.Add(glm::vec3(
                    m * glm::dvec4(
                            Read<float>(data, p),
                            Read<float>(data, p + 4),
                            Read<float>(data, p + 8),
                            1)));
            }
            const auto append = [&](size_t n, const auto& index) {
                Check(n >= 3 && (mode != 4 || n % 3 == 0));
                for (size_t i = 2; i < n; i += mode == 4 ? 3 : 1) {
                    auto a = index(mode == 6 ? 0 : i - 2), b = index(i - 1), c = index(i);
                    Check(a < positions.count_ && b < positions.count_ && c < positions.count_);
                    if ((determinant < 0) != (mode == 5 && i % 2)) {
                        std::swap(a, b);
                    }
                    mesh.Triangle(base + a, base + b, base + c);
                }
            };
            if (primitive.Find("indices")) {
                const Accessor indices(root, buffers, primitive.Index("indices"), false);
                append(indices.count_, [&](size_t i) { return indices.Id(i); });
            } else {
                append(positions.count_, [](size_t i) { return i; });
            }
        }
    };
    if (const auto nodes = root.Find("nodes")) {
        std::vector<bool> seen(nodes->children_.size());
        const auto        walk =
            [&](const auto& self, uint32_t id, const glm::dmat4& parent, size_t depth) -> void {
            Check(depth < 256 && !seen.at(id), "Invalid glTF node tree");
            seen[id]         = true;
            const auto& node = nodes->children_.at(id);
            Check(!node.Find("skin"), "Skinned meshes require a pose");
            const auto world = parent * Local(node);
            if (node.Find("mesh")) {
                emit(node.Index("mesh"), world);
            }
            if (const auto children = node.Find("children")) {
                for (const auto& child : children->children_) {
                    self(self, Number<uint32_t>(child.value_), world, depth + 1);
                }
            }
        };
        if (const auto scenes = root.Find("scenes")) {
            for (const auto& node :
                 scenes->children_.at(root.Index("scene")).Get("nodes").children_) {
                walk(walk, Number<uint32_t>(node.value_), glm::dmat4(1), 0);
            }
        } else {
            std::vector<bool> child(seen.size());
            for (const auto& node : nodes->children_) {
                if (const auto children = node.Find("children")) {
                    for (const auto& id : children->children_) {
                        child.at(Number<uint32_t>(id.value_)) = true;
                    }
                }
            }
            for (size_t i = 0; i < seen.size(); ++i) {
                if (!child[i]) {
                    walk(walk, i, glm::dmat4(1), 0);
                }
            }
            Check(std::find(seen.begin(), seen.end(), false) == seen.end());
        }
    } else {
        for (size_t i = 0; i < meshes.size(); ++i) {
            emit(i, glm::dmat4(1));
        }
    }
}

/**
 * @brief Emits a single indexed static mesh with aligned position and index views.
 * @param soup Borrowed geometry.
 * @param format Binary GLB or embedded text glTF.
 * @param triangles Validated triangle stream.
 * @param bytes Destination.
 */
void SaveGltf(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes) {
    const size_t points = 12 * soup.VerticesCount(), indices = 4 * triangles.size();
    Check(points + indices <= UINT32_MAX);
    std::string bin;
    bin.reserve(points + indices);
    auto low = soup.GetPosition(0), high = low;
    for (const auto& p : soup.Vertices().View()) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
        for (int k = 0; k < 3; ++k) {
            Put(bin, p[k]);
        }
    }
    for (auto id : triangles) {
        Put(bin, id);
    }
    const auto vector = [](const auto& p) {
        return "[" + Decimal(p.x) + "," + Decimal(p.y) + "," + Decimal(p.z) + "]";
    };
    auto json =
        std::string(
            R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":)") +
        Decimal(bin.size());
    if (format == SoupFormat::GLTF) {
        json += ",\"uri\":\"data:application/octet-stream;base64," + Encode(bin) + "\"";
    }
    json += R"(}],"bufferViews":[{"buffer":0,"byteLength":)" + Decimal(points) +
            R"(},{"buffer":0,"byteOffset":)" + Decimal(points) + R"(,"byteLength":)" +
            Decimal(indices);
    json += R"(}],"accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":)" +
            Decimal(soup.VerticesCount()) + R"(,"min":)" + vector(low) + R"(,"max":)" +
            vector(high);
    json += R"(},{"bufferView":1,"componentType":5125,"type":"SCALAR","count":)" +
            Decimal(triangles.size()) + "}]}";
    if (format == SoupFormat::GLTF) {
        bytes.swap(json);
        return;
    }
    while (json.size() % 4) {
        json += ' ';
    }
    Check(28 + json.size() + bin.size() <= UINT32_MAX);
    bytes = "glTF";
    Put<uint32_t>(bytes, 2);
    Put<uint32_t>(bytes, 28 + json.size() + bin.size());
    Put<uint32_t>(bytes, json.size());
    Put<uint32_t>(bytes, 0x4e4f534a);
    bytes += json;
    Put<uint32_t>(bytes, bin.size());
    Put<uint32_t>(bytes, 0x004e4942);
    bytes += bin;
}

}
