/**
 * @file solid-scan-test.cc
 * @brief Checks independent scan fixtures, color layouts, exact coordinates and transactional
 * writes.
 */

#include <solid/io/geometry.h>

#include <array>
#include <chrono>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Path = std::filesystem::path;

/**
 * @brief Enforces a test condition in all build modes.
 * @param valid Test result.
 * @param reason Failure diagnostic.
 * @throws std::runtime_error On a failed check.
 */
void Require(bool valid, const char* reason) {
    if (!valid) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Checks a failed read never exposes any candidate data.
 * @param bytes Invalid input.
 * @param format Optional explicit decoder.
 */
void Reject(std::string_view bytes, GeometryFormat format = GeometryFormat::AUTO) {
    const auto bad = LoadGeometry(bytes, format);
    Require(
        !bad && bad.cloud_.Empty() && bad.curves_.empty() && bad.surfaces_.empty(),
        "invalid scan was accepted");
}

/**
 * @brief Compares coordinates, channel order and named attributes with no tolerance.
 * @param original Expected point values.
 * @param read Newly decoded document.
 */
void Equal(const PointCloud& original, const Geometry& read) {
    Require(
        read && original.positions_ == read.cloud_.positions_ &&
            original.colors_ == read.cloud_.colors_ &&
            original.attributes_ == read.cloud_.attributes_,
        "point cloud mismatch");
}

/**
 * @brief Exercises text delimiters, optional columns and damaged rows.
 */
void Text() {
    const auto xyz = LoadGeometry("\xef\xbb\xbf# x y z\n0 1 2\n1,2,3\n2;3;4\n// scan\n3\t4\t5\n");
    Require(
        xyz && xyz.format_ == GeometryFormat::XYZ && xyz.cloud_.positions_.size() == 4 &&
            xyz.cloud_.positions_.back() == glm::dvec3(3., 4., 5.) && xyz.cloud_.colors_.empty(),
        "XYZ");
    const auto pts = LoadGeometry("2\r\n0 0 0 -500 1 2 3\r\n1 2 8 -400 4 5 6\r\n");
    Require(
        pts && pts.format_ == GeometryFormat::PTS &&
            pts.cloud_.attributes_.at("intensity") == std::vector<double>{-500., -400.} &&
            pts.cloud_.colors_[1] == std::array<std::uint8_t, 3>{4, 5, 6},
        "PTS");
    Require(
        LoadGeometry("1 2 3 4 5 6").cloud_.colors_.size() == 1 &&
            LoadGeometry("1 2 3 4").cloud_.attributes_.size() == 1,
        "optional columns");
    Reject("ncols 12\nnrows 12\n1 2 3\n", GeometryFormat::ASC);
    Reject("2\n1 2 3\n");
    Reject("0\n1 2 3\n");
    Reject("1 2 3\n4 5 6 7\n");
    Reject("0 1 2\n1 nan 3\n");
    Reject("1 2 3 4 5 256");
    Reject("1 2 3 0.5 5 6");
    Reject("1 2 3 4 5 6 7 8");
}

/**
 * @brief Checks PLY property order, fixed-width numeric aliases and big-endian conversion.
 */
void Ply() {
    const std::string header =
        "ply\r\nformat binary_big_endian 1.0\r\ncomment end_header\r\n"
        "element vertex 1\r\nproperty int16 z\r\nproperty float x\r\nproperty uint32 y\r\n"
        "property ushort red\r\nproperty uchar green\r\nproperty uchar blue\r\nend_header\r\n";
    const std::array<unsigned char, 14> payload{
        0xff, 0xfe, 0x3f, 0xc0, 0, 0, 0, 0, 0, 12, 0xab, 0xab, 0x11, 0};
    const auto bytes =
        header + std::string(reinterpret_cast<const char*>(payload.data()), payload.size());
    const auto sample = LoadGeometry(bytes);
    Require(
        sample && sample.format_ == GeometryFormat::PLY && sample.cloud_.positions_.size() == 1 &&
            sample.cloud_.positions_[0] == glm::dvec3(1.5, 12., -2.) &&
            sample.cloud_.colors_[0] == std::array<std::uint8_t, 3>{171, 17, 0},
        "big endian PLY");
    const auto ascii = LoadGeometry(
        "ply\nformat ascii 1.0\nelement vertex 1\nproperty double x\n"
        "property float y\nproperty char z\nproperty float r\nproperty float g\nproperty float b\n"
        "element face 0\nproperty list uchar uint vertex_indices\nend_header\n1 2 -3 1 .5 0\n");
    Require(
        ascii && ascii.cloud_.colors_[0] == std::array<std::uint8_t, 3>{255, 128, 0}, "float PLY");
    Reject(
        "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\n"
        "property float z\nelement face 1\nproperty list uchar uint vertex_indices\n"
        "end_header\n1 2 3\n3 0 0 0\n");
    Reject(bytes + "x");
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        Reject(std::string_view(bytes).substr(0, n), GeometryFormat::PLY);
    }
}

