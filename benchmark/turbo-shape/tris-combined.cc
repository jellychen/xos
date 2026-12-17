/**
 * @file tris-combined.cc
 * @brief Exercises radial fans, intersecting sheets, pinched solids and covered degeneracies.
 */

#include <tris/manifold.h>
#include <tris/tris-builder.h>

#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numbers>
#include <random>
#include <stdexcept>

namespace {

using namespace XOS::TS;

/**
 * @brief Records a source row for every triangle that must survive conversion.
 */
struct Model {
    /**
     * @brief Geometry under construction, its valid row numbers and dense allocation counters.
     */
    TrisBuilder           builder_;
    std::vector<uint32_t> rows_;
    uint32_t              points_ = 0, faces_ = 0;

    /**
     * @brief Adds one coordinate without welding coincident source corners.
     * @param p Input position.
     * @return Original vertex slot.
     */
    uint32_t Add(const glm::vec3& p) {
        builder_.AddVertex(p);
        return points_++;
    }

    /**
     * @brief Appends one original triangle in the test winding.
     * @param a First original vertex.
     * @param b Second original vertex.
     * @param c Third original vertex.
     * @param keep Whether this row belongs to the exact output geometry.
     */
    void Face(uint32_t a, uint32_t b, uint32_t c, bool keep = true) {
        builder_.AddFace(a, b, c);
        if (keep) {
            rows_.push_back(faces_);
        }
        ++faces_;
    }

    /**
     * @brief Creates closed shells sharing a vertex or a complete edge.
     * @param a Shared point.
     * @param b Second pole.
     * @param c First new point.
     * @param d Second new point.
     */
    void Tetrahedron(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        Face(a, c, b);
        Face(a, b, d);
        Face(b, c, d);
        Face(c, a, d);
    }

    /**
     * @brief Samples one through-hole with an alternating triangulation and a pinched flap.
     * @param columns Angular grid width.
     * @param rows Circular section subdivisions.
     * @param center Toroidal center.
     */
    void Torus(uint32_t columns, uint32_t rows, float center) {
        const auto first = points_;
        const auto id    = [&](uint32_t x, uint32_t y) {
            return first + (y % rows) * columns + x % columns;
        };
        for (unsigned y = 0; y < rows; ++y) {
            const double b = 2 * std::numbers::pi * y / rows;
            for (unsigned x = 0; x < columns; ++x) {
                const double a      = 2 * std::numbers::pi * x / columns;
                const double radius = 2 + std::cos(b);
                Add(glm::vec3(center + radius * std::cos(a), radius * std::sin(a), std::sin(b)));
            }
        }
        for (unsigned y = 0; y < rows; ++y) {
            for (unsigned x = 0; x < columns; ++x) {
                const auto a = id(x, y), b = id(x + 1, y), c = id(x + 1, y + 1), d = id(x, y + 1);
                if ((x + y) % 2) {
                    Face(a, b, d);
                    Face(d, b, c);
                } else {
                    Face(a, b, c);
                    Face(a, c, d);
                }
            }
        }
        const auto p = Add({center + 3, 1, 1}), q = Add({center + 3, -1, 1});
        Face(first, p, q);
    }

