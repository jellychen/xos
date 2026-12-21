/**
 * @file solid-pick-compare.cc
 * @brief Replays saved picks with stable box vertex masks across independent kernels.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmPointClass.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>
#else
#include <solid/solid.h>
#endif

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace {

/**
 * @brief Identifies a box corner independently of kernel numbering.
 * @param point Corner position.
 * @return One bit for this corner.
 */
unsigned Corner(const auto& point) {
    return 1u << ((point.x > 0.) + 2 * (point.y > 0.) + 4 * (point.z > 0.));
}

/**
 * @brief Orders entities by their corner masks.
 * @param count Number of entities.
 * @param mask Computes the corner mask for an entity index.
 * @return Sorted mask and native index pairs.
 */
auto Order(unsigned count, const auto& mask) {
    std::vector<std::pair<unsigned, unsigned>> order;
    for (unsigned i = 0; i < count; ++i) {
        order.emplace_back(mask(i), i);
    }
    std::sort(order.begin(), order.end());
    return order;
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Extracts the incident vertices from an original B-rep entity.
 * @param item Native edge or face.
 * @return Mask of incident box corners.
 */
unsigned Mask(const auto* item) {
    SmTArray<SmVertex*> vertices;
    item->GetVertices(vertices);
    unsigned mask = 0;
    for (unsigned i = 0; i < vertices.GetSize(); ++i) {
        mask |= Corner(vertices[i]->GetPoint());
    }
    return mask;
}
#endif

/**
 * @brief Tests both cap sectors of a sloped wall, independently of seam placement.
 * @param height Positive height above the base.
 * @param degrees Sector tolerance in degrees.
 * @return Two bits for the lower and upper rims.
 */
unsigned RimSectors(double height, double degrees) {
    unsigned   seen = 0, result = 0;
    const auto add = [&](unsigned bit, bool smooth) {
        if ((seen & bit) && bool(result & bit) != smooth) {
            throw std::runtime_error("inconsistent rim sectors");
        }
        seen |= bit;
        if (smooth) {
            result |= bit;
        }
    };
#ifdef TS_REFERENCE_SMLIB
    SmContext               context;
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmPrimitiveCreation     create(body->GetInfiniteRegion());
    if (create.CreateCone(height, 2., 1., 0., 360., SmAxis2Placement()) != SM_SUCCESS) {
        throw std::runtime_error("reference cone");
    }
    SmTArray<SmEdge*> edges;
    body->GetEdges(edges);
    for (unsigned i = 0; i < edges.GetSize(); ++i) {
        SmVertex *a, *b;
        edges[i]->GetVertices(a, b);
        const bool top = a->GetPoint().z > .5 * height;
        if (top == (b->GetPoint().z > .5 * height)) {
            add(top ? 2 : 1, edges[i]->IsTangentEdge(degrees));
        }
    }
#else
    using namespace XOS::TS::Solid;
    const auto      body = Frustum(2., 1., height);
    const BodyQuery query(body);
    for (unsigned i = 0; i < body.Shell().edges_.size(); ++i) {
        const auto faces = body.EdgeFaces(i).value();
        const auto cap   = std::min(faces.x, faces.y);
        if (cap < 2) {
            add(1u << cap, query.TangentEdge(i, degrees * std::numbers::pi / 180.).value());
        }
    }
#endif
    if (seen != 3) {
        throw std::runtime_error("missing rim");
    }
    return result;
}
}

/**
 * @brief Emits face, edge and tangent masks, plus the local extrusion decision.
 * @return Nonzero on invalid input or a reference failure.
 */
