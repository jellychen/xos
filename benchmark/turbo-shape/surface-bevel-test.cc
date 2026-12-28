/**
 * @file surface-bevel-test.cc
 * @brief Verifies bevel winding, closed fans, version isolation and original patch geometry.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/chamfer/e/isolate.h>
#include <surface/operator/chamfer/e/op.h>
#include <surface/operator/chamfer/e/mesh-geometry.h>
#include <surface/operator/chamfer/e/topology-snapshot.h>
#include <surface/operator/chamfer/round-shapes/include-all.h>
#include <surface/operator/chamfer/v/op.h>
#include <surface/operator/chamfer/v/non-manifold.h>
#include <surface/operator/chamfer/v/op-bevel-context.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/vertex/op.h>
#include <surface/operator/vertex/op-chamfer-context.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/** @brief Compare a four-way cut and a repeated interactive offset on a skew pyramid. */
void CheckPlanarBevel() {
    auto mesh = std::make_shared<Mesh>();
    const glm::vec3 tip{1, -1, 5};
    const std::array<glm::vec3, 4> base{{{-4, -3, 0}, {3, -3, 0}, {5, 4, 0}, {-2, 3, 0}}};
    for (auto p : base) {
        mesh->AddVertex(p.x, p.y, p.z);
    }
    const auto apex = mesh->AddVertex(tip.x, tip.y, tip.z);
    mesh->AddFace({Vertex(3), Vertex(2), Vertex(1), Vertex(0)});
    for (unsigned i = 0; i < 4; ++i) {
        mesh->AddFace({Vertex(i), Vertex((i + 1) % 4), apex});
    }
    // The top and bottom cuts consume different fractions of a sloping edge.
    // Measure the actual residual span independently of the solver.
    bool asymmetric = false;
    for (unsigned i = 0; i < base.size(); ++i) {
        auto copy = mesh->MakeSnapshot();
        Chamfer::V::OP shared(copy);
        shared.AddSelectedVertex(apex);
        shared.AddSelectedVertex(Vertex(i));
        RequireSurface(shared.BevelClamped(1000), "Missing shared vertex cap");
        const float length = glm::distance(base[i], tip);
        const auto axis = (base[i] - tip) / length;
        std::vector<float> hits;
        for (auto v : copy->Vertices()) {
            const auto delta = ToGLM(copy->GetPosition(v)) - tip;
            if (glm::length(glm::cross(delta, axis)) < 1e-5f) {
                hits.push_back(glm::dot(delta, axis));
            }
        }
        RequireSurface(hits.size() == 2, "Shared bevel left the edge");
        const float gap = std::abs(hits[0] - hits[1]);
        RequireSurface(gap > 0, "Adjacent bevel collapsed");
        if (shared.GetContext()->Offset() > length * .501f && gap < .001f * length) {
            asymmetric = true;
        }
    }
    RequireSurface(asymmetric, "Shared edge stopped at half length despite unequal travel");
    Chamfer::V::OP edit(mesh);
    edit.AddSelectedVertex(apex);
    for (float offset : {1.f, 2.f, .5f}) {
        if (!edit.Bevel(offset) || edit.InsertedFaces().size() != 1) {
            throw std::runtime_error("Missing vertex bevel");
        }
        std::vector<glm::vec3> points;
        float farthest = 0;
        for (auto v : mesh->Vertices(edit.InsertedFaces().front())) {
            auto p = mesh->GetPosition(v);
            auto d = points.emplace_back(p[0], p[1], p[2]) - tip;
            farthest = std::max(farthest, glm::length(d));
            bool onEdge = false;
            for (auto b : base) {
                onEdge |= glm::length(glm::normalize(d) - glm::normalize(b - tip)) < 1e-5f;
            }
            if (!onEdge) {
                throw std::runtime_error("Vertex bevel left source edge");
            }
        }
        if (points.size() != 4 || std::abs(farthest - offset) > 1e-5f) {
            throw std::runtime_error("Incorrect vertex bevel offset");
        }
        auto n = glm::normalize(glm::cross(points[1] - points[0], points[2] - points[0]));
        if (!(std::abs(glm::dot(n, points[3] - points[0])) < 1e-5f)) {
            throw std::runtime_error("Warped vertex bevel");
        }
    }
    if (edit.Bevel(100) || edit.GetContext()->Offset() != .5f) {
        throw std::runtime_error("Invalid bevel changed preview");
    }
}

