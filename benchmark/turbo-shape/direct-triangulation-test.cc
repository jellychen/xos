/**
 * @file direct-triangulation-test.cc
 * @brief Verifies complete corner emission for mixed, repeated, folded and crossing polygons.
 */

#include <soup/soup.h>
#include <soup/tess/tess.h>
#include <soup/tess/triangulator.h>
#include <tessellation/tess.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace {

using namespace XOS::TS;

/**
 * @brief Checks release invariants independently of compiler assertions.
 * @param valid Condition under test.
 * @param message Failed invariant.
 * @throws std::runtime_error On a missing or incorrect result.
 */
void Check(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Builds face-local UVs encoding each original slot, even for duplicate vertex indices.
 * @param count Number of input polygons.
 * @return Triangle, quad and larger polygons separated in model space.
 */
Soup Build(size_t count) {
    Soup  soup;
    auto& sizes = soup.FacesVerticesCount();
    sizes.Resize(count);
    size_t slots = 0;
    for (size_t f = 0; f < count; ++f) {
        sizes[f] = f % 4 == 0 ? 3 : f % 4 == 1 ? 4 : 5 + (f * 17 + f / 7) % 27;
        slots += sizes[f];
    }
    soup.Vertices().Resize(slots);
    soup.FacesIndices().Resize(slots);
    soup.FacesVerticesUv().Resize(slots);

    /*
     * Include collapsed, retraced, collinear, self-crossing, concave, folded,
     * clockwise and counterclockwise loops in each range of the corpus.
     */
    size_t base = 0;
    for (size_t f = 0; f < count; ++f) {
        const auto  degree = sizes[f];
        const auto  kind   = f / 4 % 9;
        const auto  origin = glm::vec3(float(f % 500) * 5, float(f / 500) * 5, 0);
        const float scale  = 1 + float(f % 37) / 128.f;
        for (uint32_t i = 0; i < degree; ++i) {
            const double step   = kind == 3 ? 2 : kind == 4 ? -1 : 1;
            const double angle  = step * 2 * std::numbers::pi * i / degree;
            const double radius = kind == 5 && i % 2 ? .2 : 1;
            glm::vec3    p(
                radius * std::cos(angle), radius * std::sin(angle), kind == 6 && i % 2 ? 1.5 : 0);
            if (kind == 0 || kind == 1) {
                p = glm::vec3(kind == 0 ? 0.f : float(i) / degree, 0, 0);
            } else if (kind == 7 && i + 1 == degree) {
                p = glm::vec3(1, 0, 0);
            }
            soup.Vertices()[base + i]        = origin + p * scale;
            soup.FacesIndices()[base + i]    = uint32_t(base + (kind == 2 && i == 1 ? 0 : i));
            soup.FacesVerticesUv()[base + i] = glm::vec2(float(f), float(i));
        }
        base += degree;
    }
    return soup;
}

/**
 * @brief Verifies triangle counts, identity, UVs and every directed polygon boundary edge.
 * @param soup Packed control polygons.
 * @param result Emitted triples in polygon order.
 */
void Audit(const Soup& soup, const SoupTrianglesIndicesContainer& result) {
    const auto   indices  = result.Indices().Data();
    const auto   uv       = result.TriangleUV();
    const auto   sizes    = soup.FacesVerticesCount().View();
    const size_t expected = 3 * (soup.FacesIndices().Count() - 2 * sizes.size());
    Check(
        uv.size() == expected && result.Indices().Count() == expected, "Incomplete triangle data");

    size_t base = 0, target = 0;
    Tess   tess(&soup.Vertices()[0].x);
    for (size_t face = 0; face < sizes.size(); ++face) {
        const auto n     = sizes[face];
        const auto count = 3 * (n - 2);
        Check(
            result.FaceIndicesStart()[face] == target && result.FaceIndicesCount()[face] == count,
            "Wrong per-face range");
        tess.Subdivision(soup.FacesIndices().Data() + base, n);
        Check(tess.TrianglesCount() == n - 2, "Single-face path dropped a triangle");
        std::array<int, 32 * 32> boundary{};
        for (uint32_t i = 0; i < count; ++i) {
            const auto a     = target + i;
            const auto b     = i % 3 == 2 ? a - 2 : a + 1;
            const auto first = unsigned(uv[a].y), second = unsigned(uv[b].y);
            Check(
                uv[a].x == float(face) && first < n && second < n && first != second &&
                    soup.FacesIndices()[base + first] == indices[a] &&
                    tess.Triangles()[i / 3][i % 3] == indices[a],
                "Wrong original corner or chart");
            ++boundary[32 * first + second];
            --boundary[32 * second + first];
        }

        /*
         * Internal diagonals cancel in corner space, including when the geometric
         * endpoints coincide. Each perimeter segment must be used exactly once.
         */
        for (uint32_t i = 0; i < n; ++i) {
            const auto next = (i + 1) % n;
            --boundary[32 * i + next];
            ++boundary[32 * next + i];
        }
        Check(
            std::all_of(boundary.begin(), boundary.end(), [](int v) { return v == 0; }),
            "Directed boundary mismatch");
        target += count;
        base += n;
    }
}

/**
 * @brief Compares vectorized blocks and scalar tails to one-face calls with independent UVs.
 * @param faces Number of polygons including an incomplete vector block.
 */
void CheckUniform(size_t faces) {
    for (const unsigned degree : {3u, 4u}) {
        const size_t slots = degree * faces;
        Soup         soup(slots, 0, 0, 0, 0, slots, faces, faces, slots);
        uint32_t     state  = 917;
        const auto   random = [&] {
            state = state * 1664525u + 1013904223u;
            return float(state >> 8) / 8388608.f - 1.f;
        };
        for (size_t f = 0; f < faces; ++f) {
            soup.FacesVerticesCount()[f] = degree;
            soup.FacesVerticesStart()[f] = uint32_t(f * degree);
            const float scale            = f % 19 == 0 ? 1e30f : f % 23 == 0 ? 1e-30f : 1.f;
            for (unsigned i = 0; i < degree; ++i) {
                const auto  slot = f * degree + i;
                const float x = random(), y = random(), z = f % 3 == 0 ? random() : 0;
                soup.Vertices()[slot]        = glm::vec3(x, y, z) * scale;
                soup.FacesIndices()[slot]    = uint32_t(f % 11 == 0 ? f * degree : slot);
                soup.FacesVerticesUv()[slot] = {float(f), float(i)};
            }
        }

        /*
         * An explicit offset cache must not change either output. In particular
         * it cannot bypass index checks when the offsets happen to be contiguous.
         */
        SoupTrianglesIndicesContainer result;
        Check(SoupTriangulator::Perform(&soup, &result, true), "Uniform charts");
        Audit(soup, result);
        const auto last                = soup.FacesIndices()[slots - 1];
        soup.FacesIndices()[slots - 1] = UINT32_MAX;
        Check(
            !SoupTriangulator::Perform(&soup, &result, true) && result.Empty(),
            "Explicit starts bypassed bounds checking");
        soup.FacesIndices()[slots - 1] = last;
        soup.FacesVerticesStart().Clear();
        Check(SoupTriangulator::Perform(&soup, &result), "Implicit uniform charts");
        Audit(soup, result);
        soup.FacesIndices()[slots - 1] = UINT32_MAX;
        Check(
            !SoupTriangulator::Perform(&soup, &result, true) && result.Empty() &&
                result.TriangleUV().empty(),
            "Invalid tail index published");
        soup.FacesIndices()[slots - 1] = uint32_t(slots - 1);
        soup.Vertices()[0].y           = std::numeric_limits<float>::infinity();
        Check(
            !SoupTriangulator::Perform(&soup, &result, true) && result.Empty(),
            "Nonfinite input published");
    }
}

/**
 * @brief Rules out a crossing fan on a simple, highly concave ring in either winding.
 */
void CheckLargeRing() {
    constexpr size_t kCorners     = 8192;
    auto             mesh         = std::make_shared<Soup>(kCorners, 0, 0, 0, 0, kCorners, 0, 1, 0);
    mesh->FacesVerticesCount()[0] = kCorners;
    for (int sign : {1, -1}) {
        double reference = 0;
        for (size_t i = 0; i < kCorners; ++i) {
            const double angle      = sign * 2 * std::numbers::pi * i / kCorners;
            const double radius     = i % 2 ? .6 : 1;
            mesh->Vertices()[i]     = {radius * std::cos(angle), radius * std::sin(angle), 0};
            mesh->FacesIndices()[i] = uint32_t(i);
        }
        for (size_t i = 0; i < kCorners; ++i) {
            const auto a = glm::dvec3(mesh->Vertices()[i]);
            const auto b = glm::dvec3(mesh->Vertices()[(i + 1) % kCorners]);
            reference += a.x * b.y - a.y * b.x;
        }

        /*
         * Unsigned area would conceal a reversed ear. Compare the signed area
         * of each ear first, then the total against the independent line integral.
         */
        SoupTrianglesIndicesContainer out;
        Check(
            SoupTriangulator::Perform(mesh.get(), &out) && out.FacesCount() == kCorners - 2,
            "Large ring count");
        double     total = 0;
        const auto point = [&](size_t slot) {
            return glm::dvec3(mesh->Vertices()[out.Indices()[slot]]);
        };
        for (size_t i = 0; i < out.Indices().Count(); i += 3) {
            const auto   a = point(i), b = point(i + 1), c = point(i + 2);
            const double area = glm::cross(b - a, c - a).z;
            Check(sign * area > 0, "Inverted ear on a simple ring");
            total += area;
        }
        Check(std::abs(total - reference) < 1e-10, "Large polygon area changed");
        SoupTess render;
        Check(
            render.Build(mesh, 45, false) && render.Indices().size() == out.Indices().Count(),
            "Incomplete large render ring");
    }
}

/**
 * @brief Exercises padded corner UVs and both rendering normal modes on collapsed geometry.
 */
void CheckRendering() {
    auto mesh = std::make_shared<Soup>(Build(216));
    for (bool split : {false, true}) {
        SoupTess render;
        Check(
            render.Build(mesh, 45, split) &&
                render.Indices().size() ==
                    3 * (mesh->FacesIndices().Count() - 2 * mesh->FacesCount()),
            "Shading path dropped triangles");
        for (auto normal : render.VerticesNormal()) {
            Check(
                std::isfinite(normal.x) && std::isfinite(normal.y) && std::isfinite(normal.z),
                "Nonfinite shading normal");
        }
    }

    Soup padded(1, 0, 0, 0, 0, 6, 1, 1, 6);
    padded.Vertices()[0]           = glm::vec3(0);
    padded.FacesVerticesCount()[0] = 4;
    padded.FacesVerticesStart()[0] = 2;
    padded.FacesIndices()[0] = padded.FacesIndices()[1] = UINT32_MAX;
    for (size_t i = 2; i < 6; ++i) {
        padded.FacesIndices()[i]    = 0;
        padded.FacesVerticesUv()[i] = glm::vec2(float(i), 0);
    }
    SoupTrianglesIndicesContainer out;
    Check(
        SoupTriangulator::Perform(&padded, &out) && out.TriangleUV().size() == 6 &&
            out.TriangleUV()[0].x == 2 && out.TriangleUV()[5].x == 5,
        "Lost repeated padded corner");
    padded.FacesIndices()[4] = 1;
    Check(
        !SoupTriangulator::Perform(&padded, &out) && out.Empty() && out.TriangleUV().empty(),
        "Out-of-range index published");
}

}

