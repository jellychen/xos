/**
 * @file mesh-codec.cc
 * @brief Exchanges indexed meshes independently of editable curves and surface definitions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "scan.h"
#include "base/io/mesh/codec.h"
#include "solid/topo/body.h"

#include <algorithm>
#include <optional>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
namespace Model                    = XOS::TS::Detail::Model;
using Encoding                     = Model::Encoding;
constexpr std::size_t kMaxElements = 8u << 20;

/**
 * @brief Maps public format selectors to the kernel's shared encoding descriptors.
 * @param format Requested or detected format.
 * @return Empty for a non-mesh encoding.
 */
std::optional<Encoding> Select(GeometryFormat format) noexcept {
    switch (format) {
    case GeometryFormat::OBJ:       return Encoding::OBJ;
    case GeometryFormat::STL:       return Encoding::STL;
    case GeometryFormat::STL_ASCII: return Encoding::STL_ASCII;
    case GeometryFormat::GLTF:      return Encoding::GLTF;
    case GeometryFormat::GLB:       return Encoding::GLB;
    case GeometryFormat::THREE_MF:  return Encoding::THREE_MF;
    default:                        return {};
    }
}

/**
 * @brief Validates every packed range before the encoder can access it.
 * @param mesh Candidate model.
 * @param triangles Whether only triangle faces and positions can be represented.
 * @return True for complete, finite and representable buffers.
 */
bool Valid(const Base::MeshData& mesh, bool triangles) noexcept {
    const auto count = mesh.points_.size(), corners = mesh.indices_.size();
    if (!count || count > kMaxElements || corners > kMaxElements ||
        mesh.lines_.size() > kMaxElements || (!corners && mesh.lines_.empty()) ||
        mesh.lines_.size() % 2 || (!mesh.normals_.empty() && mesh.normals_.size() != count) ||
        (!mesh.colors_.empty() && mesh.colors_.size() != count) ||
        (!mesh.uv_.empty() && mesh.uv_.size() != corners) ||
        (triangles && (!mesh.lines_.empty() || !mesh.normals_.empty() || !mesh.colors_.empty() ||
                       !mesh.uv_.empty()))) {
        return false;
    }
    const auto finite = [](const auto& value) {
        for (int i = 0; i < value.length(); ++i) {
            if (!std::isfinite(value[i])) {
                return false;
            }
        }
        return true;
    };
    const auto index = [count](std::uint32_t id) { return id < count; };
    if (!std::ranges::all_of(mesh.points_, finite) || !std::ranges::all_of(mesh.normals_, finite) ||
        !std::ranges::all_of(mesh.colors_, finite) || !std::ranges::all_of(mesh.uv_, finite) ||
        !std::ranges::all_of(mesh.indices_, index) || !std::ranges::all_of(mesh.lines_, index)) {
        return false;
    }
    std::size_t first = 0;
    for (auto n : mesh.sizes_) {
        if (n < 3 || n > corners - first || (triangles && n != 3)) {
            return false;
        }
        if (n == 3) {
            const auto a = glm::dvec3(mesh.points_[mesh.indices_[first]]);
            const auto b = glm::dvec3(mesh.points_[mesh.indices_[first + 1]]);
            const auto c = glm::dvec3(mesh.points_[mesh.indices_[first + 2]]);
            if (glm::cross(b - a, c - a) == glm::dvec3(0.)) {
                return false;
            }
        }
        first += n;
    }
    return first == corners;
}
}

/**
 * @brief Detects exact binary signatures before reading text tokens.
 * @param bytes Input, including any binary header bytes.
 * @return Recognized mesh format or AUTO for other data.
 */
GeometryFormat DetectMesh(std::string_view bytes) noexcept {
    if (bytes.starts_with("glTF")) {
        return GeometryFormat::GLB;
    }
    if (bytes.starts_with("PK\x03\x04")) {
        return GeometryFormat::THREE_MF;
    }
    if (bytes.size() >= 84 &&
        84ull + 50ull * Model::Read<std::uint32_t>(bytes, 80) == bytes.size()) {
        return GeometryFormat::STL;
    }
    if (bytes.size() >= 80 && bytes[72] == 'S' && Trim(bytes.substr(73, 7)) == "1") {
        return GeometryFormat::AUTO;
    }
    while (!bytes.empty()) {
        auto line = Line(bytes);
        if (line.empty() || line.starts_with('#')) {
            continue;
        }
        const auto token = Token(line);
        if (token.starts_with('{')) {
            return GeometryFormat::GLTF;
        }
        if (token == "solid") {
            return GeometryFormat::STL;
        }
        if (token == "v" || token == "vn" || token == "vt" || token == "g" || token == "o" ||
            token == "mtllib" || token == "usemtl" || token == "s") {
            return GeometryFormat::OBJ;
        }
        break;
    }
    return GeometryFormat::AUTO;
}

/**
 * @brief Checks for a supported mesh file encoding.
 * @param format Public format.
 * @return True for a discrete mesh.
 */
bool MeshEncoding(GeometryFormat format) noexcept {
    return Select(format).has_value();
}

/**
 * @brief Decodes into a bounded candidate and transfers its arrays without copying.
 * @param bytes Borrowed input, binary or text.
 * @param result Candidate containing the selected format.
 * @return Invalid on a malformed record or unsupported reference.
 */