/** @brief Test both ends of a selected edge, including repeated overshoot and reversal. */
void CheckClampedVertices() {
    for (unsigned count : {1u, 2u, 8u}) {
        auto mesh = Shapes::Hexahedron();
        LabelSurface(*mesh, 42);
        Chamfer::V::OP edit(mesh);
        for (unsigned i = 0; i < count; ++i) {
            edit.AddSelectedVertex(Vertex(i));
        }
        RequireSurface(edit.BevelClamped(1e6f), "Vertex overshoot dropped the mesh");
        const float stop = edit.GetContext()->Offset();
        const float expected = (count == 1 ? 2.f : 1.f) / std::sqrt(3.f);
        RequireSurface(stop < expected && stop > expected * .999f, "Wrong vertex stop");
        const auto saved = SurfaceState(*mesh);
        RequireSurface(edit.BevelClamped(1e9f) && SurfaceState(*mesh) == saved,
                       "Vertex stop drifted");
        RequireSurface(edit.BevelClamped(.1f) && edit.GetContext()->Offset() == .1f &&
                           edit.BevelClamped(100) && SurfaceState(*mesh) == saved,
                       "Drag could not return to the vertex stop");
    }
}

/** @brief A notch can hit the opposite rail before either adjacent edge disappears. */
void CheckNotchAndLoopLimits() {
    using namespace Chamfer::E;
    auto check = [](const Mesh& mesh, const std::vector<Edge>& edges) {
        for (unsigned n : {1u, 4u, 8u, 16u}) {
            BevelOptions options;
            options.segments_count_ = n;
            options.smooth_junctions_ = true;
            for (float width : {.035f, .32f, 1.5f, 100.f}) {
                options.width_ = width;
                const auto result = BevelEdges(&mesh, edges, &options);
                RequireSurface(result && result->VerticesCount() > mesh.VerticesCount() &&
                                   Doctor::Inspect(*result).IsClean(),
                               "Bevel crossed a nonincident rim or an interior profile");
            }
        }
    };
    Mesh notch;
    const std::array<glm::vec2, 7> outline{{
        {0, 0}, {5, 0}, {5, 4}, {4, 4}, {3, .4f}, {1, 3}, {0, 3}
    }};
    for (float z : {0.f, 2.f}) {
        for (const auto& p : outline) {
            notch.AddVertex(p.x, p.y, z);
        }
    }
    std::vector<Vertex> top, bottom;
    for (unsigned i = 0; i < 7; ++i) {
        top.emplace_back(7 + i);
        bottom.emplace_back(6 - i);
    }
    notch.AddFace(bottom);
    notch.AddFace(top);
    for (unsigned i = 0; i < 7; ++i) {
        const auto j = (i + 1) % 7;
        notch.AddQuad(Vertex(i), Vertex(j), Vertex(j + 7), Vertex(i + 7));
    }
    std::vector<Edge> selected;
    for (const auto [a, b] : std::array<std::pair<unsigned, unsigned>, 7>{{
             {3, 10}, {0, 1}, {7, 13}, {2, 3}, {2, 9}, {5, 12}, {0, 7}}}) {
        selected.push_back(notch.FindEdge(Vertex(a), Vertex(b)));
    }
    check(notch, selected);

    // Two closed loops meet on the outside of a curved tube.
    for (unsigned count : {12u, 24u}) {
        const auto torus = Shapes::Torus(8, count, 2.f, .5f);
        selected.clear();
        for (unsigned i = 0; i < count; ++i) {
            selected.push_back(torus->FindEdge(Vertex(i), Vertex((i + 1) % count)));
        }
        for (unsigned i = 0; i < 8; ++i) {
            selected.push_back(torus->FindEdge(Vertex(i * count), Vertex((i + 1) % 8 * count)));
        }
        check(*torus, selected);
    }
}

