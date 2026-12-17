/**
 * @file surface-bevel-test.cc
 * @brief Verifies bevel winding, closed fans, version isolation and original patch geometry.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/embedded/shapes.h>
#include <surface/operator/chamfer/e/isolate.h>
#include <surface/operator/chamfer/e/op.h>
#include <surface/operator/chamfer/round-shapes/include-all.h>
#include <surface/operator/chamfer/v/op.h>
#include <surface/operator/chamfer/v/op-bevel-context.h>
#include <surface/operator/vertex/op.h>
#include <surface/operator/vertex/op-chamfer-context.h>

#include <array>
#include <cstdio>
#include <limits>
#include <string>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Computes oriented volume and checks every face against a point inside the solid.
 * @param mesh Convex, outward-wound solid containing its vertex centroid.
 * @return Signed volume in cubic model units.
 */
double MeasureSolid(const Mesh& mesh) {
    CheckTopology(mesh, 0, 2);
    glm::dvec3 interior(0);
    for (const auto vertex : mesh.Vertices()) {
        const auto& p = mesh.GetPosition(vertex);
        interior += glm::dvec3(p[0], p[1], p[2]);
    }
    interior /= mesh.VerticesCount();
    double volume = 0;
    for (const auto face : mesh.Faces()) {
        glm::dvec3 normal(0), center(0);
        for (const auto side : mesh.Halfedges(face)) {
            const auto&      a = mesh.GetPosition(mesh.FromVertex(side));
            const auto&      b = mesh.GetPosition(mesh.ToVertex(side));
            const glm::dvec3 u(a[0], a[1], a[2]), v(b[0], b[1], b[2]);
            RequireSurface(glm::dot(u - v, u - v) > 0, "Zero length bevel edge");
            normal += glm::cross(u, v);
            center += u;
        }
        const double signedArea = glm::dot(normal, center / double(mesh.Valence(face)) - interior);
        RequireSurface(signedArea > 0 && std::isfinite(signedArea), "Inward bevel patch");
        volume += signedArea / 6.;
    }
    return volume;
}

/**
 * @brief Validates the changed patch and restores both versions through the public mesh API.
 * @param source Parent version holding the selection.
 * @param saved Original property and topology words.
 * @param result Mesh returned by the operation.
 * @param volume Volume before the cut.
 * @return Ordered state fingerprint of the committed patch.
 */
uint64_t VerifyPatch(
    const std::shared_ptr<Mesh>& source,
    const std::vector<uint32_t>& saved,
    const std::shared_ptr<Mesh>& result,
    double                       volume) {
    RequireSurface(result && result != source, "Missing bevel result");
    const double updated = MeasureSolid(*result);
    RequireSurface(
        updated > 0 && updated <= volume * (1 + 1e-6), "Bevel increased the solid volume");
    const auto changed = SurfaceState(*result);
    RequireSurface(changed != saved && SurfaceState(*source) == saved, "Bevel changed the source");
    auto history = result->MakeSnapshot();
    *result      = *source;
    RequireSurface(SurfaceState(*result) == saved, "Undo left a bevel patch behind");
    *result = *history;
    RequireSurface(
        SurfaceState(*result) == changed && SurfaceState(*source) == saved, "Bevel redo failed");
    return SurfaceDigest(changed);
}

/**
 * @brief Samples every nonempty cube-edge subset in the exhaustive configuration.
 * @param exhaustive Whether to enumerate all 4095 selections instead of a quick subset.
 * @return Count of accepted and verified patches.
 */
size_t CheckCube(bool exhaustive) {
    auto root = Shapes::Hexahedron();
    LabelSurface(*root, 33);
    const auto   saved  = SurfaceState(*root);
    const double volume = MeasureSolid(*root);
    size_t       count  = 0;
    for (unsigned segments : {1u, 2u, 3u, 4u}) {
        for (unsigned mask = 1; mask < 4096; ++mask) {
            if (!exhaustive && mask > 16 && mask != 255 && mask != 1365 && mask != 4095) {
                continue;
            }
            std::vector<Edge> edges;
            for (unsigned bit = 0; bit < 12; ++bit) {
                if (mask & (1u << bit)) {
                    edges.emplace_back(bit);
                }
            }
            Chamfer::E::BevelOptions options;
            options.width_          = 0.0625f;
            options.segments_count_ = segments;
            try {
                const auto patch  = Chamfer::E::BevelEdges(root.get(), edges, &options);
                const auto digest = VerifyPatch(root, saved, patch, volume);
                if (exhaustive) {
                    std::printf(
                        "cube,%u,%u,%016llx\n",
                        mask,
                        segments,
                        static_cast<unsigned long long>(digest));
                }
                ++count;
            } catch (const std::exception& error) {
                std::fprintf(
                    stderr,
                    "Cube selection %u with %u segments failed: %s\n",
                    mask,
                    segments,
                    error.what());
                throw;
            }
        }
    }
    return count;
}

/**
 * @brief Tests interactive vertex beveling, context updates and percentage chamfers.
 * @param exhaustive Whether to test every nonempty selection on a cube.
 * @return Count of verified vertex edits.
 */
