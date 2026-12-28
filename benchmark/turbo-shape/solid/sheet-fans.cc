/**
 * @file sheet-fans.cc
 * @brief Compares pinched vertex fans on every face subset of an octahedron.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmPoly.h>
#include <SmVertex.h>
#else
#include <solid/held/held-kernel.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using Triangle = std::array<unsigned, 3>;

/**
 * @brief Returns one outward face of the reference octahedron.
 * @param i Alternating upper and lower faces.
 * @return Ordered vertex slots.
 */
Triangle Face(unsigned i) {
    const auto a = i / 2, b = (a + 1) % 4;
    return i % 2 ? Triangle{b, a, 5} : Triangle{a, b, 4};
}

/**
 * @brief Validates the source before counting a reference result.
 * @param value Source invariant.
 */
void Check(bool value) {
    if (!value) {
        throw std::runtime_error("invalid octahedron");
    }
}

#ifdef TS_REFERENCE_SMLIB
using Point = SmPoint3d;
#else
using Point = glm::dvec3;
#endif

/**
 * @brief Builds the six geometric slots, with equatorial corners before the poles.
 * @return Fixed input coordinates for both kernels.
 */
std::array<Point, 6> Vertices() {
    return {
        Point{ 2,  0,  0},
        Point{ 0,  2,  0},
        Point{-2,  0,  0},
        Point{ 0, -2,  0},
        Point{ 0,  0,  2},
        Point{ 0,  0, -2}
    };
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Maps a reference vertex to the input slot by location, including duplicate vertices.
 * @param vertex Returned native vertex.
 * @return Corresponding octahedron slot.
 */
unsigned Slot(SmVertex* vertex) {
    const auto p     = vertex->GetPoint();
    const auto input = Vertices();
    for (unsigned i = 0; i < input.size(); ++i) {
        const auto q = input[i];
        if (std::max({std::abs(p.x - q.x), std::abs(p.y - q.y), std::abs(p.z - q.z)}) <= 1.e-12) {
            return i;
        }
    }
    throw std::runtime_error("unexpected vertex");
}

/**
 * @brief Identifies an original face by its three incident vertex slots.
 * @param face Native face with arbitrary numbering.
 * @return Alternating face index.
 */
unsigned Index(SmFace* face) {
    SmTArray<SmVertex*> vertices;
    face->GetVertices(vertices);
    Check(vertices.GetSize() == 3);
    Triangle locations{Slot(vertices[0]), Slot(vertices[1]), Slot(vertices[2])};
    for (unsigned i = 0; i < 8; ++i) {
        if (std::ranges::is_permutation(Face(i), locations)) {
            return i;
        }
    }
    throw std::runtime_error("unexpected face");
}

/**
 * @brief Runs CopyFaces or RemoveFaces on a freshly stitched triangle bag.
 * @param mask Retained faces.
 * @param remove Whether to delete the complement.
 */
void Replay(unsigned mask, bool remove) {
    SmContext     context;
    SmTriangleBag bag;
    const auto    points = Vertices();
    for (unsigned i = 0; i < 8; ++i) {
        const auto  t        = Face(i);
        SmTriangle* triangle = nullptr;
        Check(bag.AddTriangle(points[t[0]], points[t[1]], points[t[2]], triangle) == SM_SUCCESS);
    }
    SmBrep* raw = nullptr;
    Check(SmBrep::CreateFromTriangleBag(context, bag, raw) == SM_SUCCESS && raw);
    std::unique_ptr<SmBrep> source(raw), copy(new (context) SmBrep());
    SmTArray<SmFace*>       faces, chosen;
    source->GetFaces(faces);
    Check(faces.GetSize() == 8);
    for (auto* face : faces) {
        if (bool(mask & (1u << Index(face))) != remove) {
            chosen.Add(face);
        }
    }
    auto* result              = remove ? source.get() : copy.get();
    source->m_bEditingEnabled = TRUE;
    const auto status = remove ? source->RemoveFaces(chosen) : source->CopyFaces(chosen, result);
    source->m_bEditingEnabled = FALSE;
    if (status != SM_SUCCESS) {
        std::cout << " 0\n";
        return;
    }
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    result->GetVertices(vertices);
    result->GetEdges(edges);
    result->GetFaces(faces);
    std::array<unsigned, 6> degree{};
    unsigned                free = 0, retained = 0;
    for (auto* face : faces) {
        retained |= 1u << Index(face);
    }
    for (auto* edge : edges) {
        if (edge->IsLamina()) {
            ++free;
            ++degree[Slot(edge->GetStartVertex())];
            ++degree[Slot(edge->GetEndVertex())];
        }
    }
    std::cout << " 1 " << retained << ' ' << faces.GetSize() << ' ' << vertices.GetSize() << ' '
              << edges.GetSize() << ' ' << free;
    for (auto d : degree) {
        std::cout << ' ' << d;
    }
    std::cout << '\n';
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Runs a held face selection and counts free ends in the original geometry.
 * @param mask Retained faces.
 * @param remove Whether to delete the complement.
 */
void Replay(unsigned mask, bool remove) {
    std::vector<PlanarFace>  faces;
    std::vector<std::size_t> chosen;
    for (unsigned i = 0; i < 8; ++i) {
        const auto t = Face(i);
        faces.emplace_back().outer_.assign(t.begin(), t.end());
        if (bool(mask & (1u << i)) != remove) {
            chosen.push_back(i);
        }
    }
    const auto source = HeldKernel::Hold(Body::FromFaces(Vertices(), faces));
    Check(bool(source));
    const auto sheet = remove ? HeldKernel::RemoveFaces(*source, chosen)
                              : HeldKernel::CopyFacesByIndex(*source, chosen);
    if (!sheet) {
        std::cout << " 0\n";
        return;
    }
    const auto&             topo = sheet->Incidence();
    std::array<unsigned, 6> degree{};
    unsigned                free = 0, retained = 0;
    for (auto id : topo.Faces().Ids()) {
        retained |= 1u << id;
    }
    for (const auto& rim : sheet->Rims()) {
        for (const auto& use : rim) {
            ++free;
            const auto ends = *topo.EdgeVertices(use.first);
            for (auto v : ends) {
                ++degree[topo.Vertices().Ids()[v]];
            }
        }
    }
    std::cout << " 1 " << retained << ' ' << topo.Faces().Ids().size() << ' '
              << topo.Vertices().Ids().size() << ' ' << topo.Edges().Ids().size() << ' ' << free;
    for (auto d : degree) {
        std::cout << ' ' << d;
    }
    std::cout << '\n';
}
#endif
}

/**
 * @brief Exhausts all nonempty retained face sets and valid removal requests.
 * @return Zero after successful enumeration.
 */
int main() {
    for (unsigned op = 0; op < 2; ++op) {
        for (unsigned mask = 1; mask < 256 - op; ++mask) {
            std::cout << op << ' ' << mask;
            Replay(mask, op != 0);
        }
    }
}