/** @brief Guard against visible diagonal folds on flat-shaded junctions. */
void CheckSmoothJunctions() {
    auto mesh = Shapes::Hexahedron();
    std::vector<Edge> edges;
    for (auto e : mesh->Edges()) {
        edges.push_back(e);
    }
    for (size_t n = 2; n <= 16; ++n) {
        Chamfer::E::BevelOptions options;
        options.width_ = .2f;
        options.segments_count_ = n;
        const auto original = Chamfer::E::BevelEdges(mesh.get(), edges, &options);
        options.smooth_junctions_ = true;
        const auto blended = Chamfer::E::BevelEdges(mesh.get(), edges, &options);
        RequireSurface(original && blended && Doctor::Inspect(*blended).IsClean() &&
                           original->VerticesCount() == blended->VerticesCount() &&
                           original->FacesCount() == blended->FacesCount(),
                       "Blended junction changed topology");
        const float inner = 1.f / std::sqrt(3.f) - options.width_;
        for (auto v : original->Vertices()) {
            const auto p = glm::abs(ToGLM(original->GetPosition(v)));
            if (std::min({p.x, p.y, p.z}) < inner + 1e-6f) {
                RequireSurface(original->GetPosition(v) == blended->GetPosition(v),
                               "Junction displaced a quadratic rail");
            }
        }
        for (auto f : blended->Faces()) {
            if (blended->Valence(f) != 4) {
                continue;
            }
            std::array<glm::vec3, 4> p;
            size_t i = 0;
            for (auto v : blended->Vertices(f)) {
                p[i++] = ToGLM(blended->GetPosition(v));
            }
            for (size_t j : {0u, 1u}) {
                const auto diag = p[j + 2] - p[j];
                const auto a = glm::normalize(glm::cross(p[j + 1] - p[j], diag));
                const auto b = glm::normalize(glm::cross(diag, p[(j + 3) % 4] - p[j]));
                RequireSurface(glm::dot(a, b) > std::cos(.36f / n),
                               "Visible fold inside a bevel quad");
            }
        }
    }
}

/**
 * @brief Computes oriented volume and checks every face against a point inside the solid.
 * @param mesh Convex, outward-wound solid containing its vertex centroid.
 * @return Signed volume in cubic model units.
 */
