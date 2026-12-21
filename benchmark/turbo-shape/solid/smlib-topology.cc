/**
 * @file smlib-topology.cc
 * @brief Exports analytic SMLib incidence and independently queries sheet and neighbour results.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmShell.h>
#include <SmLoop.h>
#include <SmPrimitiveCreation.h>
#include <SmRegion.h>

#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

/**
 * @brief Creates one connected analytic test body.
 * @param brep Empty reference body.
 * @param kind Fixture family.
 * @param d Dimension controlling primitive size.
 * @return True on successful construction.
 */
bool Build(SmBrep& brep, unsigned kind, double d) {
    SmPrimitiveCreation    create(brep.GetInfiniteRegion());
    const SmAxis2Placement frame;
    switch (kind) {
    case 0:  return create.CreateRectangle(d, 2. * d, frame) == SM_SUCCESS;
    case 1:  return create.CreateCircle(d, frame) == SM_SUCCESS;
    case 2:  return create.CreateBox(d, 2. * d, 3. * d, frame) == SM_SUCCESS;
    case 3:  return create.CreateCylinder(2. * d, d, frame) == SM_SUCCESS;
    case 4:  return create.CreateCone(2. * d, d, .5 * d, 0., 360., frame) == SM_SUCCESS;
    case 5:  return create.CreateCone(2. * d, d, 0., 0., 270., frame) == SM_SUCCESS;
    case 6:  return create.CreateSphere(d, 0., 360., frame) == SM_SUCCESS;
    case 7:  return create.CreateSphere(d, 0., 120., frame) == SM_SUCCESS;
    case 8:  return create.CreateTorus(3. * d, d, 0., 360., frame) == SM_SUCCESS;
    case 9:  return create.CreateTorus(3. * d, d, 0., 195., frame) == SM_SUCCESS;
    default: return create.CreateCylindricalBox(2. * d, d, 2. * d, -45., 135., frame) == SM_SUCCESS;
    }
}

/**
 * @brief Converts reference pointers into deterministic native numbers.
 * @param table Native entity table.
 * @param item Borrowed reference entity.
 * @return Position of the entity.
 * @throws std::runtime_error For a dangling entity.
 */
unsigned Find(const auto& table, const auto* item) {
    for (unsigned i = 0; i < table.GetSize(); ++i) {
        if (table[i] == item) {
            return i;
        }
    }
    throw std::runtime_error("unlisted SMLib entity");
}

/**
 * @brief Constructs concentric and sibling boxes and attaches each inner shell to its known parent.
 * @param brep Empty reference body.
 * @param roots Number of disjoint exterior boxes.
 * @param depth Maximum nesting level including the root.
 * @param scale Positive spacing in model units.
 * @throws std::runtime_error If the reference builder does not produce one region per box.
 */
void Nested(SmBrep& brep, unsigned roots, unsigned depth, double scale) {
    std::vector<std::pair<SmRegion*, SmRegion*>> links;
    std::set<SmRegion*>                          known{brep.GetInfiniteRegion()};
    for (unsigned i = 0; i < roots; ++i) {
        auto*      parent   = brep.GetInfiniteRegion();
        auto*      root     = parent;
        const bool siblings = i % 2;
        const auto levels   = depth - i % depth;
        for (unsigned j = 0; j < levels; ++j) {
            const double x     = 4. * depth * scale * i;
            const double inset = (siblings && j ? 2 * j - 1 : j) * scale;
            const double side  = siblings && j ? scale : 2. * (depth - j) * scale;
            if (siblings && j) {
                parent = root;
            }
            const SmAxis2Placement frame(x + inset, inset, inset, 1., 0., 0., 0., 1., 0.);
            SmPrimitiveCreation    create(brep.GetInfiniteRegion());
            if (create.CreateBox(side, side, side, frame) != SM_SUCCESS) {
                throw std::runtime_error("box construction");
            }
            SmTArray<SmRegion*> regions;
            brep.GetRegions(regions);
            if (regions.GetSize() != known.size() + 1) {
                throw std::runtime_error("region count");
            }
            for (unsigned r = 0; r < regions.GetSize(); ++r) {
                if (known.insert(regions[r]).second) {
                    links.emplace_back(regions[r], parent);
                    parent = regions[r];
                    if (!j) {
                        root = parent;
                    }
                    break;
                }
            }
        }
    }

    /*
     * The primitive builder puts all boxes in the exterior. Set up the known containment
     * explicitly before asking the original kernel to collect and separate the bodies.
     */
    for (const auto& [inner, parent] : links) {
        SmTArray<SmShell*> sides, mates;
        inner->GetShells(sides);
        if (sides.GetSize() != 1 || sides[0]->GetMatedShells(mates) != SM_SUCCESS ||
            mates.GetSize() != 1) {
            throw std::runtime_error("missing shell mate");
        }
        inner->SetIsVoid(parent->IsVoid() ? FALSE : TRUE);
        if (parent != brep.GetInfiniteRegion() &&
            (brep.GetInfiniteRegion()->Remove(mates[0]) != SM_SUCCESS ||
             parent->PostInsert(mates[0]) != SM_SUCCESS)) {
            throw std::runtime_error("shell placement");
        }
    }
}