/**
 * @brief Tests packed colors, planar LZF, long overlapping copies and truncated commands.
 */
void Pcd() {
    const auto ascii = LoadGeometry(
        "# .PCD v0.7\nVERSION .7\nFIELDS intensity y x z rgb label\n"
        "SIZE 4 4 4 4 4 2\nTYPE F F F F U I\nWIDTH 2\nHEIGHT 1\nDATA ascii\n"
        "10 2 1 3 16711680 -10\n11 3 2 4 65535 21\n");
    Require(
        ascii && ascii.format_ == GeometryFormat::PCD && ascii.cloud_.positions_.size() == 2 &&
            ascii.cloud_.positions_[1] == glm::dvec3(2, 3, 4) &&
            ascii.cloud_.colors_[0] == std::array<std::uint8_t, 3>{255, 0, 0} &&
            ascii.cloud_.colors_[1] == std::array<std::uint8_t, 3>{0, 255, 255} &&
            ascii.cloud_.attributes_.at("label")[0] == -10,
        "ASCII PCD");

    /*
     * One literal followed by an overlapping distance-one run for each of
     * three fields. The decoder must transpose 12 X, 12 Y and 12 Z values.
     */
    const std::string header =
        "FIELDS x y z\nSIZE 1 1 1\nTYPE U I U\nCOUNT 1 1 1\n"
        "POINTS 12\nDATA binary_compressed\n";
    const std::array<unsigned char, 23> payload{15, 0, 0,   0,   36, 0, 0, 0,  0,   7, 224, 2,
                                                0,  0, 254, 224, 2,  0, 0, 11, 224, 2, 0};
    auto                                bytes =
        header + std::string(reinterpret_cast<const char*>(payload.data()), payload.size());
    const auto cloud = LoadGeometry(bytes);
    Require(
        cloud && cloud.cloud_.positions_ == std::vector<glm::dvec3>(12, {7., -2., 11.}),
        "LZF field order");
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        Reject(std::string_view(bytes).substr(0, n), GeometryFormat::PCD);
    }
    for (unsigned i : {0u, 4u, 11u, 12u, 21u}) {
        bytes[header.size() + i] ^= 1;
        Reject(bytes);
        bytes[header.size() + i] ^= 1;
    }
    Reject("FIELDS x x z\nSIZE 4 4 4\nTYPE F F F\nPOINTS 1\nDATA ascii\n1 2 3");
    Reject("FIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nWIDTH 10\nPOINTS 1\nDATA ascii\n1 2 3");
    Reject(
        "FIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nWIDTH 18446744073709551615\nHEIGHT 2\nDATA "
        "binary\n");
    Reject("FIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nPOINTS 1\nDATA ascii\n1 2 nan");
    Reject("FIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nPOINTS 1\nDATA ascii\n1 2 3 4");
}

/**
 * @brief Verifies files and memory with large offsets and sub-unit residuals.
 */
