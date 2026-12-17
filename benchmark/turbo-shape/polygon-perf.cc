/**
 * @file polygon-perf.cc
 * @brief Compares full polygon buffers and timings for a closed periodic sheet.
 */

#include <soup/soup-builder.h>
#include <soup/soup.h>
#include <soup/modifier/op.h>
#include <soup/tess/tess.h>
#include <soup/tess/triangulator.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;

/**
 * @brief Creates consistently oriented triangle or quad rings with no seam duplicates.
 * @param width Samples around the major circle.
 * @param height Samples around the tube.
 * @param triangles Split each quad along the same diagonal.
 * @return Closed torus with deterministic coordinates and corner order.
 */
std::shared_ptr<Soup> Torus(unsigned width, unsigned height, bool triangles) {
    const size_t cells = size_t(width) * height;
    SoupBuilder  builder(cells, cells * (triangles ? 6 : 4), cells * (triangles ? 2 : 1));
    auto*        positions = builder.Vertices();
    auto*        indices   = builder.FacesIndices();
    auto*        counts    = builder.FacesIndicesCount();
    for (unsigned j = 0; j < height; ++j) {
        const double v = 2 * std::numbers::pi * j / height;
        for (unsigned i = 0; i < width; ++i) {
            const double u  = 2 * std::numbers::pi * i / width;
            *positions++    = (3 + std::cos(v)) * std::cos(u);
            *positions++    = (3 + std::cos(v)) * std::sin(u);
            *positions++    = std::sin(v);
            const auto next = (i + 1) % width, row = (j + 1) % height;
            const auto a = j * width + i, b = j * width + next, c = row * width + next,
                       d = row * width + i;
            *indices++   = a;
            *indices++   = b;
            *indices++   = c;
            if (triangles) {
                *counts++  = 3;
                *indices++ = a;
                *indices++ = c;
                *counts++  = 3;
            } else {
                *counts++ = 4;
            }
            *indices++ = d;
        }
    }
    return builder.Create();
}

/**
 * @brief Fingerprints every byte of the requested buffer outside the timed interval.
 * @param data Contiguous geometry or normal storage.
 * @param size Number of bytes in the logical output.
 * @param hash Previous digest when combining output channels.
 * @return Updated FNV-1a checksum.
 */
uint64_t Digest(const void* data, size_t size, uint64_t hash = 14695981039346656037ull) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return hash;
}

/**
 * @brief Measures warmed complete calls and hashes their final result.
 * @param operation CSV label.
 * @param count Number of independent timings.
 * @param run Operation receiving the repetition index.
 * @param verify Function producing the complete output digest.
 */
template <class Operation, class Verify>
void Measure(const char* operation, unsigned count, const Operation& run, const Verify& verify) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    run(0);
    for (unsigned i = 0; i < count; ++i) {
        const auto begin = Clock::now();
        run(i + 1);
        times.push_back(std::chrono::duration<double, std::milli>(Clock::now() - begin).count());
    }
    std::sort(times.begin(), times.end());
    const auto checksum = verify();
    std::printf(
        "%s,%.7f,%llu\n",
        operation,
        times[times.size() / 2],
        static_cast<unsigned long long>(checksum));
}

}

/**
 * @brief Times operators on the same input order used by the independent reference driver.
 * @param argc Number of arguments.
 * @param argv Optional width, height, triangular flag, odd repetitions and --indices.
 * @return Zero after each output has the requested size.
 */
