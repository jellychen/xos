/**
 * @file geometry.h
 * @brief Reads and writes geometry and scan data in memory or in a local file.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_GEOMETRY_H
#define TS_SOLID_IO_GEOMETRY_H

#include "point-cloud.h"
#include "base/io/mesh/data.h"
#include "solid/asm/assembly.h"
#include "solid/surface/surface.h"
#include "solid/topo/body.h"
#include "solid/topo/circular-sheet.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::TS::Solid {

/**
 * @brief File encodings recognized by the geometry reader.
 */
enum class GeometryFormat {
    /**
     * @brief Detect the source or use the output file suffix.
     */
    AUTO,
    /**
     * @brief STEP Part 21 standalone geometry, planar and tensor patch solids or circular sheets.
     */
    STEP,
    /**
     * @brief IGES fixed-column curves and surfaces.
     */
    IGES,
    /**
     * @brief ASCII DXF model-space curves.
     */
    DXF,
    /**
     * @brief Delimited XYZ rows with optional intensity and colors.
     */
    XYZ,
    /**
     * @brief Point rows with an optional count on input.
     */
    PTS,
    /**
     * @brief Alternate suffix for XYZ scans.
     */
    ASC,
    /**
     * @brief Vertex-only PLY point cloud.
     */
    PLY,
    /**
     * @brief PCD point cloud with scalar attributes.
     */
    PCD,
    /**
     * @brief Wavefront polygons with optional lines and corner UVs.
     */
    OBJ,
    /**
     * @brief Binary STL output. Reads binary and ASCII.
     */
    STL,
    /**
     * @brief Explicit ASCII STL.
     */
    STL_ASCII,
    /**
     * @brief Static 3MF geometry in millimeters.
     */
    THREE_MF,
    /**
     * @brief Static glTF scene with embedded geometry.
     */
    GLTF,
    /**
     * @brief Binary glTF static geometry.
     */
    GLB
};

/**
 * @brief Outcome of a complete read, with no partial geometry on failure.
 */
enum class ReadStatus {
    /**
     * @brief Malformed data or inconsistent references.
     */
    INVALID,
    /**
     * @brief An unsupported representation would lose information.
     */
    UNSUPPORTED,
    /**
     * @brief Resource budget exceeded.
     */
    LIMIT,
    /**
     * @brief Opening or reading the file failed.
     */
    FILE_ERROR,
    /**
     * @brief No geometry supplied.
     */
    EMPTY,
    /**
     * @brief All supported data was decoded successfully.
     */
    SUCCESS,
    /**
     * @brief A cooperative stop discarded the entire pending document.
     */
    CANCELLED
};

/**
 * @brief Independent geometry, closed solids and open circular sheets.
 * @details STEP products use millimeters for bodies, sheets and independent geometric sets.
 * Geometry-only files without a product context retain source units.
 */
struct Geometry {
    /**
     * @brief Whole-file status and detected content format.
     */
    ReadStatus     status_ = ReadStatus::INVALID;
    GeometryFormat format_ = GeometryFormat::AUTO;

    /**
     * @brief Curve and surface sequences in their respective input order.
     */
    std::vector<Curve>   curves_;
    std::vector<Surface> surfaces_;

    /**
     * @brief Standalone scan data, empty for curve and surface formats.
     */
    PointCloud cloud_;

    /**
     * @brief A packed polygon mesh, independent of the exact geometry and point cloud.
     */
    Base::MeshData mesh_;

    /**
     * @brief Validated STEP solids. Stored separately from independent curves and surfaces.
     */
    std::vector<Body> bodies_;

    /**
     * @brief Standalone disk and annulus faces. Never included in solid volume or closure tests.
     */
    std::vector<CircularSheet> circular_sheets_;

    /**
     * @brief STEP part definitions and local occurrences. Bodies remain in definition space.
     */
    Assembly assembly_;

    /**
     * @brief Expands the assembly into renderable world placements of the shared bodies.
     * @return One entry per instance or an empty array if the graph is invalid or has no solids.
     */
    [[nodiscard]] std::vector<PlacedBody> Instances() const {
        return assembly_.Instances(bodies_.size());
    }

