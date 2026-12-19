/**
 * @file boolean-stress.cc
 * @brief Checks five set operations per pair against topology and volume invariants.
 */

#include "boolean-shapes.h"
#include "check-surface.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <string>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Identifies the input point set independently of vertex numbering.
 * @param mesh Geometry as delivered by the public adapter.
 * @return Deterministic fingerprint of sorted float coordinate triples.
 */
uint64_t Signature(const Measure& mesh) {
    std::vector<std::array<float, 3>> sorted;
    for (auto p : mesh.points_) {
        sorted.push_back({float(p.x), float(p.y), float(p.z)});
    }
    std::sort(sorted.begin(), sorted.end());
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (auto p : sorted) {
        for (auto value : p) {
            hash ^= std::bit_cast<uint32_t>(value == 0 ? 0.f : value);
            hash *= 0x100000001b3ULL;
        }
    }

    return hash;
}

/**
 * @brief Rejects a repeated support edge, a disconnected fan or collapsed output.
 * @param mesh Collected boundary data.
 * @return Bit field describing the violated invariants.
 */
unsigned Defects(const Measure& mesh) {
    return (mesh.Unpaired() ? 1 : 0) | (mesh.BrokenFans() ? 2 : 0) | (mesh.repeated_ ? 4 : 0) |
           (mesh.degenerate_ ? 8 : 0) | (!std::isfinite(mesh.volume_) || mesh.volume_ < 0 ? 16 : 0);
}

/**
 * @brief Derives the common volume without calling either Boolean implementation.
 * @param family Generator configuration, from zero to nineteen.
 * @param first Source boundary of the first operand.
 * @param second Source boundary of the second operand.
 * @param common Measured intersection volume.
 * @return Absolute error for boxes and through prisms, zero for unsupported formulae.
 */
double AnalyticError(unsigned family, const Measure& first, const Measure& second, double common) {
    if (family >= 10 && family != 14 && family != 15) {
        return 0;
    }
    auto bounds = [](const Measure& input) {
        auto lo = input.points_.front(), hi = lo;
        for (const auto& p : input.points_) {
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }

        return std::pair{lo, hi};
    };
    const auto [a, b]    = bounds(first);
    const auto [c, d]    = bounds(second);
    const auto   overlap = glm::max(glm::dvec3(0), glm::min(b, d) - glm::max(a, c));
    const double exact =
        family < 10 ? overlap.x * overlap.y * overlap.z : second.volume_ * overlap.z / (d.z - c.z);
    return std::abs(common - exact);
}

/**
 * @brief Runs one pair without retaining output meshes between operations.
 * @param id Stable pair number for diagnosis and replay.
 * @return True when every operation, reconstruction and identity succeeds.
 */
bool CheckPair(unsigned id) {
    auto [a, b] = StressPair(id);
    Measure first, second;
    a->LoopAsMeshSoup(&first);
    b->LoopAsMeshSoup(&second);
    const auto            va = first.volume_, vb = second.volume_;
    std::array<double, 5> volumes{};
    unsigned              failed = 0, defects = Defects(first) | Defects(second), empty = 0;
    size_t                faces = 0;
    for (auto op :
         {Boolean::UNION,
          Boolean::INTERSECTION,
          Boolean::A_NOT_B,
          Boolean::B_NOT_A,
          Boolean::XOR}) {
        const auto              k = static_cast<unsigned>(op);
        std::vector<CsgPolygon> parts;
        Measure                 result;
        unsigned                status = 0;
        try {
            if (!Solve(a, b, op, parts)) {
                status = 32;
            } else {
                result.Accumulate(parts);
                status = Defects(result);
                empty += result.faces_ == 0;
                if (!CheckParts(parts)) {
                    status |= 64;
                }
            }
        } catch (const std::exception&) {
            status |= 128;
        }
        faces += result.faces_;
        volumes[k] = result.volume_;
        if (status) {
            failed |= 1u << k;
            defects |= status;
        }
    }
    const auto [united, common, minus, reverse, xorVolume] = volumes;
    const double error                                     = std::max(
        {std::abs(va + vb - common - united),
                                             std::abs(va - common - minus),
                                             std::abs(vb - common - reverse),
                                             std::abs(xorVolume - minus - reverse),
                                             common - std::min(va, vb)});
    const double analytic = AnalyticError(id % 20, first, second, common);
    if (!std::isfinite(error) || error > 1e-5 || analytic > 1e-5) {
        defects |= 256;
    }
    std::printf(
        "%u,%016llx,%016llx,%.15g,%.15g",
        id,
        static_cast<unsigned long long>(Signature(first)),
        static_cast<unsigned long long>(Signature(second)),
        va,
        vb);
    for (auto volume : volumes) {
        std::printf(",%.15g", volume);
    }
    std::printf(",%u,%u,%u,%zu,%.12g,%.12g\n", failed, defects, empty, faces, error, analytic);
    return defects == 0;
}
}

/**
 * @brief Streams a contiguous range of pairs to CSV for comparison with reference volumes.
 * @param argc Number of process arguments.
 * @param argv Optional first pair and number of pairs.
 * @return Nonzero if any pair fails a consistency check.
 */
int main(int argc, char** argv) {
    const auto start = argc > 1 ? std::stoul(argv[1]) : 0;
    const auto count = argc > 2 ? std::stoul(argv[2]) : 50000;
    if (start >= 50000 || count == 0 || count > 50000 - start) {
        return 2;
    }
    unsigned failures = 0;
    std::puts(
        "id,first,second,a,b,union,intersection,minus,reverse,xor,failed,defects,empty,faces,error,"
        "analytic");
    for (size_t i = start; i < start + count; ++i) {
        failures += !CheckPair(i);
    }

    return failures != 0;
}
