/**
 * @file loader.cc
 * @brief Read all SoupIO model families and triangulate a display copy.
 */

#include "loader.h"
#include "surface/model.h"
#include "components/nerion/asset/surface/surface-loader.h"
#include <fstream>
#include <cctype>
#include "components/nerion/scene/geometry.h"
#include "soup/io/io.h"
#include "soup/soup.h"
#include "soup/embedded/shapes.h"
#include <numbers>
#include "soup/tess/triangulator.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Keep the original file name across UTF-16 and UTF-8 filesystem implementations.
 * @param path File name or stem.
 * @return UTF-8 text for the project and scene headers.
 */
std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

/**
 * @brief Share validated triangulation and pivot conventions across all mesh sources.
 * @param result Nonempty polygon soup and source metadata.
 * @return Immutable render buffers with measured dimensions.
 */
ModelImport Prepare(ModelImport result) {
    const auto                        points = result.source_->Vertices().View();
    TS::SoupTrianglesIndicesContainer faces;
    if (points.empty() || !TS::SoupTriangulator::PerformReadOnly(result.source_.get(), &faces) ||
        faces.Indices().Count() == 0 || faces.Indices().Count() % 3 != 0) {
        throw std::invalid_argument("No triangulatable surface");
    }
    const auto&                indices = faces.Indices();
    std::vector<std::uint32_t> corners(indices.Data(), indices.Data() + indices.Count());
    auto                       low  = points.front();
    auto                       high = low;
    for (const auto& point : points) {
        for (int i = 0; i < 3; ++i) {
            if (!std::isfinite(point[i])) {
                throw std::invalid_argument("Non-finite coordinate");
            }
            low[i]  = std::min(low[i], point[i]);
            high[i] = std::max(high[i], point[i]);
        }
    }
    auto center = low;
    for (int i = 0; i < 3; ++i) {
        center[i]          = std::midpoint(low[i], high[i]);
        result.extents_[i] = high[i] - low[i];
        if (!std::isfinite(result.extents_[i])) {
            throw std::invalid_argument("Unbounded model");
        }
    }
    if (*std::max_element(result.extents_.begin(), result.extents_.end()) <= 0 ||
        *std::max_element(corners.begin(), corners.end()) >= points.size()) {
        throw std::invalid_argument("Invalid surface geometry");
    }
    std::vector<Nerion::Vertex> vertices(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto p          = points[i] - center;
        vertices[i].position_ = {p.x, p.y, p.z};
    }
    result.vertices_  = vertices.size();
    result.triangles_ = corners.size() / 3;
    result.geometry_  = std::make_shared<Nerion::Geometry>(std::move(vertices), std::move(corners));
    return result;
}

}

/**
 * @brief Preserve input dimensions. Only the presentation mesh is centered at its local pivot.
 * @param path Local path from the system picker.
 * @return Independently owned buffers with no partial result on failure.
 */
ModelImport LoadModel(const std::filesystem::path& path) {
    try {
        ModelImport result;
        result.filename_ = Utf8(path.filename());
        result.name_     = Utf8(path.stem());
        auto extension = Utf8(path.extension());
        for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool step = extension == ".step" || extension == ".stp";
        #ifndef NXR_DISABLE_CAD
        const bool freeform = extension == ".obj" && Nerion::SurfaceLoader::HasPatches(path);
#else
        const bool freeform = false;
#endif
        if (step || freeform || extension == ".dxf" || extension == ".igs" || extension == ".iges") {
            const auto length = std::filesystem::file_size(path);
            if (!length || length > (64u << 20)) throw std::invalid_argument("CAD input size");
            std::string bytes(length, 0);
            if (!std::ifstream(path, std::ios::binary).read(bytes.data(), length)) {
                throw std::invalid_argument("CAD read failed");
            }
            if (!step || !PolygonStep(bytes)) {
                auto version = ReadSurface(std::move(bytes));
                if (!version) throw std::invalid_argument("Unsupported or invalid exact surface");
                result.file_bytes_ = length;
                result.exact_ = version;
                result.geometry_ = version->display_;
                result.extents_ = version->size_;
                result.vertices_ = version->display_->Vertices().size();
                result.triangles_ = version->cage_->corners_.size() / 3;
                return result;
            }
        }
        result.source_   = TS::SoupIO::LoadFile(path, {}, &result.error_);
        if (!result.source_) {
            return result;
        }
        std::error_code sizeError;
        const auto      bytes = std::filesystem::file_size(path, sizeError);
        result.file_bytes_    = sizeError ? 0 : bytes;
        return Prepare(std::move(result));
    } catch (const std::exception& error) {
        ModelImport failure;
        failure.error_ = error.what();
        return failure;
    }
}

/**
 * @brief Use native generators for standard shapes and extend a sphere at its equator for a
 * capsule.
 * @param spec Generator inputs in model units.
 * @return Centered geometry or an empty result for a rejected shape.
 */
ModelImport MakePrimitive(const Primitive& spec) {
    auto checked = spec;
    for (int i = 0; i < 3; ++i) {
        if (!spec.Label(i).empty() && !checked.Set(i, spec.values_[i])) {
            return {};
        }
    }
    auto source          = std::make_shared<TS::Soup>();
    using Shapes         = TS::SoupShapes;
    const auto [a, b, c] = checked.values_;
    const auto segments  = static_cast<std::size_t>(c);
    switch (spec.kind_) {
    case 0: Shapes::Cube(source.get(), a, b, c); break;
    case 1: Shapes::Cylinder(source.get(), segments, a, b); break;
    case 2: Shapes::Sphere(source.get(), a, static_cast<std::size_t>(b), segments); break;
    case 3: Shapes::Cone(source.get(), segments, a, b); break;
    case 4: Shapes::Torus(source.get(), a, b, segments, 32, 0, 360); break;
    case 5: Shapes::Cylinder(source.get(), 6, a, b); break;
    case 6: Shapes::Pyramid(source.get(), a, b, c); break;
    case 7:
        Shapes::Sphere(source.get(), a, segments, 33);
        for (auto& point : source->Vertices().View()) {
            point.z += std::copysign(.5f * b, point.z);
        }
        break;
    default: return {};
    }
    ModelImport data;
    data.source_ = std::move(source);
    try {
        return Prepare(std::move(data));
    } catch (const std::exception& error) {
        data.error_ = error.what();
        return data;
    }
}
}