    /**
     * @brief Measures all placed closed solids. Sheets and display geometry are excluded.
     * @param densities Positive g/cm³ in body order. An empty span uses 1 g/cm³ for every solid.
     * @return Total material volume, mass, world centroid and inertia or no result on failure.
     */
    [[nodiscard]] std::optional<AssemblyMass> MassProperties(
        std::span<const double> densities = {}) const {
        return assembly_.Measure(bodies_, densities);
    }

    /**
     * @brief Tests whether the entire input was accepted.
     * @return True for a complete nonempty result.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == ReadStatus::SUCCESS;
    }
};

/**
 * @brief Creates indexed geometry for export, welding only known seam and pole positions.
 * @param surface Source surface, unchanged.
 * @param tolerance Requested display tolerance in model units.
 * @param includeUV Retain per-corner texture coordinates for OBJ output.
 * @return Independent mesh geometry, or an empty failure result.
 */
[[nodiscard]] Geometry
TessellateGeometry(const Surface& surface, double tolerance = 0.01, bool includeUV = false);

/**
 * @brief Packs a verified solid as an indexed mesh for exchange.
 * @param body Immutable body in world coordinates.
 * @param tolerance Maximum position packing error in model units.
 * @param includeUV Retain independent cap and wall texture coordinates for OBJ output.
 * @return Standalone indexed mesh geometry or a failure.
 */
[[nodiscard]] Geometry
TessellateGeometry(const Body& body, double tolerance = 0.01, bool includeUV = false);

/**
 * @brief Decodes geometry synchronously, with no retained pointers into the input.
 * @details STEP observes the current WorkScope while reading and converting.
 * @param bytes Input bytes, up to 64 MiB.
 * @param format Optional encoding override.
 * @return Owned geometry or a diagnostic with empty arrays.
 */
[[nodiscard]] Geometry LoadGeometry(
    std::string_view bytes,
    GeometryFormat   format = GeometryFormat::AUTO);

/**
 * @brief Reads a bounded-size file and dispatches by content.
 * @param path Local file path.
 * @param format Optional encoding override.
 * @return Owned geometry or a diagnostic with empty arrays.
 */
[[nodiscard]] Geometry LoadGeometryFile(
    const std::filesystem::path& path,
    GeometryFormat               format = GeometryFormat::AUTO);

/**
 * @brief Serializes all supported objects without modifying the buffer on failure.
 * @param data Geometry or scan to encode in source units.
 * @param format Explicit output format or AUTO to retain the detected format.
 * @param output Replaced only after the complete document has been encoded.
 * @return False on unsupported geometry, invalid input or a format limit.
 */
[[nodiscard]] bool SaveGeometry(const Geometry& data, GeometryFormat format, std::string& output);

/**
 * @brief Publishes one file by renaming a completed sibling temporary file.
 * @param data Geometry or scan to encode in source units.
 * @param path Destination file. Its parent must exist.
 * @param format Explicit output format or AUTO to infer it from the extension.
 * @return False without replacing the destination on encoding or file failure.
 */
[[nodiscard]] bool SaveGeometryFile(
    const Geometry&              data,
    const std::filesystem::path& path,
    GeometryFormat               format = GeometryFormat::AUTO);

/**
 * @brief Writes one exact solid without creating a mesh or a temporary document.
 * @param body Closed planar solid in millimeters.
 * @param format STEP or AUTO.
 * @param output Receives the completed bytes only on success.
 * @return True for an exact supported encoding.
 */
[[nodiscard]] bool SaveGeometry(const Body& body, GeometryFormat format, std::string& output);

/**
 * @brief Publishes one exact planar body using the same file transaction as documents.
 * @param body Immutable solid in millimeters.
 * @param path Single STEP file.
 * @param format Optional encoding override.
 * @return True when the destination has been replaced.
 */
[[nodiscard]] bool SaveGeometryFile(
    const Body&                  body,
    const std::filesystem::path& path,
    GeometryFormat               format = GeometryFormat::AUTO);

}

#endif
