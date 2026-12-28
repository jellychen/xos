/**
 * @file skin-stress.cc
 * @brief Exercises skeleton topology, sampling limits and concurrent builds with reproducible
 * cases.
 */

#include "skin/skin.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <string_view>
#include <thread>
#include <vector>

#include <glm/geometric.hpp>

namespace {

using namespace XOS::TS;
using Skin::Graph;
using Skin::Status;

/**
 * @brief Identifies a deterministic input even when an assertion fails on a worker.
 */
thread_local unsigned caseId = 0;

/**
 * @brief Stops on the first incorrect publication or unexpected status in release builds.
 * @param ok Contract under test.
 * @param reason Description of the failed invariant.
 */
void Check(bool ok, const char* reason) {
    if (!ok) {
        std::fprintf(stderr, "case %u failed: %s\n", caseId, reason);
        std::abort();
    }
}

/**
 * @brief Incorporates a word of output in a deterministic order-sensitive checksum.
 * @param hash Accumulator to update.
 * @param bits Raw position component, face size, index or result code.
 */
void Mix(uint64_t& hash, uint32_t bits) {
    hash = (hash ^ bits) * 1099511628211ull;
}

/**
 * @brief Reconstructs opposite halfedges and walks closed vertex stars independently of Soup.
 * @param mesh Returned mesh, borrowed for the audit.
 * @param components Expected number of disjoint solid shells.
 * @param cycles Independent loops in the original skeleton.
 * @param hash Running checksum including positions, degrees and corner order.
 */
void Audit(const Soup& mesh, size_t components, size_t cycles, uint64_t& hash) {
    /*
     * Group outgoing halfedges by origin and retain the next corner of every face.
     */
    const auto p     = mesh.Vertices().View();
    const auto ids   = mesh.FacesIndices().View();
    const auto sizes = mesh.FacesVerticesCount().View();
    Check(
        !p.empty() && !sizes.empty() && ids.size() % 2 == 0 && mesh.LooseEdgesIndices().Empty() &&
            mesh.FacesVerticesStart().Empty(),
        "invalid packed layout");
    std::vector<uint32_t> heads(p.size(), UINT32_MAX), link(ids.size()), next(ids.size()),
        opposite(ids.size(), UINT32_MAX);
    std::vector<double> volumes(ids.size(), 0);
    for (const auto& point : p) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            Check(std::isfinite(point[axis]), "nonfinite point");
            Mix(hash, std::bit_cast<uint32_t>(point[axis]));
        }
    }
    uint32_t start = 0;
    for (auto size : sizes) {
        Check((size == 3 || size == 4) && start + size <= ids.size(), "invalid face range");
        Mix(hash, size);
        for (uint32_t j = 0; j < size; ++j) {
            const auto h = start + j, v = ids[h];
            Check(v < p.size(), "index outside point array");
            for (uint32_t q = start; q < h; ++q) {
                Check(ids[q] != v, "repeated face corner");
            }
            Mix(hash, v);
            link[h]  = heads[v];
            heads[v] = h;
            next[h]  = start + (j + 1) % size;
        }

        /*
         * Check every corner, including the unused diagonal of each quad.
         */
        for (uint32_t h = start; h < start + size; ++h) {
            const glm::dvec3 a(p[ids[h]]), b(p[ids[next[h]]]), c(p[ids[next[next[h]]]]);
            const auto       n = glm::cross(b - a, c - a);
            Check(glm::dot(n, n) > 0, "collapsed corner");
            if (h + 2 < start + size) {
                volumes[start] += glm::dot(a - glm::dvec3(p.front()), n);
            }
        }
        start += size;
    }
    Check(start == ids.size(), "unused indices");

    /*
     * Find the unique reverse use through the destination vertex. Twin involution
     * rejects multiple same-direction uses even when both directions are present.
     */
    for (uint32_t h = 0; h < ids.size(); ++h) {
        for (auto t = heads[ids[next[h]]]; t != UINT32_MAX; t = link[t]) {
            if (ids[next[t]] == ids[h]) {
                Check(opposite[h] == UINT32_MAX, "duplicate reverse halfedge");
                opposite[h] = t;
            }
        }
        Check(opposite[h] != UINT32_MAX, "boundary halfedge");
    }
    for (auto first : heads) {
        size_t degree = 0;
        for (auto h = first; h != UINT32_MAX; h = link[h]) {
            ++degree;
        }
        Check(degree >= 3, "isolated vertex or dangling face");
        auto h = first;
        for (size_t i = 0; i < degree; ++i) {
            Check(opposite[opposite[h]] == h, "asymmetric twin");
            h = next[opposite[h]];
            Check((h == first) == (i + 1 == degree), "disconnected vertex fan");
        }
    }

    /*
     * Flood across both face boundaries and twins. Each component must enclose positive volume.
     */
    std::vector<uint32_t>      pending;
    std::vector<unsigned char> seen(ids.size(), 0);
    size_t                     shells = 0;
    for (uint32_t seed = 0; seed < ids.size(); ++seed) {
        if (seen[seed]) {
            continue;
        }
        ++shells;
        double volume = 0;
        pending.push_back(seed);
        seen[seed] = 1;
        while (!pending.empty()) {
            const auto h = pending.back();
            pending.pop_back();
            volume += volumes[h];
            for (auto other : {opposite[h], next[h]}) {
                if (!seen[other]) {
                    seen[other] = 1;
                    pending.push_back(other);
                }
            }
        }
        Check(volume > 0 && std::isfinite(volume), "inverted or flat shell");
    }
    Check(shells == components, "component count");
    Check(
        p.size() + sizes.size() + 2 * cycles == ids.size() / 2 + 2 * shells,
        "lost or extra handle");
}