size_t CheckVertices(bool exhaustive) {
    auto root = Shapes::Hexahedron();
    LabelSurface(*root, 42);
    const auto saved  = SurfaceState(*root);
    const auto volume = MeasureSolid(*root);
    size_t     count  = 0;
    for (unsigned mask = 1; mask < 256; ++mask) {
        if (!exhaustive && mask > 8 && mask != 255) {
            continue;
        }
        auto           mesh = root->MakeSnapshot();
        Chamfer::V::OP edit(mesh);
        for (unsigned i = 0; i < 8; ++i) {
            if (mask & (1u << i)) {
                edit.AddSelectedVertex(Vertex(i));
                edit.AddSelectedVertex(Vertex(i));
            }
        }
        RequireSurface(edit.Bevel(0.03125f), "Vertex bevel rejected");
        CheckTopology(*mesh, 0, 2);
        RequireSurface(edit.GetContext()->SetOffset(0.0625f), "Interactive bevel update rejected");
        const auto digest = VerifyPatch(root, saved, mesh, volume);
        if (exhaustive) {
            std::printf("vertex,%u,1,%016llx\n", mask, static_cast<unsigned long long>(digest));
        }
        ++count;
    }

    for (unsigned i = 0; i < 8; ++i) {
        auto mesh    = root->MakeSnapshot();
        auto context = std::make_shared<VertexOps::OPChamferContext>(mesh);
        RequireSurface(
            VertexOps::OP(mesh).Chamfer(Vertex(i), context, 0.1f), "Vertex chamfer rejected");
        context->SetPercentOffset(0.15f);
        const auto digest = VerifyPatch(root, saved, mesh, volume);
        if (exhaustive) {
            std::printf("percent,%u,1,%016llx\n", i, static_cast<unsigned long long>(digest));
        }
        ++count;
    }
    return count;
}

/**
 * @brief Exercises repeated preview updates and the five rounded solid constructors.
 * @param exhaustive Includes dense rings and large odd and even segment counts.
 * @return Number of valid previews checked.
 */
size_t CheckRoundedShapes(bool exhaustive) {
    using namespace Chamfer::RoundShapes;
    std::vector<std::shared_ptr<Shape>> shapes{
        std::make_shared<Box>(),
        std::make_shared<Pyramid>(),
        std::make_shared<Dodecahedron>(),
        std::make_shared<Icosahedron>(),
        std::make_shared<Cylinder>(12, 1, 2)};
    if (exhaustive) {
        for (unsigned sides : {3u, 5u, 32u, 64u, 128u, 256u}) {
            shapes.push_back(std::make_shared<Cylinder>(sides, 1, 2));
        }
    }

    size_t count = 0;
    for (size_t i = 0; i < shapes.size(); ++i) {
        auto&      shape = shapes[i];
        const auto root  = shape->GetMesh();
        LabelSurface(*root, 78 + i);
        const auto saved  = SurfaceState(*root);
        const auto volume = MeasureSolid(*root);
        RequireSurface(!shape->FilletRoundCorner(2), "Fillet without a bevel succeeded");
        for (const auto width : {0.025f, 0.075f}) {
            RequireSurface(shape->Bevel(width), "Rounded solid bevel failed");
            const auto bevel = shape->GetMesh();
            const auto flat  = SurfaceState(*bevel);
            for (unsigned segments : {1u, 2u, 3u, 4u, 5u, 8u, 13u, 16u}) {
                if (!exhaustive && segments > 4) {
                    continue;
                }
                try {
                    if (segments > 1) {
                        RequireSurface(shape->FilletRoundCorner(segments), "Fillet rejected");
                    }
                    const auto result = shape->GetMesh();
                    const auto digest = VerifyPatch(root, saved, result, volume);
                    RequireSurface(
                        SurfaceState(*bevel) == flat, "Fillet modified the retained bevel");
                    if (exhaustive) {
                        std::printf(
                            "round-%u,%zu,%u,%016llx\n",
                            width < 0.05f ? 1 : 2,
                            i,
                            segments,
                            static_cast<unsigned long long>(digest));
                    }
                    ++count;
                } catch (const std::exception& error) {
                    std::fprintf(
                        stderr,
                        "Rounded shape %zu width %.3f segments %u failed: %s\n",
                        i,
                        double(width),
                        segments,
                        error.what());
                    throw;
                }
            }
        }
    }
    return count;
}

/**
 * @brief Ensures rejected bevel previews never destroy an earlier successful edit.
 */
