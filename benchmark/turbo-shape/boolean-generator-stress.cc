/**
 * @file boolean-generator-stress.cc
 * @brief Audits editable Boolean outputs against analytic inputs and proven contact-only
 * rejections.
 */

#include "boolean-shapes.h"
#include "doctor-fixtures.h"
#include "surface-topology.h"

#include <convert/csg-polygon.h>
#include <surface/doctor/doctor.h>
#include <surface/boolean/boolean-generator.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks whether two distinct vertex fans meet at the same position in the raw solid.
 * @param first Closed input before conversion.
 * @param second Other closed input.
 * @param op Rejected operation.
 * @return True only with a geometric witness in the independently converted boundary.
 */
bool HasContact(const Solid& first, const Solid& second, Boolean op) {
    std::vector<CsgPolygon> parts;
    if (!Solve(first, second, op, parts) || parts.size() != 2) {
        return false;
    }
    for (const auto& part : parts) {
        const auto mesh = Convert::PolygonConversion::ToMesh(&part);
        if (!mesh) {
            return false;
        }
        const auto report = Doctor::Inspect(*mesh);
        if (!report.IsClean()) {
            std::fprintf(
                stderr,
                "Part issues: hits=%zu, invalid faces=%zu, reversed=%zu, closed=%d\n",
                report.intersections_.size(),
                report.degenerate_faces_.size(),
                report.reversed_faces_.size(),
                int(report.watertight_));
            return false;
        }
    }
    return true;
}

/**
 * @brief Adds a separate affine island to every original triangle.
 * @param mesh One sphere from the sliver regression.
 * @param owner Input position.
 */
void Mark(Mesh& mesh, unsigned owner) {
    auto labels = mesh.AddFaceProperty<unsigned>("f:material", 0);
    auto uv     = mesh.AddHalfedgeProperty<glm::vec2>("h:uv:cuts", glm::vec2(0));
    for (auto f : mesh.Faces()) {
        labels.Set(f, owner * 1000 + f.Index());
        for (auto h : mesh.Halfedges(f)) {
            const auto& p = mesh.ToVertexPosition(h);
            uv.Set(h, {float(p[0] + owner), float(p[1] + f.Index())});
        }
    }
}

/**
 * @brief Checks attribute and orientation transfer on the newly stabilized fragments.
 * @param mesh Output of the checked generator.
 * @param map Original ownership including additional faces.
 * @param op Ordered operation.
 */
void CheckLabels(const Mesh& mesh, const BooleanMap& map, Boolean op) {
    const auto labels = mesh.GetFaceProperty<unsigned>("f:material");
    const auto uv     = mesh.GetHalfedgeProperty<glm::vec2>("h:uv:cuts");
    RequireSurface(labels && uv && map.faces_.size() == mesh.FacesSize(), "Missing cut attributes");
    for (auto face : mesh.Faces()) {
        const auto& origin = map.faces_[face.Index()];
        const bool reverse = origin.operand_ == 1 ? op == Boolean::A_NOT_B : op == Boolean::B_NOT_A;
        RequireSurface(
            origin.operand_ < 2 && origin.reversed_ == reverse &&
                labels[face] == origin.operand_ * 1000 + origin.face_,
            "Incorrect fragment lineage");
        for (auto h : mesh.Halfedges(face)) {
            const auto&     p = mesh.ToVertexPosition(h);
            const glm::vec2 expected(p[0] + origin.operand_, p[1] + origin.face_);
            RequireSurface(glm::length(uv[h] - expected) < 2e-5f, "Incorrect cut UV");
        }
    }
}

/**
 * @brief Checks the complete set of operations for a known pair.
 * @param id Reproducible pair index.
 * @param exportVolumes Emit one record for comparison with the stored reference.
 * @param mark Verify independent labels and charts on difficult sphere cuts.
 */
void Check(unsigned id, bool exportVolumes, bool mark = false) {
    const auto [first, second] = StressPair(id);
    auto left                  = Convert::PolygonConversion::ToMesh(first.get());
    auto right                 = Convert::PolygonConversion::ToMesh(second.get());
    RequireSurface(
        left && right && Doctor::Inspect(*left).IsClean() && Doctor::Inspect(*right).IsClean(),
        "Invalid source");
    if (mark) {
        Mark(*left, 0);
        Mark(*right, 1);
    }
    const auto       before = left->MakeSnapshot();
    const auto       tool   = right->MakeSnapshot();
    BooleanGenerator generator;
    generator.Append(right);
    BooleanMap map;
    if (exportVolumes) {
        std::printf("%u", id);
    }
    for (auto op :
         {Boolean::UNION,
          Boolean::INTERSECTION,
          Boolean::A_NOT_B,
          Boolean::B_NOT_A,
          Boolean::XOR}) {
        RequireSurface(generator.SetOperation(0, op), "Cannot set operation");
        const auto result = generator.Preview(*left, &map);
        RequireSurface(
            left->SharesStateWith(*before) && right->SharesStateWith(*tool), "Input mutated");
        if (!result) {
            const bool contact =
                op == Boolean::XOR || (op == Boolean::UNION && (id % 20 == 3 || id % 20 == 4));
            RequireSurface(
                contact && HasContact(first, second, op),
                "Rejected without a coincident pair of distinct fans");
            if (exportVolumes) {
                std::printf(",contact");
            }
            continue;
        }
        if (result->FacesCount()) {
            CheckTopology(*result, 0);
            RequireSurface(Doctor::Inspect(*result).IsClean(), "Invalid output");
            if (mark && op != Boolean::XOR) {
                CheckLabels(*result, map, op);
            }
        } else {
            RequireSurface(
                !result->EdgesCount() && !result->VerticesCount() && map.faces_.empty() &&
                    map.seams_.empty(),
                "Nonempty residue");
        }
        const double volume = Solids::Volume(*result);
        RequireSurface(std::isfinite(volume) && volume >= 0, "Invalid volume");
        if (exportVolumes) {
            std::printf(",%.17g", volume);
        }
    }
    if (exportVolumes) {
        std::putchar('\n');
    }
}

}

/**
 * @brief Runs daily sliver regressions or every pair in the complete Boolean corpus.
 * @param argc Number of arguments.
 * @param argv Pass --full to emit volumes for the extended reference driver.
 * @return Zero only for clean solids, empty sets or verified contact-only rejections.
 */
int main(int argc, char** argv) {
    unsigned id = 0;
    try {
        for (unsigned seed : {12u, 32u, 52u, 19472u, 35932u, 36052u}) {
            id = seed;
            Check(id, false, true);
        }
        const bool full = argc > 1 && std::string_view(argv[1]) == "--full";
        for (id = 0; id < (full ? 50000u : 128u); ++id) {
            Check(id, full);
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Pair %u: %s\n", id, error.what());
        return 1;
    }
}