/**
 * @brief Tests separate serial and worker paths and reports a warm median without audit time.
 * @param argc Number of arguments.
 * @param argv Optional polygon count.
 * @return Nonzero if any complete-emission or corner invariant failed.
 */
int main(int argc, char** argv) {
    try {
        const size_t count = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 8192;
        Check(count > 0 && count <= 1000000, "Invalid test size");
        CheckRendering();
        for (size_t tail = 1; tail < 4; ++tail) {
            CheckUniform(8192 + tail);
        }
        CheckLargeRing();
        auto                          mesh = Build(count);
        SoupTrianglesIndicesContainer serial, parallel;
        Check(SoupTriangulator::Perform(&mesh, &serial, false), "Serial direct emission");
        Audit(mesh, serial);
        Check(SoupTriangulator::Perform(&mesh, &parallel, true), "Parallel direct emission");
        Check(
            std::equal(
                serial.Indices().Data(),
                serial.Indices().Data() + serial.Indices().Count(),
                parallel.Indices().Data(),
                parallel.Indices().Data() + parallel.Indices().Count()) &&
                std::equal(
                    serial.TriangleUV().begin(),
                    serial.TriangleUV().end(),
                    parallel.TriangleUV().begin(),
                    parallel.TriangleUV().end()) &&
                std::equal(
                    serial.FaceIndicesStart().Data(),
                    serial.FaceIndicesStart().Data() + count,
                    parallel.FaceIndicesStart().Data()) &&
                std::equal(
                    serial.FaceIndicesCount().Data(),
                    serial.FaceIndicesCount().Data() + count,
                    parallel.FaceIndicesCount().Data()),
            "Parallel ordering changed");
        std::array<double, 7> times;
        for (double& time : times) {
            const auto start = std::chrono::steady_clock::now();
            Check(SoupTriangulator::Perform(&mesh, &parallel, true), "Repeated direct emission");
            time =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                    .count();
        }
        std::sort(times.begin(), times.end());
        std::printf(
            "polygons=%zu triangles=%zu uv_corners=%zu median_ms=%.6f\n",
            count,
            serial.FacesCount(),
            serial.TriangleUV().size(),
            times[3]);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