void CheckRejectedPreviews() {
    auto root = Shapes::Hexahedron();
    LabelSurface(*root, 48);
    const auto          saved = SurfaceState(*root);
    Chamfer::E::Isolate preview(root);
    preview.AddSelectedEdge(Edge(0));
    preview.AddSelectedEdge(Edge(0));
    RequireSurface(
        preview.Bevel(0.05f) && preview.FilletRoundCorner(4), "Could not create preview");
    const auto accepted = preview.GetMesh();
    const auto previous = SurfaceState(*accepted);
    RequireSurface(
        !preview.Bevel(std::numeric_limits<float>::quiet_NaN()) &&
            !preview.FilletRoundCorner(129) && preview.GetMesh() == accepted &&
            SurfaceState(*accepted) == previous,
        "Rejected preview replaced the last valid result");
    preview.Reset();
    RequireSurface(
        preview.GetMesh() == root && !preview.HasSelectedEdges(), "Preview reset failed");

    Chamfer::V::OP vertices(root);
    RequireSurface(!vertices.Bevel(0.05f), "Empty bevel succeeded");
    vertices.AddSelectedVertex(Vertex(0));
    vertices.AddSelectedVertex(Vertex(1));
    for (float amount : {0.f, -1.f, 0.75f, std::numeric_limits<float>::quiet_NaN()}) {
        RequireSurface(
            !vertices.Bevel(amount) && SurfaceState(*root) == saved, "Unsafe vertex cut accepted");
    }
    auto before = root->MakeSnapshot();
    RequireSurface(vertices.Bevel(0.05f), "Valid vertex cut failed");
    const auto state = SurfaceState(*root);
    RequireSurface(
        !vertices.GetContext()->SetOffset(1) && SurfaceState(*root) == state,
        "Overlap during a bevel preview");
    *root = *before;
    RequireSurface(
        !vertices.GetContext()->SetOffset(0.02f) && SurfaceState(*root) == saved,
        "Retired preview edited a restored version");
}

/**
 * @brief Covers world-space widths, invalid parameters and exact one-edge cut volume.
 * @param exhaustive Includes all segment counts up to the accepted maximum of 128.
 * @return Number of accepted edge profiles.
 */
size_t CheckProfiles(bool exhaustive) {
    auto root = Shapes::Hexahedron();
    LabelSurface(*root, 57);
    const auto               saved  = SurfaceState(*root);
    const auto               volume = MeasureSolid(*root);
    const Edge               edge(0);
    Chamfer::E::BevelOptions options;
    const auto build = [&]() { return Chamfer::E::BevelEdges(root.get(), {&edge, 1}, &options); };
    for (const auto width :
         {0.f,
          -1.f,
          std::numeric_limits<float>::infinity(),
          std::numeric_limits<float>::quiet_NaN()}) {
        options.width_ = width;
        RequireSurface(!build(), "Invalid bevel width accepted");
    }
    options.width_ = 0.0625f;
    for (const auto segments : {0u, 129u}) {
        options.segments_count_ = segments;
        RequireSurface(!build(), "Invalid segment count accepted");
    }
    options.segments_count_ = 1;
    options.object_world_   = glm::mat4(0);
    RequireSurface(!build(), "Singular transform accepted");
    options.object_world_       = glm::mat4(1);
    options.object_world_[1][3] = 0.5f;
    RequireSurface(!build(), "Projective transform accepted");
    RequireSurface(SurfaceState(*root) == saved, "Rejected bevel modified its source");

    /*
     * A straight bevel removes a triangular prism. The two setbacks are measured
     * in world units, so scaling the local Y and Z axes changes both leg lengths.
     */
    size_t count = 0;
    for (unsigned scale : {1u, 2u}) {
        options.object_world_       = glm::mat4(1);
        options.object_world_[1][1] = float(scale);
        options.object_world_[2][2] = float(scale);
        for (unsigned segments = 1; segments <= (exhaustive ? 128u : 8u); ++segments) {
            options.segments_count_ = segments;
            const auto result       = build();
            const auto digest       = VerifyPatch(root, saved, result, volume);
            RequireSurface(
                result->FacesCount() == 6 + segments, "Incorrect single-edge profile resolution");
            if (segments == 1) {
                const double setback  = double(options.width_) / scale;
                const double expected = volume - setback * setback * std::cbrt(volume) * 0.5;
                RequireSurface(
                    std::abs(expected - MeasureSolid(*result)) < 2e-6,
                    "Incorrect world-space setback");
            }
            if (exhaustive) {
                std::printf(
                    "profile,%u,%u,%016llx\n",
                    scale,
                    segments,
                    static_cast<unsigned long long>(digest));
            }
            ++count;
        }
    }
    return count;
}
}

/**
 * @brief Runs the bevel selection and interactive editing regressions.
 * @param argc Number of command-line arguments.
 * @param argv Optional exhaustive mode for the original implementation comparison.
 * @return Nonzero on the first bad patch or broken snapshot.
 */
int main(int argc, char** argv) {
    try {
        const bool exhaustive = argc > 1 && std::string_view(argv[1]) == "full";
        CheckRejectedPreviews();
        const auto rounded  = CheckRoundedShapes(exhaustive);
        const auto profiles = CheckProfiles(exhaustive);
        const auto edges    = CheckCube(exhaustive) + rounded + profiles;
        const auto vertices = CheckVertices(exhaustive);
        std::fprintf(stderr, "Verified %zu edge and %zu vertex bevels\n", edges, vertices);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Bevel regression failed: %s\n", error.what());
        return 1;
    }
}