void RoundTrip() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto base =
        std::filesystem::temp_directory_path() / ("ts-points-" + std::to_string(stamp));
    Geometry source;
    auto&    cloud     = source.cloud_;
    auto&    intensity = cloud.attributes_["intensity"];
    for (unsigned i = 0; i < 65536; ++i) {
        cloud.positions_.emplace_back(1.e9 + i / 4096., -double(i) * .01, i / 3.);
        cloud.colors_.push_back({std::uint8_t(i >> 8), std::uint8_t(i), std::uint8_t(255 - i)});
        intensity.push_back(i * .125 - 100.);
    }
    std::string bytes;
    for (auto [format, suffix] : {
             std::pair{GeometryFormat::XYZ, ".XyZ"},
             {GeometryFormat::ASC, ".asc"},
             {GeometryFormat::PTS, ".pts"},
             {GeometryFormat::PCD, ".pCd"},
             {GeometryFormat::PLY, ".ply"}
    }) {
        Require(SaveGeometry(source, format, bytes), "encode cloud");
        Equal(cloud, LoadGeometry(bytes));
        const Path path = base.string() + suffix;
        Require(!std::filesystem::exists(path) && SaveGeometryFile(source, path), "save cloud");
        const auto read = LoadGeometryFile(path);
        Require(std::filesystem::remove(path), "scan cleanup");
        Require(read.format_ == format, "format dispatch");
        Equal(cloud, read);
    }
    cloud.attributes_["label"] = intensity;
    for (auto format : {GeometryFormat::PCD, GeometryFormat::PLY}) {
        Require(SaveGeometry(source, format, bytes), "write named properties");
        Equal(cloud, LoadGeometry(bytes));
    }
    bytes = "saved";
    Require(!SaveGeometry(source, GeometryFormat::PTS, bytes) && bytes == "saved", "lost channel");
    Require(!SaveGeometry(source, GeometryFormat::STEP, bytes) && bytes == "saved", "lost points");
    source.curves_.push_back(*Curve::Line({}, {1., 2., 3.}));
    Require(
        !SaveGeometry(source, GeometryFormat::PCD, bytes) &&
            !SaveGeometry(source, GeometryFormat::STEP, bytes) && bytes == "saved",
        "mixed geometry loss");
    source.curves_.clear();
    cloud.positions_[5].x = std::numeric_limits<double>::infinity();
    Require(
        !SaveGeometry(source, GeometryFormat::PCD, bytes) && bytes == "saved", "nonfinite source");
    cloud.colors_.pop_back();
    Require(!SaveGeometry(source, GeometryFormat::PLY, bytes) && bytes == "saved", "column size");
}

/**
 * @brief Validates an optional independent Open3D sample from the upstream regression suite.
 * @param file Path to the compressed fixture.
 */
void CheckReference(const Path& file) {
    const auto  doc   = LoadGeometryFile(file);
    const auto& cloud = doc.cloud_;
    Require(doc && cloud.positions_.size() == 16 && cloud.colors_.size() == 16, "reference count");
    for (unsigned i = 0; i < 16; ++i) {
        const std::array<std::uint8_t, 3> red{255, 0, 0}, cyan{0, 255, 255};
        Require(
            cloud.positions_[i] == glm::dvec3(i * .5, 1., -2.) &&
                cloud.colors_[i] == (i % 2 ? cyan : red),
            "Open3D PCD sample");
    }
}
}

/**
 * @brief Runs scan validation in release and sanitizer configurations.
 * @param argc Argument count.
 * @param argv Optional independent compressed PCD fixture.
 * @return Zero for a clean run.
 */
int main(int argc, char** argv) {
    try {
        Text();
        Ply();
        Pcd();
        RoundTrip();
        if (argc == 2) {
            CheckReference(argv[1]);
        }
        std::cout << "XYZ ASC PTS PCD PLY passed, 65536 points per format in files and memory\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