/**
 * @brief Captures reference partition membership using the original face pointers.
 * @param body Input pointer, consumed by the original operation or returned as one part.
 * @param original All faces before separation.
 * @throws std::runtime_error On a failed reference operation.
 */
void Split(SmBrep*& body, const SmTArray<SmFace*>& original) {
    SmTArray<SmBrep*> parts;
    if (SmBrep::CreateOneBrepPerBody(body, parts) != SM_SUCCESS) {
        throw std::runtime_error("separation");
    }
    std::cout << '|' << parts.GetSize() << ' ';
    for (unsigned i = 0; i < parts.GetSize(); ++i) {
        std::unique_ptr<SmBrep> part(parts[i]);
        SmTArray<SmFace*>       faces;
        SmTArray<SmRegion*>     regions;
        SmTArray<SmEdge*>       edges;
        SmTArray<SmVertex*>     vertices;
        SmTArray<SmShell*>      shells;
        part->GetFaces(faces);
        part->GetRegions(regions);
        part->GetEdges(edges);
        part->GetVertices(vertices);
        part->GetShells(shells);
        std::set<unsigned> ids;
        for (unsigned f = 0; f < faces.GetSize(); ++f) {
            ids.insert(Find(original, faces[f]));
        }
        if (shells.GetSize() % 2 || ids.size() != faces.GetSize()) {
            throw std::runtime_error("split incidence");
        }
        std::cout << regions.GetSize() << ' ' << shells.GetSize() / 2 << ' ' << edges.GetSize()
                  << ' ' << vertices.GetSize() << ' ' << ids.size() << ' ';
        for (auto id : ids) {
            std::cout << id << ' ';
        }
        for (unsigned r = 0; r < regions.GetSize(); ++r) {
            SmTArray<SmShell*> sides;
            regions[r]->GetShells(sides);
            std::cout << (r && regions[r]->IsVoid()) << ' ' << sides.GetSize() << ' ';
            for (unsigned k = 0; k < sides.GetSize(); ++k) {
                SmTArray<SmFaceuse*> uses;
                sides[k]->GetFaceuses(uses);
                std::set<unsigned> members;
                for (unsigned u = 0; u < uses.GetSize(); ++u) {
                    members.insert(Find(original, uses[u]->GetFace()));
                }
                std::cout << members.size() << ' ';
                for (auto id : members) {
                    std::cout << id << ' ';
                }
            }
        }
    }
    std::cout << '\n';
}

/**
 * @brief Writes geometric shell records shared by adjacent regions.
 * @param brep Original input geometry.
 * @param nested Emit all oriented shells for the separation oracle.
 * @throws std::runtime_error For unsupported or invalid primitive incidence.
 */