    /**
     * @brief Combines distinct intersecting solids with an over-subscribed axis and collapsed rows.
     * @param seed Unique height and generator stream.
     * @return Mesh with known, independently selected surviving source triangles.
     */
    std::shared_ptr<Tris> Build(unsigned seed) {
        std::minstd_rand random(seed + 9);
        const float      height  = 1.f + float(seed) / 131072.f;
        const unsigned   regions = 2 + random() % 4;
        for (unsigned k = 0; k < regions; ++k) {
            const float x = 6.f * k;
            const auto  a = Add({x, 0, 0}), b = Add({x, 0, height});
            const auto  c = Add({x + 1, 0, .25}), d = Add({x, 1, .5});
            Tetrahedron(a, b, c, d);
            Tetrahedron(a, b, Add({x - 1, 0, .25}), Add({x, -1, .5}));
            Tetrahedron(a, Add({x + 1, 0, -.125}), Add({x, 1, -.5}), Add({x, 0, -1}));
            const unsigned fan = 3 + random() % 14;
            for (unsigned j = 0; j < fan; ++j) {
                const double theta = 2 * std::numbers::pi * j / fan;
                const auto   v     = Add(
                    glm::vec3(x + std::cos(theta), std::sin(theta), .25 + (random() % 20) / 32.));
                if (random() % 3) {
                    Face(a, b, v);
                } else {
                    Face(b, a, v);
                }
            }
            /*
             * The source triangles below collapse to an existing segment or
             * point. A split alone must refuse these, while repair must retain
             * every nonzero row and its coordinates exactly.
             */
            const auto duplicate = Add({x, 0, 0});
            Face(a, b, Add({x, 0, height * .5f}), false);
            Face(duplicate, b, a, false);
            Face(duplicate, a, Add({x, 0, 0}), false);
            const auto left = Add({x - .75f, .2f, -.5f}), right = Add({x + .75f, .2f, -.5f}),
                       tip = Add({x, .2f, 1.5f});
            Face(left, right, tip);
            Face(left, right, Add({x, .5f, 1.5f}));
        }
        Torus(5 + seed % 7, 4 + (seed / 7) % 5, 0);
        if (seed % 3 == 0) {
            Torus(6 + seed % 5, 5, 1);
        }
        return builder_.Commit();
    }
};

/**
 * @brief Exercises an extreme radial edge and a nonorientable strip without recursive search.
 */
void DifficultFans() {
    constexpr uint32_t kSheets = 65536;
    TrisBuilder        fan;
    fan.AddVertex(0, 0, 0);
    fan.AddVertex(0, 0, 1);
    for (uint32_t i = 0; i < kSheets; ++i) {
        const auto u = 2 * std::numbers::pi * i / kSheets;
        fan.AddVertex(std::cos(u), std::sin(u), .5f);
        fan.AddFace(i % 2, 1 - i % 2, 2 + i);
    }
    const auto            source = fan.Commit();
    std::vector<uint32_t> ids;
    const auto            split = TrisManifold::Split(*source, &ids);
    if (!split || split->VerticesCount() != 2 * kSheets || !split->IsManifold() ||
        split->IndicesCount() != 3 * kSheets) {
        throw std::runtime_error("High-incidence radial fan failed");
    }
    for (size_t i = 0; i < split->IndicesCount(); ++i) {
        if (ids[split->Indices()[i]] != source->Indices()[i]) {
            throw std::runtime_error("Radial fan changed a source corner");
        }
    }

    /*
     * Identify the strip ends after a half turn. Preserving the winding of
     * every triangle requires an additional seam in the oriented result.
     */
    TrisBuilder        strip;
    constexpr uint32_t kSegments = 79;
    for (uint32_t i = 0; i < kSegments; ++i) {
        const auto u = 2 * std::numbers::pi * i / kSegments;
        for (double width : {-.2, .2}) {
            const auto radius = 1 + width * std::cos(.5 * u);
            strip.AddVertex(radius * std::cos(u), radius * std::sin(u), width * std::sin(.5 * u));
        }
        const auto a = 2 * i, b = i + 1 == kSegments ? 1u : a + 2,
                   c = i + 1 == kSegments ? 0u : a + 3;
        strip.AddFace(a, b, c);
        strip.AddFace(a, c, a + 1);
    }
    const auto twisted = strip.Commit();
    const auto opened  = TrisManifold::Split(*twisted, &ids);
    if (twisted->IsManifold() || !opened || !opened->IsManifold() ||
        opened->IndicesCount() != twisted->IndicesCount()) {
        throw std::runtime_error("Nonorientable strip failed");
    }
    for (size_t i = 0; i < opened->IndicesCount(); ++i) {
        if (ids[opened->Indices()[i]] != twisted->Indices()[i]) {
            throw std::runtime_error("Nonorientable strip winding changed");
        }
    }
}

/**
 * @brief Checks source row identity, complete topology and the bit pattern of every coordinate.
 * @param seed Current model identifier.
 * @param originals Optional independent solver input stream.
 * @param outputs Optional topology comparison stream.
 * @return Original corner count.
 */
size_t Run(unsigned seed, std::ofstream& originals, std::ofstream& outputs) {
    Model      model;
    const auto mesh       = model.Build(seed);
    const auto before     = mesh->Indices();
    const auto diagnostic = TrisManifold::Inspect(*mesh);
    if (diagnostic.IsManifold() ||
        diagnostic.invalid_faces_.size() + model.rows_.size() != model.faces_ ||
        mesh->IsManifold() || TrisManifold::Split(*mesh)) {
        throw std::runtime_error("Degenerate row selection mismatch");
    }
    std::vector<uint32_t> vertices, faces;
    using Clock        = std::chrono::steady_clock;
    const auto begin   = Clock::now();
    const auto result  = TrisManifold::Repair(*mesh, &vertices, &faces);
    const auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
    if (!result || faces != model.rows_ || mesh->Indices() != before || !result->IsManifold() ||
        !result->ToSoup()->IsManifoldSurface() || result->IndicesCount() != 3 * faces.size()) {
        std::fprintf(stderr, "seed=%u\n", seed);
        throw std::runtime_error("Invalid topology or lost triangles");
    }
    if (originals.is_open()) {
        originals << faces.size();
        outputs << 1 << " " << vertices.size() << " " << elapsed;
    }
    for (size_t c = 0; c < result->IndicesCount(); ++c) {
        const auto u = before[3 * faces[c / 3] + c % 3];
        const auto v = result->Indices()[c];
        if (vertices.at(v) != u) {
            throw std::runtime_error("Winding or original corner changed");
        }
        for (int k = 0; k < 3; ++k) {
            if (std::bit_cast<uint32_t>(result->Vertices()[v][k]) !=
                std::bit_cast<uint32_t>(mesh->Vertices()[u][k])) {
                throw std::runtime_error("Vertex moved");
            }
        }
        if (originals.is_open()) {
            originals << " " << u;
            outputs << " " << v;
        }
    }
    if (originals.is_open()) {
        originals << "\n";
        outputs << "\n";
    }
    if (seed % 128 == 0) {
        const auto again = TrisManifold::Split(*result);
        if (!again || again->Indices() != result->Indices()) {
            throw std::runtime_error("Repeated split changed regular mesh");
        }
    }
    return before.size();
}

}

/**
 * @brief Records coverage for independently verified mixed nonmanifold inputs.
 * @param argc Argument count.
 * @param argv Optional number of cases and pair of differential corpus paths.
 * @return Zero only if every check passes.
 */
int main(int argc, char** argv) {
    DifficultFans();
    const unsigned count = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 100000;
    std::ofstream  originals, outputs;
    if (argc > 3) {
        originals.open(argv[2]);
        outputs.open(argv[3]);
        if (!originals || !outputs) {
            return 1;
        }
    }
    size_t corners = 0;
    for (unsigned i = 0; i < count; ++i) {
        corners += Run(i, originals, outputs);
    }
    std::printf("combined_tris=%u original_corners=%zu\n", count, corners);
    return 0;
}