int main(int argc, char** argv) {
    const unsigned columns   = argc > 1 ? std::stoul(argv[1]) : 256;
    const unsigned rows      = argc > 2 ? std::stoul(argv[2]) : 208;
    const bool     triangles = argc > 3 && std::stoi(argv[3]) != 0;
    const unsigned count     = argc > 4 ? std::stoul(argv[4]) : 11;
    if (columns < 3 || rows < 3 || !(count % 2) || size_t(columns) * rows > UINT32_MAX / 6) {
        throw std::invalid_argument("Invalid dimensions or even repetition count");
    }
    auto       mesh        = Torus(columns, rows, triangles);
    const bool indicesOnly = argc > 5 && std::string_view(argv[5]) == "--indices";
    if (!indicesOnly) {
        SoupOP    op(mesh.get());
        glm::mat4 matrix(1.0f);
        matrix[0][1]       = 0.125f;
        matrix[2][0]       = 0.0625f;
        matrix[3][2]       = 0.25f;
        const auto inverse = glm::inverse(matrix);
        Measure(
            "transform",
            count,
            [&](unsigned i) { op.Transform(i % 2 ? inverse : matrix); },
            [&] { return Digest(mesh->Vertices().Data(), mesh->Vertices().Count() * 12); });

        /*
         * Avoid accumulating transformation error in the normal or tessellation inputs.
         */
        mesh = Torus(columns, rows, triangles);
        Measure(
            "face-normal",
            count,
            [&](unsigned) { mesh->CalcFacesNormal(); },
            [&] { return Digest(mesh->FacesNormal().Data(), mesh->FacesNormal().Count() * 12); });
        Measure(
            "vertex-normal",
            count,
            [&](unsigned) { mesh->CalcVerticesNormal(); },
            [&] {
                return Digest(mesh->VerticesNormal().Data(), mesh->VerticesNormal().Count() * 12);
            });
    }

    /*
     * The index path chooses its own quad diagonal and emits per-face ranges.
     * Compare its three output arrays separately from the shading path.
     */
    SoupTrianglesIndicesContainer topology;
    Measure(
        "tess-indices",
        count,
        [&](unsigned) {
            if (!SoupTriangulator::Perform(mesh.get(), &topology, true)) {
                throw std::runtime_error("Index triangulation failed");
            }
        },
        [&] {
            const auto& values = topology.Indices();
            const auto& ranges = topology.FaceIndicesStart();
            const auto& sizes  = topology.FaceIndicesCount();
            if (values.Count() != size_t(columns) * rows * 6 ||
                ranges.Count() != size_t(columns) * rows * (triangles ? 2 : 1) ||
                ranges.Count() != sizes.Count()) {
                throw std::runtime_error("Incomplete triangle ranges");
            }
            auto hash = Digest(values.Data(), values.Count() * sizeof(uint32_t));
            hash      = Digest(ranges.Data(), ranges.Count() * sizeof(uint32_t), hash);
            return Digest(sizes.Data(), sizes.Count() * sizeof(uint32_t), hash);
        });

    if (indicesOnly) {
        return 0;
    }

    /*
     * A zero-degree threshold forces actual splits on the curved mesh. Compare
     * reused scratch with a fresh object, including destruction of its predecessor.
     */
    for (bool fresh : {false, true}) {
        for (float angle : {-1.0f, 45.0f, 0.0f}) {
            std::optional<SoupTess> result;
            std::string label = angle < 0 ? "tess-smooth" : angle > 0 ? "tess-split" : "tess-sharp";
            if (fresh) {
                label += "-fresh";
            }
            Measure(
                label.c_str(),
                count,
                [&](unsigned i) {
                    if (!i || fresh) {
                        result.emplace();
                    }
                    if (!result->Build(mesh, angle, angle >= 0)) {
                        throw std::runtime_error("Tessellation failed");
                    }
                },
                [&] {
                    if (result->Indices().size() != size_t(columns) * rows * 6 ||
                        result->VerticesNormal().size() != result->Vertices().size()) {
                        throw std::runtime_error("Incomplete tessellation output");
                    }
                    auto hash = Digest(result->Indices().data(), result->Indices().size_bytes());
                    hash = Digest(result->Vertices().data(), result->Vertices().size_bytes(), hash);
                    hash = Digest(
                        result->VerticesNormal().data(),
                        result->VerticesNormal().size_bytes(),
                        hash);
                    return Digest(
                        result->SourceVertexIndices().data(),
                        result->SourceVertexIndices().size_bytes(),
                        hash);
                });
        }
    }
}