/**
 * @brief Builds a square lattice of shared loops with uniform section widths.
 * @param side Number of nodes on each axis.
 * @param radius Base section half width.
 * @return Connected grid with four-way junctions.
 */
Graph Grid(unsigned side, double radius) {
    Graph graph;
    graph.nodes_.reserve(side * side);
    graph.edges_.reserve(2 * side * (side - 1));
    for (unsigned i = 0; i < side * side; ++i) {
        const auto id = graph.Add({2.0 * (i % side), 2.0 * (i / side), 0.0}, radius);
        if (i % side) {
            graph.Connect(id - 1, id);
        }
        if (i >= side) {
            graph.Connect(id, id - side);
        }
    }
    return graph;
}

/**
 * @brief Generates ten families with exact component counts and known cycle ranks.
 * @param family Geometry family in the range zero through nine.
 * @param sample Reproducible size, phase and width selector.
 * @return Valid graph including closed spatial curves and high-valence junctions.
 */
Graph Shape(unsigned family, unsigned sample) {
    /*
     * The irrational phase varies dimensions even when node counts repeat.
     */
    const double phase = sample * 2.399963229728653;
    const double r     = 0.15 + 0.025 * std::sin(phase);
    Graph        graph;
    switch (family) {
    case 0: {
        /*
         * Independent widths on a gently curved open polyline.
         */
        const unsigned n = 3 + sample % 16;
        for (unsigned i = 0; i < n; ++i) {
            graph.Add(
                {double(i), 0.3 * std::sin(phase + 0.4 * i), 0.2 * std::cos(0.3 * i)},
                {r, 0.11 + 0.02 * std::cos(i + phase)});
            if (i) {
                graph.Connect(i - 1, i);
            }
        }
        break;
    }
    case 1:
    case 2: {
        /*
         * Spatial cycles with alternating edge orientation and optional radial branches.
         */
        const unsigned n = 6 + sample % 17;
        for (unsigned i = 0; i < n; ++i) {
            const auto angle = 2 * std::numbers::pi * i / n;
            graph.Add(
                {3 * std::cos(angle), 3 * std::sin(angle), 0.3 * std::sin(phase + 2 * angle)}, r);
            if ((sample + i) % 2) {
                graph.Connect(i, (i + 1) % n);
            } else {
                graph.Connect((i + 1) % n, i);
            }
        }
        if (family == 2) {
            for (unsigned i = 0; i < n; i += 3) {
                const auto tip = graph.nodes_[i].position_ * 1.5;
                graph.Connect(i, graph.Add(tip, r * 0.8));
            }
        }
        break;
    }
    case 3: {
        /*
         * Several loops sharing a single hub, with nonintersecting radial sectors.
         */
        const unsigned n = 2 + sample % 4;
        graph.Add({0, 0, 0}, r);
        for (unsigned i = 0; i < 2 * n; i += 2) {
            const auto a = std::numbers::pi * i / n, b = std::numbers::pi * (i + 1) / n;
            const auto left  = graph.Add({3 * std::cos(a), 3 * std::sin(a), 0}, r);
            const auto right = graph.Add({3 * std::cos(b), 3 * std::sin(b), 0}, r);
            graph.Connect(0, left);
            graph.Connect(left, right);
            graph.Connect(right, 0);
        }
        break;
    }
    case 4: {
        /*
         * Two opposite poles joined by three to eight distinct paths.
         */
        const unsigned n = 3 + sample % 6;
        graph.Add({0, 0, -2}, r);
        graph.Add({0, 0, 2}, r);
        for (unsigned i = 0; i < n; ++i) {
            const auto angle = 2 * std::numbers::pi * i / n;
            const auto id    = graph.Add({2 * std::cos(angle), 2 * std::sin(angle), 0}, r);
            graph.Connect(0, id);
            graph.Connect(id, 1);
        }
        break;
    }
    case 5: return Grid(2 + sample % 3, r);
    case 6: {
        /*
         * Separate bodies of different genus. The second component has one loop.
         */
        graph = Grid(2, r);
        graph.Add({0, 0, 3}, {r, 0.25});
        graph.Add({2, 0, 3}, {0.25, r});
        graph.Connect(4, 5);
        break;
    }
    case 7: {
        /*
         * Narrow and wide angles alternate around a planar star.
         */
        const unsigned n = 3 + sample % 14;
        graph.Add({0, 0, 0}, r);
        for (unsigned i = 0; i < n; ++i) {
            const auto angle = (2 * i + 0.12 * std::sin(i + phase)) * std::numbers::pi / n;
            graph.Connect(0, graph.Add({3 * std::cos(angle), 3 * std::sin(angle), 0}, r));
        }
        break;
    }
    case 8: {
        /*
         * Endpoints are distinct in float storage even at very short distances.
         */
        const double length = std::ldexp(1.0 + 0.1 * std::sin(phase), -int(sample % 30));
        graph.Add({0, 0, 0}, {r, 0.25});
        graph.Add({0, 0, length}, {r, 0.25});
        graph.Connect(0, 1);
        break;
    }
    default: {
        /*
         * Repeated T joints exercise simultaneous collars on neighboring nodes.
         */
        const unsigned n = 3 + sample % 9;
        for (unsigned i = 0; i < n; ++i) {
            graph.Add({2.0 * i, 0, 0}, r);
            if (i) {
                graph.Connect(i - 1, i);
            }
        }
        for (unsigned i = 1; i + 1 < n; ++i) {
            graph.Connect(
                i, graph.Add({2.0 * i, (i % 2 ? 2.0 : -2.0), 0.1 * std::sin(phase + i)}, r));
        }
    }
    }
    return graph;
}