void Export(SmBrep& brep, bool nested = false) {
    SmTArray<SmRegion*> regions;
    SmTArray<SmShell*>  shells;
    SmTArray<SmFace*>   faces;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmVertex*> vertices;
    brep.GetRegions(regions);
    brep.GetShells(shells);
    brep.GetFaces(faces);
    brep.GetEdges(edges);
    brep.GetVertices(vertices);
    if (!nested && (regions.GetSize() != shells.GetSize() || !faces.GetSize())) {
        throw std::runtime_error("expected one oriented shell per region");
    }
    std::cout << regions.GetSize() << ' ';
    for (unsigned r = 0; r < regions.GetSize(); ++r) {
        if (nested) {
            SmTArray<SmShell*> sides;
            regions[r]->GetShells(sides);
            std::cout << (r && regions[r]->IsVoid()) << ' ' << sides.GetSize() << ' ';
            for (unsigned k = 0; k < sides.GetSize(); ++k) {
                SmTArray<SmFaceuse*> uses;
                sides[k]->GetFaceuses(uses);
                std::set<unsigned> ids;
                for (unsigned u = 0; u < uses.GetSize(); ++u) {
                    ids.insert(Find(faces, uses[u]->GetFace()));
                }
                std::cout << "0 " << ids.size() << ' ';
                for (auto id : ids) {
                    std::cout << id << " 1 ";
                }
                std::cout << "0 ";
            }
            continue;
        }
        std::cout << "0 1 0 " << faces.GetSize() << ' ';
        for (unsigned f = 0; f < faces.GetSize(); ++f) {
            std::cout << f << " 1 ";
        }
        std::cout << "0 ";
    }
    std::cout << faces.GetSize() << ' ';
    for (unsigned f = 0; f < faces.GetSize(); ++f) {
        SmTArray<SmLoop*> loops;
        faces[f]->GetLoops(loops);
        std::cout << f << ' ' << loops.GetSize() << ' ';
        for (unsigned l = 0; l < loops.GetSize(); ++l) {
            SmTArray<SmEdgeuse*> uses;
            loops[l]->GetEdgeuses(uses);
            if (!uses.GetSize()) {
                SmTArray<SmVertex*> poles;
                loops[l]->GetVertices(poles);
                if (poles.GetSize() != 1) {
                    throw std::runtime_error("invalid vertex loop");
                }
                std::cout << "1 " << Find(vertices, poles[0]) << ' ';
                continue;
            }
            std::cout << "0 " << uses.GetSize() << ' ';
            for (unsigned u = 0; u < uses.GetSize(); ++u) {
                std::cout << Find(edges, uses[u]->GetEdge()) << ' '
                          << (uses[u]->GetOrientation() == SM_OT_SAME) << ' ';
            }
        }
    }
    std::cout << edges.GetSize() << ' ';
    for (unsigned e = 0; e < edges.GetSize(); ++e) {
        std::cout << e << ' ' << Find(vertices, edges[e]->GetStartVertex()) << ' '
                  << Find(vertices, edges[e]->GetEndVertex()) << ' ';
    }

    if (nested) {
        return;
    }
    std::cout << "|" << bool(brep.IsSheet()) << ' ' << faces.GetSize() << ' ';
    for (unsigned f = 0; f < faces.GetSize(); ++f) {
        SmTArray<SmEdge*> boundary;
        faces[f]->GetEdges(boundary);
        std::set<unsigned> neighbours;
        for (unsigned i = 0; i < boundary.GetSize(); ++i) {
            SmTArray<SmFace*> adjacent;
            boundary[i]->GetFaces(adjacent);
            for (unsigned j = 0; j < adjacent.GetSize(); ++j) {
                neighbours.emplace(Find(faces, adjacent[j]));
            }
        }
        neighbours.erase(f);
        std::cout << neighbours.size() << ' ';
        for (unsigned id : neighbours) {
            std::cout << id << ' ';
        }
    }
    std::cout << '\n';
}
}

/**
 * @brief Runs the original primitive builder and adjacency queries in isolation.
 * @param argc Argument count.
 * @param argv Optional separation mode.
 * @return Nonzero on a failed reference construction.
 */
int main(int argc, char** argv) {
    SmContext context;
    unsigned  kind;
    double    d;
    if (argc == 2 && std::string_view(argv[1]) == "--separate") {
        unsigned depth;
        while (std::cin >> kind >> depth >> d) {
            std::unique_ptr<SmBrep> owner(new (context) SmBrep());
            Nested(*owner, kind, depth, d);
            Export(*owner, true);
            SmTArray<SmFace*> faces;
            owner->GetFaces(faces);
            auto* raw = owner.release();
            Split(raw, faces);
        }
        return !std::cin.eof() || !std::cout.flush();
    }
    while (std::cin >> kind >> d) {
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        if (!Build(*body, kind, d)) {
            return 1;
        }
        Export(*body);
    }
    return !std::cin.eof() || !std::cout.flush();
}
