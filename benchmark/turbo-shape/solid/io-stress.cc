/**
 * @file io-stress.cc
 * @brief Generates deterministic file exchanges and negative controls for independent comparison.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Format = GeometryFormat;
using Clock  = std::chrono::steady_clock;
constexpr std::array kFormats{Format::STEP,     Format::STEP, Format::STEP, Format::IGES,
                              Format::IGES,     Format::IGES, Format::DXF,  Format::DXF,
                              Format::XYZ,      Format::PTS,  Format::ASC,  Format::PCD,
                              Format::PLY,      Format::OBJ,  Format::STL,  Format::STL_ASCII,
                              Format::THREE_MF, Format::GLTF, Format::GLB,  Format::THREE_MF};
constexpr std::array kNames{"step-a", "step-b", "step-c", "iges-a", "iges-b", "iges-c",    "dxf-a",
                            "dxf-b",  "xyz",    "pts",    "asc",    "pcd",    "ply",       "obj",
                            "stl",    "stla",   "3mf",    "gltf",   "glb",    "3mf-tagged"};
constexpr std::array<glm::uvec3, 4> kFaces{
    {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}}
};

/**
 * @brief Requires a case invariant regardless of NDEBUG.
 * @param ok Invariant result.
 * @param reason Explanation for the first failure.
 * @throws std::runtime_error On failure.
 */