/**
 * @brief Exercises repeated clean builds and audits all returned candidates.
 * @param trials Number of variations per family.
 * @param hash Aggregate geometry checksum.
 */
void Exercise(unsigned trials, uint64_t& hash) {
    for (unsigned family = 0; family < 10; ++family) {
        /*
         * Require direct stitching on these well-separated skeletons.
         */
        size_t faces = 0, failed = 0;
        for (unsigned i = 0; i < trials; ++i) {
            caseId                     = family * 100000 + i;
            const auto          graph  = Shape(family, i);
            const size_t        shells = family == 6 ? 2 : 1;
            const size_t        cycles = graph.edges_.size() + shells - graph.nodes_.size();
            const Skin::Options options{.max_samples_ = 0, .max_bands_ = 1 + i % 3};
            Status              status;
            auto                mesh = Skin::Build(graph, options, &status);
            if (!mesh) {
                if (!failed) {
                    std::printf("first rejection %u status %u\n", caseId, unsigned(status));
                }
                ++failed;
                continue;
            }
            Check(status == Status::CAGE, "wrong success status");
            Audit(*mesh, shells, cycles, hash);
            faces += mesh->FacesVerticesCount().Count();
        }
        std::printf("family %u cases %u rejected %zu faces %zu\n", family, trials, failed, faces);
        Check(failed == 0, "unexpected cage rejection");
    }
}

/**
 * @brief Enumerates all simple undirected graphs on the six vertices of an octahedron.
 * @param hash Accumulator for every accepted graph in ascending mask order.
 */