ReadStatus ReadMesh(std::string_view bytes, Geometry& result) {
    const auto format = Select(result.format_);
    if (!format) {
        return ReadStatus::UNSUPPORTED;
    }
    Model::Geometry candidate(kMaxBytes, kMaxElements);
    try {
        switch (*format) {
        case Encoding::OBJ:       Model::LoadText(bytes, *format, candidate); break;
        case Encoding::STL:
        case Encoding::STL_ASCII: Model::LoadStl(bytes, *format, candidate); break;
        case Encoding::GLTF:
        case Encoding::GLB:       Model::LoadGltf(bytes, *format, candidate); break;
        case Encoding::THREE_MF:  Model::LoadManufacturing(bytes, *format, candidate); break;
        default:                  return ReadStatus::UNSUPPORTED;
        }
    } catch (const std::bad_alloc&) {
        return ReadStatus::LIMIT;
    } catch (const std::exception&) {
        return ReadStatus::INVALID;
    }
    if (!Valid(candidate, false)) {
        return ReadStatus::INVALID;
    }
    result.mesh_ = std::move(candidate);
    return ReadStatus::SUCCESS;
}

/**
 * @brief Serializes an existing indexed mesh without implicit triangulation or channel loss.
 * @param mesh Candidate positions, faces and attributes.
 * @param format Encoding supported by the shared mesh layer.
 * @param output Destination exchanged only on success.
 * @return False if conversion would discard data.
 */
bool WriteMesh(const Base::MeshData& mesh, GeometryFormat format, std::string& output) {
    const auto encoding = Select(format);
    if (!encoding || !Valid(mesh, *encoding != Encoding::OBJ)) {
        return false;
    }
    const Model::MeshView view{
        mesh.points_,
        mesh.normals_,
        mesh.colors_,
        mesh.uv_,
        {},
        mesh.sizes_,
        mesh.indices_,
        mesh.lines_,
        {}};
    std::string bytes;
    try {
        switch (*encoding) {
        case Encoding::OBJ: Model::SaveText(view, *encoding, {}, bytes); break;
        case Encoding::STL:
        case Encoding::STL_ASCII:
            if (mesh.sizes_.size() > (kMaxBytes - 84) / 50) {
                return false;
            }
            Model::SaveStl(view, *encoding, mesh.indices_, bytes);
            break;
        case Encoding::GLTF:
        case Encoding::GLB:
            if (12 * mesh.points_.size() + 4 * mesh.indices_.size() > kMaxBytes) {
                return false;
            }
            Model::SaveGltf(view, *encoding, mesh.indices_, bytes);
            break;
        case Encoding::THREE_MF:
            Model::SaveManufacturing(view, *encoding, mesh.indices_, bytes);
            break;
        default: return false;
        }
    } catch (const std::exception&) {
        return false;
    }
    if (bytes.empty() || bytes.size() > kMaxBytes) {
        return false;
    }
    output.swap(bytes);
    return true;
}
}

namespace {
/**
 * @brief Compacts known duplicates while preserving each triangle's corner UVs on request.
 * @param render Temporary world-coordinate mesh to consume.
 * @param includeUV Retains the optional texture coordinates for OBJ.
 * @return Standalone indexed geometry with no implied solid classification.
 */
Geometry Compact(RenderMesh&& render, bool includeUV) {
    Geometry doc;
    if (!render) {
        doc.status_ =
            render.status_ == MeshStatus::BUDGET ? ReadStatus::LIMIT : ReadStatus::INVALID;
        return doc;
    }
    auto& mesh = doc.mesh_;

    /*
     * Canonical vertices precede seam copies in the parameter grid. Reuse
     * the weld table as a remap and compact positions in place.
     */
    std::uint32_t count = 0;
    for (std::size_t i = 0; i < render.positions_.size(); ++i) {
        const auto canonical = render.weld_[i];
        if (canonical == i) {
            render.positions_[count] = render.positions_[i];
            render.weld_[i]          = count++;
        } else {
            render.weld_[i] = render.weld_[canonical];
        }
    }
    render.positions_.resize(count);
    mesh.points_ = std::move(render.positions_);
    mesh.sizes_.assign(render.triangles_.size(), 3);
    mesh.indices_.reserve(3 * render.triangles_.size());
    if (includeUV) {
        mesh.uv_.reserve(3 * render.triangles_.size());
    }
    for (const auto& t : render.triangles_) {
        for (int j = 0; j < 3; ++j) {
            mesh.indices_.push_back(render.weld_[t[j]]);
            if (includeUV) {
                mesh.uv_.push_back(render.uvs_[t[j]]);
            }
        }
    }
    doc.status_ = ReadStatus::SUCCESS;
    return doc;
}

}

/**
 * @brief Compacts one sampled surface for file or memory export.
 * @param surface Exact source, unaffected by tessellation.
 * @param tolerance Maximum requested display deviation in source units.
 * @param includeUV Retain texture coordinates per triangle corner.
 * @return Independent indexed mesh or failure.
 */
Geometry TessellateGeometry(const Surface& surface, double tolerance, bool includeUV) {
    return Compact(surface.Triangulate(tolerance), includeUV);
}

/**
 * @brief Compacts one closed body for file or memory export.
 * @param body Immutable solid snapshot.
 * @param tolerance Maximum position packing error in model units.
 * @param includeUV Retain texture coordinates per triangle corner.
 * @return Independent indexed mesh or failure.
 */
Geometry TessellateGeometry(const Body& body, double tolerance, bool includeUV) {
    return Compact(body.Triangulate(tolerance), includeUV);
}

}