int main() {
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#else
    using namespace XOS::TS::Solid;
#endif
    unsigned count;
    double   d, degrees;
    while (std::cin >> d >> degrees >> count) {
        if (!count) {
            std::cout << RimSectors(d, degrees) << '\n';
            continue;
        }
#ifdef TS_REFERENCE_SMLIB
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     create(body->GetInfiniteRegion());
        if (create.CreateBox(d, 2. * d, 3. * d, SmAxis2Placement()) != SM_SUCCESS) {
            return 1;
        }
        SmTArray<SmFace*> f;
        SmTArray<SmEdge*> e;
        body->GetFaces(f);
        body->GetEdges(e);
        const auto        faces = Order(f.GetSize(), [&](unsigned i) { return Mask(f[i]); });
        const auto        edges = Order(e.GetSize(), [&](unsigned i) { return Mask(e[i]); });
        const SmZoneTol3d tol(std::max(1.e-3, std::sqrt(14. * d * d) * 1.e-3));
#else
        const auto      body = Box({d, 2. * d, 3. * d});
        const BodyQuery query(body);
        const auto&     points = body.Shell().vertices_;
        const auto      faces  = Order(body.Shell().faces_.size(), [&](unsigned i) {
            unsigned mask = 0;
            for (const auto& use : body.FaceEdges(i)) {
                mask |= Corner(points[use.vertex_]);
            }
            return mask;
        });
        const auto      edges  = Order(body.Shell().edges_.size(), [&](unsigned i) {
            const auto ends = body.EdgeVertices(i).value();
            return Corner(points[ends.x]) | Corner(points[ends.y]);
        });
#endif
        if (faces.size() != 6 || edges.size() != 12) {
            return 2;
        }
#ifndef TS_REFERENCE_SMLIB
        std::vector<std::size_t> order;
        for (unsigned i = 0; i < edges.size(); ++i) {
            unsigned mask;
            if (!(std::cin >> mask)) {
                return 6;
            }
            const auto entry = std::find_if(
                edges.begin(), edges.end(), [&](auto item) { return item.first == mask; });
            if (entry == edges.end()) {
                return 7;
            }
            order.push_back(entry->second);
        }
#endif
        unsigned tangent = 0;
        for (const auto& pair : edges) {
#ifdef TS_REFERENCE_SMLIB
            const bool smooth = e[pair.second]->IsTangentEdge(degrees);
#else
            const bool smooth =
                query.TangentEdge(pair.second, degrees * std::numbers::pi / 180.).value();
#endif
            tangent = tangent * 2 + smooth;
        }
        std::cout << tangent;
        for (const auto& item : faces) {
            std::cout << ' ' << item.first;
        }
        for (const auto& item : edges) {
            std::cout << ' ' << item.first;
        }
        std::cout << '\n';
        for (unsigned k = 0; k < count; ++k) {
            double x, y, z, a, b, c, radius;
            if (!(std::cin >> x >> y >> z >> a >> b >> c >> radius)) {
                return 3;
            }
            unsigned fm = 0, em = 0;
#ifdef TS_REFERENCE_SMLIB
            const SmPoint3d p(x, y, z);
            for (const auto& pair : faces) {
                SmPointClassification pc(tol);
                if (f[pair.second]->Point3DClassify(p, tol, TRUE, pc) != SM_SUCCESS) {
                    return 4;
                }
                const auto type  = pc.GetPointClass();
                const bool found = type == SM_PC_FACE || type == SM_PC_EDGE || type == SM_PC_VERTEX;
                fm               = fm * 2 + (found && pc.GetGap3d() <= tol.val);
            }
            for (const auto& pair : edges) {
                SmBoolean ok = FALSE;
                double    parameter, distance;
                if (e[pair.second]->ClosestPoint(p, ok, parameter, distance) != SM_SUCCESS) {
                    return 5;
                }
                em = em * 2 + (ok && distance <= tol.val);
            }
            std::cout << fm << ' ' << em << '\n';
#else
            const glm::dvec3 p(x, y, z);
            for (const auto& pair : faces) {
                fm = fm * 2 + query.StoredFace(pair.second, p).value();
            }
            for (const auto& pair : edges) {
                em = em * 2 + query.StoredEdge(pair.second, p).value();
            }
            const auto encode = [&](const EdgeEnd& pick) {
                if (!pick.face_) {
                    return pick.kind_ == EdgeEndKind::BOTH ? 256u : 0u;
                }
                return std::find_if(
                           faces.begin(),
                           faces.end(),
                           [&](auto item) { return item.second == *pick.face_; })
                    ->first;
            };
            const auto native = query.PickEdgeEnd(p, {a, b, c}, radius).value();
            const auto original =
                query.PickEdgeEnd(p, {a, b, c}, radius, 2. * query.ZoneTolerance(), order).value();
            std::cout << fm << ' ' << em << ' ' << encode(original) << ' ' << encode(native)
                      << '\n';
#endif
        }
    }
    return !std::cin.eof() || !std::cout.flush();
}