void Exhaustive(uint64_t& hash) {
    /*
     * The only crossing pairs are two or more diameters. Turn off sampling
     * to distinguish required rejections from accidental cage failures.
     */
    Graph graph;
    for (unsigned node = 0; node < 6; ++node) {
        glm::dvec3 position(0);
        position[node / 2] = node % 2 ? -2.0 : 2.0;
        graph.Add(position, 0.12);
    }
    unsigned isolated = 0, crossings = 0, accepted = 0, unexpected = 0;
    for (unsigned mask = 0; mask < 32768; ++mask) {
        caseId = 5000000 + mask;
        graph.edges_.clear();

        /*
         * Merge component labels in the six-element reference graph.
         */
        unsigned                bit = 1, used = 0, diameters = 0, components = 6;
        std::array<unsigned, 6> labels = {0, 1, 2, 3, 4, 5};
        for (unsigned a = 0; a < 6; ++a) {
            for (unsigned b = a + 1; b < 6; ++b, bit <<= 1) {
                if (!(mask & bit)) {
                    continue;
                }
                graph.Connect(a, b);
                used |= (1u << a) | (1u << b);
                diameters += a / 2 == b / 2;
                if (labels[a] != labels[b]) {
                    const unsigned from = labels[b], to = labels[a];
                    std::replace(labels.begin(), labels.end(), from, to);
                    --components;
                }
            }
        }
        Status status;
        auto   mesh = Skin::Build(graph, {.max_samples_ = 0, .max_bands_ = 2}, &status);
        if (used != 63) {
            Check(!mesh && status == Status::INVALID_GRAPH, "isolated node in octahedron");
            ++isolated;
        } else if (diameters >= 2) {
            Check(!mesh && status == Status::UNSAFE, "published intersecting diameters");
            ++crossings;
        } else if (mesh) {
            Check(status == Status::CAGE, "unrequested reconstruction");
            Audit(*mesh, components, graph.edges_.size() + components - 6, hash);
            ++accepted;
        } else {
            if (unexpected < 5) {
                std::printf("octahedron failed mask %u\n", mask);
            }
            ++unexpected;
        }
    }
    std::printf(
        "octahedron accepted %u isolated %u crossed %u unexpected %u\n",
        accepted,
        isolated,
        crossings,
        unexpected);
    Check(
        !unexpected && accepted == 12553 && isolated == 5319 && crossings == 14896,
        "octahedron enumeration");
}

/**
 * @brief Fuses crossed boxes and acute forks, then verifies the resulting single shell.
 * @param trials Number of reconstruction inputs.
 * @param hash Aggregate output checksum.
 */
void Collisions(unsigned trials, uint64_t& hash) {
    size_t recovered = 0, rejected = 0;
    for (unsigned i = 0; i < trials; ++i) {
        /*
         * Short sharp branches force overlapping sections even at different phases.
         */
        caseId         = 1100000 + i;
        const double r = 0.2 + 0.025 * std::sin(i * 0.41);
        Graph        graph;
        if (i % 2) {
            graph.Add({0, -1, 0}, r);
            graph.Add({0, 0, 0}, r);
            graph.Add({-0.06, 1, 0}, r);
            graph.Add({0.06, 1, 0.05 * std::sin(i)}, r);
            graph.Connect(0, 1);
            graph.Connect(1, 2);
            graph.Connect(1, 3);
        } else {
            graph.Add({-1, 0, 0}, r);
            graph.Add({1, 0, 0}, r);
            graph.Add({0, -1, 0}, r);
            graph.Add({0, 1, 0}, r);
            graph.Connect(0, 1);
            graph.Connect(2, 3);
        }
        Status status;
        auto   result = Skin::Build(graph, {}, &status);
        if (result) {
            Check(status == Status::REBUILT, "unexpected direct overlap");
            Audit(*result, 1, 0, hash);
            ++recovered;
        } else {
            Check(status == Status::UNSAFE, "unexpected reconstruction failure");
            ++rejected;
        }
    }
    std::printf("collision cases %u recovered %zu rejected %zu\n", trials, recovered, rejected);
    Check(rejected == 0, "unrecovered test collision");
}

/**
 * @brief Injects single controlled faults including float collapse and exhausted budgets.
 * @param trials Number of malformed or over-budget inputs.
 */