double MeasureSolid(const Mesh& mesh) {
    CheckTopology(mesh, 0, 2);
    RequireSurface(Doctor::Inspect(mesh).IsClean(), "Bevel geometry or shell orientation failed");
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
 * @brief Exercises all nonempty subsets of each four- and five-edge fan.
 * @param exhaustive Include all vertices and wider profiles.
 * @return Number of verified patches beyond the original cube catalog.
 */
size_t CheckJunctions(bool exhaustive) {
    size_t count = 0;
    for (auto root : {Shapes::Octahedron(), Shapes::Icosahedron()}) {
        LabelSurface(*root, 139);
        const auto saved  = SurfaceState(*root);
        const auto volume = MeasureSolid(*root);
        for (auto v : root->Vertices()) {
            std::vector<Edge> incident;
            for (auto edge : root->Edges(v)) {
                incident.push_back(edge);
            }
            RequireSurface(incident.size() == 4 || incident.size() == 5, "Wrong fan valence");
            for (unsigned mask = 1; mask < (1u << incident.size()); ++mask) {
                std::vector<Edge> selected;
                for (size_t i = 0; i < incident.size(); ++i) {
                    if (mask & (1u << i)) {
                        selected.push_back(incident[i]);
                    }
                }
                for (unsigned segments : {1u, 2u, 4u}) {
                    Chamfer::E::BevelOptions options;
                    options.width_          = exhaustive ? .15f : .032f;
                    options.segments_count_ = segments;
                    auto patch = Chamfer::E::BevelEdges(root.get(), selected, &options);
                    VerifyPatch(root, saved, patch, volume);
                    ++count;
                }
            }
            if (!exhaustive) {
                break;
            }
        }
    }
    return count;
}

/**
 * @brief Measures one stopped profile family without treating an auxiliary diagonal as a rail.
 * @param source Original split box identifying the two selectable edge halves.
 * @param mesh Box with an optional coplanar diagonal on either side.
 * @param handle Shared midpoint of the selectable halves.
 * @param tip Opposite endpoint of the optional diagonal.
 * @param exhaustive Include profiles up to 128 segments.
 * @return Number of solid, volume-correct and reversible edits.
 */
size_t CheckProfilePair(
    const Mesh&                  source,
    const std::shared_ptr<Mesh>& mesh,
    Vertex                       handle,
    Vertex                       tip,
    bool                         exhaustive) {
    size_t       count    = 0;
    const auto   saved    = SurfaceState(*mesh);
    const auto   midpoint = mesh->GetPosition(handle);
    const double volume   = Solids::Volume(*mesh);
    for (auto edge : source.Edges(handle)) {
        const auto length = glm::distance(
            ToGLM(mesh->GetPosition(mesh->GetVertex(edge, 0))),
            ToGLM(mesh->GetPosition(mesh->GetVertex(edge, 1))));
        for (float width : {.032f, .15f, .9f}) {
            for (unsigned segments : {1u, 2u, 3u, 4u, 8u, 16u, 32u, 64u, 128u}) {
                if (!exhaustive && segments > 8) {
                    break;
                }
                Chamfer::E::BevelOptions options;
                options.width_          = width;
                options.segments_count_ = segments;
                auto result             = Chamfer::E::BevelEdges(mesh.get(), {&edge, 1}, &options);
                RequireSurface(
                    result && Doctor::Inspect(*result).IsClean(),
                    "Stopped profile was lost or intersected");
                CheckTopology(*result, 0, 2);

                /*
                 * The sampled quadratic has legs w(1-t)^2 and wt^2.
                 * Its shoelace area is w^2 (1/6 + 1/(3 n^2)).
                 */
                const double area =
                    double(width) * width * (1. / 6 + 1. / (3 * segments * segments));
                RequireSurface(
                    result->FacesCount() == mesh->FacesCount() + 1 + segments &&
                        std::abs(Solids::Volume(*result) - volume + length * area) < 2.e-6,
                    "Stopped profile removed the wrong amount of material");
                unsigned retained = 0;
                for (auto v : result->Vertices()) {
                    retained += result->GetPosition(v) == midpoint;
                }
                if (tip.IsValid()) {
                    const auto neighbor = mesh->GetVertex(edge, 0) == handle
                                              ? mesh->GetVertex(edge, 1)
                                              : mesh->GetVertex(edge, 0);
                    const bool preserve = glm::dot(
                                              ToGLM(mesh->GetPosition(neighbor) - midpoint),
                                              ToGLM(mesh->GetPosition(tip) - midpoint)) < 0.f;
                    bool originalDiagonal = false;
                    for (auto v : result->Vertices()) {
                        if (result->GetPosition(v) == midpoint) {
                            originalDiagonal = result->FindEdge(v, tip).IsValid();
                        }
                    }
                    RequireSurface(
                        originalDiagonal == preserve, "Wrong end of the coplanar diagonal moved");
                }
                const auto changed = SurfaceState(*result);
                auto       version = result->MakeSnapshot();
                *result            = *mesh;
                RequireSurface(
                    retained == 1 && changed != saved && SurfaceState(*result) == saved,
                    "Unselected continuation or undo changed");
                *result = *version;
                RequireSurface(
                    SurfaceState(*result) == changed && SurfaceState(*mesh) == saved,
                    "Stopped profile corrupted its parent or redo state");
                ++count;
            }
        }
    }
    return count;
}

/**
 * @brief Repeats the same cuts with every diagonal between the midpoint and either opposite wall.
 * @param exhaustive Include all twelve edges and high-resolution fillets.
 * @return Number of checked half-edge profiles with and without a diagonal.
 */
size_t CheckStoppedProfiles(bool exhaustive) {
    size_t count = 0;
    for (unsigned i = 0; i < (exhaustive ? 12u : 1u); ++i) {
        auto       mesh   = Shapes::Hexahedron();
        const auto handle = EdgeOps::OP(mesh).CenterSplit(Edge(i));
        RequireSurface(handle.IsValid(), "Could not create a straight continuation");
        LabelSurface(*mesh, 91 + i);
        count += CheckProfilePair(*mesh, mesh, handle, Vertex{}, exhaustive);

        /*
         * Subdividing an adjacent planar face must not change the amount of
         * material removed. Test both directions, including a diagonal
         * whose original endpoint falls inside the material being cut.
         */
        for (auto face : mesh->Faces(handle)) {
            for (auto tip : mesh->Vertices(face)) {
                if (tip == handle || mesh->FindEdge(handle, tip).IsValid()) {
                    continue;
                }
                auto branch = mesh->MakeSnapshot();
                RequireSurface(
                    VertexOps::OP(branch).Connect(handle, tip).IsValid() &&
                        Doctor::Inspect(*branch).IsClean(),
                    "Invalid profile partition");
                count += CheckProfilePair(*mesh, branch, handle, tip, exhaustive);
            }
        }
    }
    return count;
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
                if (segments > 1) {
                    options.smooth_junctions_ = true;
                    VerifyPatch(root, saved, Chamfer::E::BevelEdges(root.get(), edges, &options), volume);
                }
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
        RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Initial bevel is not a clean solid");
        RequireSurface(
            edit.GetContext()->SetOffset(0.0625f) && edit.GetContext()->Offset() == .0625f,
            "Interactive bevel update rejected");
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
        RequireSurface(context->PercentOffset() == .15f, "Chamfer parameter mismatch");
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
        auto&                shape = shapes[i];
        constexpr std::array tags{"box", "pyramid", "dodecahedron", "icosahedron", "cylinder"};
        RequireSurface(
            std::string(shape->GetTag()) == tags[std::min(i, tags.size() - 1)],
            "Rounded shape identity changed");
        auto root = shape->GetMesh();
        LabelSurface(*root, 78 + i);
        const auto saved  = SurfaceState(*root);
        const auto volume = MeasureSolid(*root);
        RequireSurface(
            !Chamfer::V::NonManifold::Exec(root) && !shape->Bevel(0) &&
                !shape->FilletRoundCorner(2) && SurfaceState(*root) == saved,
            "Unexpected edit of an unselected solid");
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
 * @brief Audits the corner winding and the inward normal of both faces incident on a cube edge.
 */
void CheckPatchInputs() {
    namespace EdgeBevel   = Chamfer::E;
    const auto       mesh = Shapes::Hexahedron();
    const std::array edges{Edge(0), Edge(0), Edge()};
    const auto       loops = EdgeBevel::CaptureAffectedFaceLoops(mesh.get(), edges);
    RequireSurface(loops.size() == 2 && loops[0].face_ != loops[1].face_, "Wrong affected faces");
    const auto a   = mesh->GetVertex(Edge(0), 0);
    const auto b   = mesh->GetVertex(Edge(0), 1);
    const auto mid = (ToGLM(mesh->GetPosition(a)) + ToGLM(mesh->GetPosition(b))) * .5f;
    for (const auto& loop : loops) {
        size_t index = 0;
        RequireSurface(loop.vertices_.size() == 4, "Affected face lost a corner");
        for (auto v : mesh->Vertices(loop.face_)) {
            RequireSurface(loop.vertices_.at(index++) == v, "Captured winding changed");
        }
        const auto normal    = EdgeBevel::FaceNormal(mesh.get(), &loop.face_);
        const auto center    = EdgeBevel::FaceCentroid(mesh.get(), &loop.face_);
        const auto direction = EdgeBevel::FaceInwardDirection(mesh.get(), &loop.face_, &a, &b);
        RequireSurface(
            glm::dot(normal, center) > .5f && glm::dot(direction, center - mid) > .5f &&
                std::abs(glm::dot(direction, normal)) < 1e-6f &&
                direction == EdgeBevel::FaceInwardDirection(mesh.get(), &loop.face_, &b, &a),
            "Bevel frame does not point into its face");
    }
    const Vertex missing;
    RequireSurface(
        EdgeBevel::CaptureFaceLoop(mesh.get(), nullptr).vertices_.empty() &&
            EdgeBevel::CaptureAffectedFaceLoops(mesh.get(), {}).empty() &&
            EdgeBevel::FaceNormal(mesh.get(), nullptr) == glm::vec3(0) &&
            EdgeBevel::FaceCentroid(nullptr, nullptr) == glm::vec3(0) &&
            EdgeBevel::FaceInwardDirection(mesh.get(), &loops[0].face_, &a, &missing) ==
                glm::vec3(0),
        "Invalid patch accepted");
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
    RequireSurface(
        accepted == preview.GetBevelAndFilletRoundCorner() && accepted != preview.GetBevel() &&
            Doctor::Inspect(*preview.GetBevel()).IsClean(),
        "Flat preview lost after rounding");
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
    const std::array mixed{Edge(0), Edge{}};
    RequireSurface(
        !Chamfer::E::BevelEdges(root.get(), mixed, &options) && SurfaceState(*root) == saved,
        "Partial stale selection committed");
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
    CheckPatchInputs();
    try {
        const bool exhaustive = argc > 1 && std::string_view(argv[1]) == "full";
        CheckPlanarBevel();
        CheckClampedVertices();
        CheckSmoothJunctions();
        CheckNotchAndLoopLimits();
        CheckRejectedPreviews();
        const auto junctions = CheckJunctions(exhaustive);
        const auto stopped   = CheckStoppedProfiles(exhaustive);
        std::fprintf(
            stderr, "Verified %zu junctions and %zu stopped profiles\n", junctions, stopped);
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