void Check(bool ok, const char* reason) {
    if (!ok) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Builds a weighted rectangular Bezier net with varying order and orientation.
 * @param id Reproducible case number.
 * @param kind Shape variant from zero to two.
 * @return One rational patch.
 */
Geometry Patch(unsigned id, unsigned kind) {
    const unsigned          p = 1 + (id + 2 * kind) % 5, q = 1 + (id / 5 + kind) % 4;
    std::vector<glm::dvec4> net;
    net.reserve((p + 1) * (q + 1));
    for (unsigned j = 0; j <= q; ++j) {
        for (unsigned i = 0; i <= p; ++i) {
            const double w = kind ? 1. + ((i + 5 * j + id) % 7) / 8. : 1.;
            const double z = (int((id + 11 * i + 17 * j) % 31) - 15) / 8.;
            net.push_back(glm::dvec4(double(id) - 2500. + i * .125, j * .5, z, 1.) * w);
        }
    }
    Geometry out;
    out.surfaces_.push_back(Surface::Nurbs(*Basis::Uniform(p), *Basis::Uniform(q), net));
    return out;
}

/**
 * @brief Generates polynomial or rational DXF curves in non-axis-aligned planes.
 * @param id Case number.
 * @param rational Whether to use a nonunit middle weight.
 * @return A single quadratic spline.
 */
Geometry Path(unsigned id, bool rational) {
    const auto       x = double(id) - 2500.;
    const double     w = rational ? 1. + (1 + id % 15) / 16. : 1.;
    const std::array net{
        glm::dvec4(x, -1., 0., 1.),
        glm::dvec4(x + 2., 1., 2., 1.) * w,
        glm::dvec4(x + 1., 4., -2., 1.)};
    Geometry out;
    out.curves_.push_back(Curve::Create(*Basis::Uniform(2), net).value());
    return out;
}

/**
 * @brief Creates rows with signed intensity and independent RGB channels.
 * @param id Case number.
 * @return One fully populated point cloud.
 */
Geometry Scan(unsigned id) {
    Geometry out;
    auto&    cloud     = out.cloud_;
    auto&    intensity = cloud.attributes_["intensity"];
    for (unsigned j = 0; j < 2 + id % 19; ++j) {
        cloud.positions_.emplace_back(
            double(id) - 2500. + j / 8., double(id % 41) - j % 7, j * j / 8.);
        cloud.colors_.push_back(
            {std::uint8_t(id), std::uint8_t(j * 19), std::uint8_t(id + 17 * j)});
        intensity.push_back(double(id % 512) - 256. + j * .25);
    }
    return out;
}

/**
 * @brief Constructs a translated tetrahedron at three independently varying scales.
 * @param id Case index.
 * @return A positively oriented connected mesh.
 */
Geometry Tetrahedron(unsigned id) {
    const auto x = float(id) - 2500.f;
    Geometry   out;
    auto&      mesh = out.mesh_;
    mesh.points_    = {
        {                            x,                          0,                          0},
        {x + 1.f + float(id % 7) / 8.f,                          0,                          0},
        {                            x, 2.f + float(id % 13) / 4.f,                          0},
        {                            x,                          0, 1.f + float(id % 17) / 2.f}
    };
    for (auto t : kFaces) {
        mesh.sizes_.push_back(3);
        mesh.indices_.insert(mesh.indices_.end(), {t.x, t.y, t.z});
    }
    return out;
}

/**
 * @brief Adds face numbers and an extra bit of precision absent in float storage.
 * @param mesh Tetrahedral source geometry.
 * @param id Case index.
 * @param bytes Output 3MF.
 */
void Tagged(const Geometry& mesh, unsigned id, std::string& bytes) {
    std::array<glm::dvec3, 4>    points;
    std::array<std::uint32_t, 4> tags;
    for (unsigned i = 0; i < 4; ++i) {
        points[i] = mesh.mesh_.points_[i];
        tags[i]   = (id + i) % 7;
    }
    points[1].x           = std::nextafter(points[1].x, points[1].x + 1.);
    const auto       name = "shape-" + std::to_string(id);
    const TaggedBody body{name, points, kFaces, tags, 7};
    Check(SaveTagged3mf(std::span(&body, 1), bytes), "tagged encode");
}

/**
 * @brief Checks the reloaded geometry and every channel at the native resolution.
 * @param source Original geometry.
 * @param copy Round-trip result.
 * @param lane Index of the representation under test.
 */
void Compare(const Geometry& source, const Geometry& copy, unsigned lane) {
    Check(bool(copy), "decode");
    if (lane < 6) {
        Check(copy.surfaces_.size() == 1, "surface count");
        const auto& a = std::get<Tensor>(*source.surfaces_[0].Form());
        const auto& b = std::get<Tensor>(*copy.surfaces_[0].Form());
        Check(a.basis_ == b.basis_ && a.controls_ == b.controls_, "changed weighted surface");
        for (double u : {0., .25, .5, .75, 1.}) {
            for (double v : {0., .375, 1.}) {
                Check(
                    source.surfaces_[0].Point(u, v).value() ==
                        copy.surfaces_[0].Point(u, v).value(),
                    "changed surface samples");
            }
        }
    } else if (lane < 8) {
        Check(copy.curves_.size() == 1, "curve count");
        const auto& a = source.curves_[0];
        const auto& b = copy.curves_[0];
        Check(
            a.Space() == b.Space() && std::ranges::equal(a.Controls(), b.Controls()),
            "changed curve");
    } else if (lane < 13) {
        Check(
            source.cloud_.positions_ == copy.cloud_.positions_ &&
                source.cloud_.colors_ == copy.cloud_.colors_ &&
                source.cloud_.attributes_ == copy.cloud_.attributes_,
            "changed scan");
    } else {
        const auto& a = source.mesh_;
        const auto& b = copy.mesh_;
        Check(
            a.sizes_ == b.sizes_ && a.indices_.size() == b.indices_.size() && b.points_.size() == 4,
            "changed topology size");
        double volume = 0.;
        for (std::size_t i = 0; i < a.indices_.size(); i += 3) {
            for (unsigned j = 0; j < 3; ++j) {
                Check(
                    a.points_.at(a.indices_[i + j]) == b.points_.at(b.indices_[i + j]),
                    "changed corner");
            }
            const auto p = glm::dvec3(b.points_.at(b.indices_[i]));
            const auto q = glm::dvec3(b.points_.at(b.indices_[i + 1]));
            const auto r = glm::dvec3(b.points_.at(b.indices_[i + 2]));
            volume += glm::dot(p, glm::cross(q, r));
        }
        const auto expected =
            double(a.points_[1].x - a.points_[0].x) * a.points_[2].y * a.points_[3].z;
        Check(volume == expected, "signed volume");
    }
}

/**
 * @brief Forces a structural contradiction and requires transactional failure.
 * @param bytes Previously valid file, mutated in place after the reference copy.
 * @param lane Test representation index.
 */
void Negative(std::string& bytes, unsigned lane) {
    if (lane >= 8 && lane <= 10) {
        bytes += "\n1 2 invalid\n";
    } else if (lane == 13) {
        bytes += "\nf 1 2 0\n";
    } else {
        bytes.resize(bytes.size() / 2);
    }
    auto invalid = LoadGeometry(bytes, kFormats[lane]);
    Check(
        !invalid && invalid.curves_.empty() && invalid.surfaces_.empty() &&
            invalid.cloud_.Empty() && invalid.mesh_.Empty(),
        "partial or invalid accepted");
}

/**
 * @brief Writes a framed reference corpus for independent readers.
 * @param folder Output prefix, in an existing temporary directory.
 * @param rounds Number of distinct geometries for each lane.
 */
void Run(const std::filesystem::path& folder, unsigned rounds) {
    static_assert(std::endian::native == std::endian::little);
    std::cout << "lane,cases,bytes,encode_ns,decode_ns\n";
    for (unsigned lane = 0; lane < kFormats.size(); ++lane) {
        const auto file = folder / (std::string(kNames[lane]) + ".bin");
        Check(!std::filesystem::exists(file), "corpus already exists");
        std::ofstream corpus(file, std::ios::binary);
        corpus.exceptions(std::ios::failbit | std::ios::badbit);
        std::uint64_t   total = 0;
        Clock::duration write{}, read{};
        for (unsigned id = 0; id < rounds; ++id) {
            try {
                const auto  source = lane < 6    ? Patch(id, lane % 3)
                                     : lane < 8  ? Path(id, lane == 7)
                                     : lane < 13 ? Scan(id)
                                                 : Tetrahedron(id);
                std::string bytes;
                const auto  a = Clock::now();
                if (lane == 19) {
                    Tagged(source, id, bytes);
                } else {
                    Check(SaveGeometry(source, kFormats[lane], bytes), "encode");
                }
                const auto b    = Clock::now();
                const auto copy = LoadGeometry(bytes);
                const auto c    = Clock::now();
                write += b - a;
                read += c - b;
                Compare(source, copy, lane);
                const auto n = std::uint32_t(bytes.size());
                corpus.write(reinterpret_cast<const char*>(&n), sizeof(n));
                corpus.write(bytes.data(), n);
                total += n;
                Negative(bytes, lane);
            } catch (const std::exception& failure) {
                throw std::runtime_error(
                    std::string(kNames[lane]) + " case " + std::to_string(id) + " " +
                    failure.what());
            }
        }
        corpus.close();
        std::cout << kNames[lane] << "," << rounds << "," << total << ","
                  << std::chrono::duration_cast<std::chrono::nanoseconds>(write).count() << ","
                  << std::chrono::duration_cast<std::chrono::nanoseconds>(read).count() << "\n";
    }
}
}

/**
 * @brief Executes every lane with deterministic inputs.
 * @param argc Output path and optional number of shapes per lane.
 * @param argv New corpus location and case count.
 * @return Zero after all round trips and all negative controls passed.
 */
int main(int argc, char** argv) {
    try {
        Check(argc == 2 || argc == 3, "supply the output path and optional case count");
        const auto count = argc == 3 ? std::stoul(argv[2]) : 5000ul;
        Check(count > 0 && count <= 100000, "invalid case count");
        Run(argv[1], unsigned(count));
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << "\n";
        return 1;
    }
}