void Reject(unsigned trials) {
    /*
     * Reuse graph storage and change one condition at a time.
     */
    Graph graph;
    graph.Add({0, 0, 0}, 0.1);
    graph.Add({0, 0, 1}, 0.1);
    graph.Connect(0, 1);
    for (unsigned i = 0; i < trials; ++i) {
        caseId = 2000000 + i;
        graph.nodes_.resize(2);
        graph.edges_.resize(1);
        graph.nodes_[0] = {
            {0, 0, 0},
            {0.1, 0.1}
        };
        graph.nodes_[1] = {
            {0, 0, 1 + i * 0.00001},
            {0.2, 0.2}
        };
        graph.edges_[0] = {0, 1};
        auto&         a = graph.nodes_[0];
        Skin::Options options;
        auto          expected = Status::INVALID_GRAPH;
        switch (i % 12) {
        case 0: graph.Connect(1, 0); break;
        case 1: graph.edges_[0].y = UINT32_MAX - i; break;
        case 2: graph.edges_[0].x = 1; break;
        case 3: a.radius_.y = 0; break;
        case 4: a.radius_.x = -1; break;
        case 5: a.radius_.y = std::numeric_limits<double>::quiet_NaN(); break;
        case 6: a.position_.x = std::numeric_limits<double>::infinity(); break;
        case 7: a.position_ = graph.nodes_[1].position_; break;
        case 8: graph.Add({1, 0, 0}, 1); break;
        case 9:
            a.position_.z = 1e12;
            graph.nodes_[1].position_.z += 1e12;
            break;
        case 10:
            options.max_bands_ = 0;
            expected           = Status::LIMIT;
            break;
        default: options.max_faces_ = 5; expected = Status::LIMIT;
        }
        Status status;
        Check(
            !Skin::Build(graph, options, &status) && status == expected,
            "accepted bad input or wrong error");
    }
    std::printf("expected rejections %u\n", trials);
}

/**
 * @brief Builds the same input from multiple callers and checks independent arena lifetimes.
 * @param trials Repetitions per worker.
 */
void Concurrent(unsigned trials) {
    /*
     * Retain a mesh across all other builds. Every worker must reproduce its exact buffers.
     */
    const auto graph = Grid(4, 0.25);
    const auto saved = Skin::Build(graph);
    Check(bool(saved), "reference mesh");
    uint64_t expected = 0;
    Audit(*saved, 1, 9, expected);
    std::array<std::jthread, 8> workers;
    for (unsigned id = 0; id < workers.size(); ++id) {
        workers[id] = std::jthread([&, id] {
            for (unsigned i = 0; i < trials; ++i) {
                caseId      = 3000000 + id * trials + i;
                auto result = Skin::Build(graph);
                Check(bool(result), "concurrent build");
                uint64_t hash = 0;
                Audit(*result, 1, 9, hash);
                Check(hash == expected, "nondeterministic build");
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    uint64_t after = 0;
    Audit(*saved, 1, 9, after);
    Check(after == expected, "retained mesh changed");
    std::printf("concurrent builds %zu\n", trials * workers.size());
}

/**
 * @brief Checks the exact face budget on a large grid and one face below it.
 * @param side Number of junctions along a row.
 * @param hash Aggregate output checksum.
 */
void Large(unsigned side, uint64_t& hash) {
    /*
     * Build once to measure the count, then exercise the precise allocation limit.
     */
    caseId             = 4000000;
    const auto graph   = Grid(side, 0.25);
    const auto start   = std::chrono::steady_clock::now();
    auto       mesh    = Skin::Build(graph, {.max_faces_ = 1500000, .max_samples_ = 0});
    const auto elapsed = std::chrono::steady_clock::now() - start;
    Check(bool(mesh), "large lattice");
    const auto   faces  = uint32_t(mesh->FacesVerticesCount().Count());
    const size_t cycles = (side - 1) * (side - 1);
    Audit(*mesh, 1, cycles, hash);
    mesh.reset();
    Status status;
    auto   exact = Skin::Build(graph, {.max_faces_ = faces, .max_samples_ = 0}, &status);
    Check(
        exact && status == Status::CAGE && exact->FacesVerticesCount().Count() == faces,
        "exact budget");
    Audit(*exact, 1, cycles, hash);
    exact.reset();
    Check(
        !Skin::Build(graph, {.max_faces_ = faces - 1, .max_samples_ = 0}, &status) &&
            status == Status::LIMIT,
        "budget exceeded");
    std::printf(
        "large grid %u faces %zu cycles %.3f ms\n",
        faces,
        cycles,
        std::chrono::duration<double, std::milli>(elapsed).count());
}

}

/**
 * @brief Runs the full corpus or a shorter instrumented replay.
 * @param argc Argument count including program name.
 * @param argv Optional --quick scales down repetition counts for instrumentation.
 * @return Zero only after every independent audit completes.
 */
int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const bool quick = argc == 2 && std::string_view(argv[1]) == "--quick";
    uint64_t   hash  = 0;
    Exercise(quick ? 100 : 10000, hash);
    Exhaustive(hash);
    Collisions(quick ? 40 : 2000, hash);
    Reject(quick ? 12000 : 1000000);
    Concurrent(quick ? 10 : 250);
    Large(quick ? 20 : 160, hash);
    std::printf("checksum %016llx\n", static_cast<unsigned long long>(hash));
    return 0;
}
