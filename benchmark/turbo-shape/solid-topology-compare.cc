/**
 * @file solid-topology-compare.cc
 * @brief Compares ordered incidence and numbering against kernel-api canonical.
 */

#include <solid/topo/body-compound.h>
#include <solid/topo/region-contact.h>
#include <solid/topo/topology.h>

#include <algorithm>
#include <bit>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;
using Id = HeldTopology::Id;

/**
 * @brief Reads a checked unsigned integer from the replay stream.
 * @return The next input word.
 * @throws std::runtime_error On truncated input.
 */
Id Next() {
    Id value;
    if (!(std::cin >> value)) {
        throw std::runtime_error("truncated topology input");
    }
    return value;
}

/**
 * @brief Reads one list of handles.
 * @return Ordered wire identifiers.
 */
std::vector<Id> Wires() {
    std::vector<Id> result(Next());
    for (auto& id : result) {
        id = Next();
    }
    return result;
}

/**
 * @brief Reads one list of oriented entities.
 * @return Ordered identifier and orientation pairs.
 */
std::vector<std::pair<Id, bool>> Directed() {
    std::vector<std::pair<Id, bool>> result(Next());
    for (auto& [id, forward] : result) {
        id      = Next();
        forward = Next() != 0;
    }
    return result;
}

/**
 * @brief Decodes one replay fixture, including deliberate dangling references.
 * @return A record in its native order.
 * @throws std::runtime_error On malformed shell or loop tags.
 */
HeldTopology Read() {
    HeldTopology input;
    input.regions_.resize(Next());
    for (auto& region : input.regions_) {
        region.void_ = Next() != 0;
        region.shells_.resize(Next());
        for (auto& shell : region.shells_) {
            switch (Next()) {
            case 0:  shell = FaceShell<Id>{Directed(), Wires()}; break;
            case 1:  shell = Wires(); break;
            case 2:  shell = Next(); break;
            default: throw std::runtime_error("shell tag");
            }
        }
    }
    input.faces_.resize(Next());
    for (auto& [id, loops] : input.faces_) {
        id = Next();
        loops.resize(Next());
        for (auto& loop : loops) {
            switch (Next()) {
            case 0:  loop = Directed(); break;
            case 1:  loop = Next(); break;
            default: throw std::runtime_error("loop tag");
            }
        }
    }
    input.edges_.resize(Next());
    for (auto& [id, ends] : input.edges_) {
        id   = Next();
        ends = {Next(), Next()};
    }
    return input;
}

/**
 * @brief Maps fixture geometry into canonical order and times only the material query.
 * @param topology Numbered input record.
 * @return Query duration excluding parsing, renumbering and output.
 */
std::chrono::nanoseconds Contacts(const Topology& topology) {
    std::vector<glm::dvec3> source(Next());
    for (auto& point : source) {
        point = {
            std::bit_cast<double>(Next()),
            std::bit_cast<double>(Next()),
            std::bit_cast<double>(Next())};
    }
    std::vector<glm::dvec3> points;
    for (auto id : topology.Vertices().Ids()) {
        points.push_back(source.at(id));
    }

    /*
     * Equal ordered endpoints fix the line or polyline payload. The two remaining
     * labels encode curve type or circle radius, and optional rational control weight.
     */
    const auto                     count = topology.Edges().Ids().size();
    std::vector<glm::dvec2>        intervals(count);
    std::vector<std::array<Id, 2>> curves(count);
    for (std::size_t e = 0; e < count; ++e) {
        const auto index = topology.Edges().Index(e).value();
        intervals[index] = {std::bit_cast<double>(Next()), std::bit_cast<double>(Next())};
        curves[index]    = {Next(), Next()};
    }
    const auto start    = std::chrono::steady_clock::now();
    const auto contacts = RegionContacts(
        topology, points, intervals, [&](auto a, auto b) { return curves[a] == curves[b]; });
    const auto duration = std::chrono::steady_clock::now() - start;
    std::cout << contacts.value().size();
    for (const auto& item : *contacts) {
        std::cout << ' ' << item.regions_[0] << ' ' << item.regions_[1] << ' '
                  << unsigned(item.kind_);
    }
    std::cout << '\n';
    return std::chrono::duration_cast<std::chrono::nanoseconds>(duration);
}

/**
 * @brief Emits a comparable sequence including its length.
 * @param values Indexed data in its public order.
 */
void List(const auto& values) {
    std::cout << values.size() << ' ';
    for (const auto& entry : values) {
        if constexpr (requires { entry.first; }) {
            std::cout << entry.first << ' ' << entry.second << ' ';
        } else {
            std::cout << entry << ' ';
        }
    }
}

/**
 * @brief Serializes every numbered item and checks both directions of each lookup.
 * @param t Complete native result.
 * @param queries Include derived adjacency for the kernel-api numbering oracle.
 * @throws std::runtime_error For a broken mapping or range check.
 */
void Emit(const Topology& t, bool queries = true) {
    for (const auto order : {&t.Faces(), &t.Edges(), &t.Vertices()}) {
        List(order->Ids());
        std::size_t i = 0;
        for (Id id : order->Ids()) {
            if (order->Index(id) != i++) {
                throw std::runtime_error("inverse numbering");
            }
        }
    }
    if (queries) {
        std::cout << t.MaterialRegions() << ' ' << t.FaceShells() << ' ' << t.LoopPlaces() << ' ';
    }
    std::cout << t.Shells().size() << ' ';
    for (const auto& shell : t.Shells()) {
        std::cout << shell.index() << ' ';
        if (const auto faces = std::get_if<0>(&shell)) {
            List(faces->faces_);
            List(faces->wires_);
        } else if (const auto wires = std::get_if<1>(&shell)) {
            List(*wires);
        } else {
            std::cout << std::get<2>(shell) << ' ';
        }
    }
    std::cout << t.Regions().size() << ' ';
    for (const auto& r : t.Regions()) {
        std::cout << r.void_ << ' ';
        List(r.shells_);
    }
    if (queries) {
        List(t.OpenFaceShells());
    }
    const auto nf = t.Faces().Ids().size(), ne = t.Edges().Ids().size();
    if (t.FaceLoops(nf) || t.FaceEdges(nf) || !t.FaceNeighbours(nf).empty() || t.EdgeUses(ne) ||
        t.EdgeVertices(ne) || t.EdgeFacePair(ne) || !t.EdgeFaces(ne).empty()) {
        throw std::runtime_error("invalid topology index");
    }
    for (std::size_t f = 0; f < nf; ++f) {
        const auto loops = t.FaceLoops(f).value();
        std::cout << loops.size() << ' ';
        for (const auto& loop : loops) {
            std::cout << loop.index() << ' ';
            if (const auto list = std::get_if<0>(&loop)) {
                List(*list);
            } else {
                std::cout << std::get<1>(loop) << ' ';
            }
        }
        if (queries) {
            List(t.FaceEdges(f).value());
            List(t.FaceNeighbours(f));
        }
    }
    for (std::size_t e = 0; e < ne; ++e) {
        const auto [a, b] = t.EdgeVertices(e).value();
        const auto uses   = t.EdgeUses(e).value();
        std::cout << a << ' ' << b << ' ' << uses.size() << ' ';
        for (const auto& u : uses) {
            std::cout << u.x << ' ' << u.y << ' ' << u.z << ' ';
        }
        if (!queries) {
            continue;
        }
        List(t.EdgeFaces(e));
        if (const auto pair = t.EdgeFacePair(e)) {
            std::cout << pair->front() << ' ' << pair->back() << ' ';
        }
    }
}

/**
 * @brief Sends one native closed shell to the independent SolidCore compound builder.
 * @param body Validated body with local entity identifiers.
 */
void WritePiece(const Body& body) {
    const auto  record = HeldTopology::FromBody(body).value();
    const auto& outer  = std::get<0>(record.regions_[0].shells_[0]);
    std::cout << "2 ";
    for (unsigned side = 0; side < 2; ++side) {
        std::cout << "0 1 0 ";
        List(outer.faces_);
        List(outer.wires_);
    }
    std::cout << record.faces_.size() << ' ';
    for (const auto& [f, loops] : record.faces_) {
        std::cout << f << ' ' << loops.size() << ' ';
        for (const auto& ring : loops) {
            std::cout << "0 ";
            List(std::get<0>(ring));
        }
    }
    std::cout << record.edges_.size() << ' ';
    for (const auto& [e, ends] : record.edges_) {
        std::cout << e << ' ' << ends[0] << ' ' << ends[1] << ' ';
    }
    std::cout << body.Shell().vertices_.size() << " 0";
}

/**
 * @brief Forms one group of disjoint solids and writes both the input and numbered result.
 * @throws std::runtime_error On invalid fixture geometry or a failed closure check.
 */
void Compound() {
    const auto        count = Next();
    std::vector<Body> bodies;
    bodies.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto kind = Next();
        const auto size = double(Next()) / 100.;
        PlaneForm  frame;
        frame.origin_ = {100. * i, 0., 0.};
        switch (kind) {
        case 0:  bodies.push_back(Box({size, 2. * size, 3. * size}, frame.origin_)); break;
        case 1:  bodies.push_back(Cylinder(size, 2. * size, frame)); break;
        case 2:  bodies.push_back(Frustum(size, .5 * size, 2. * size, frame)); break;
        case 3:  bodies.push_back(Tube(size, .25 * size, 2. * size, frame)); break;
        default: throw std::runtime_error("compound fixture type");
        }
        const auto& body = bodies.back();
        if (!body || !body.Shell().IsClosedManifold()) {
            throw std::runtime_error("invalid source piece");
        }
        if (i) {
            std::cout << '|';
        }
        WritePiece(body);
    }
    const auto t = BodyCompound::JoinPieces(bodies).value().Numbered().value();
    if (!t.CheckStructure() || t.MaterialRegions() != count) {
        throw std::runtime_error("invalid aggregate");
    }
    std::cout << '#';
    Emit(t, false);
    std::cout << '\n';
}

/**
 * @brief Times material selection or complete exterior-shell separation.
 * @param t Source topology.
 * @param separate True for the SMLib exterior-shell operation.
 * @return Query duration excluding input and output.
 */
std::chrono::nanoseconds Parts(const Topology& t, bool separate) {
    std::vector<std::vector<std::size_t>> groups;
    if (!separate) {
        if (Next() != t.Vertices().Ids().size()) {
            throw std::runtime_error("vertex count");
        }
        groups.resize(Next());
        for (auto& group : groups) {
            group.resize(Next());
            for (auto& index : group) {
                index = Next();
            }
        }
    }
    const auto start    = std::chrono::steady_clock::now();
    const auto result   = separate ? t.SeparateBodies() : t.Parts(groups);
    const auto duration = std::chrono::steady_clock::now() - start;
    if (!result) {
        std::cout << "-1\n";
    } else {
        std::cout << result->size() << ' ';
        for (const auto& part : *result) {
            if (separate) {
                std::cout << part.Regions().size() << ' ' << part.Shells().size() << ' '
                          << part.Edges().Ids().size() << ' ' << part.Vertices().Ids().size()
                          << ' ';
                std::vector<Id> original;
                for (auto index : part.Faces().Ids()) {
                    original.push_back(t.Faces().Ids()[index]);
                }
                std::sort(original.begin(), original.end());
                List(original);
                for (const auto& region : part.Regions()) {
                    std::cout << region.void_ << ' ' << region.shells_.size() << ' ';
                    for (auto s : region.shells_) {
                        original.clear();
                        const auto& shell = std::get<0>(part.Shells()[s]);
                        for (const auto& face : shell.faces_) {
                            const auto index = part.Faces().Ids()[face.first];
                            original.push_back(t.Faces().Ids()[index]);
                        }
                        std::sort(original.begin(), original.end());
                        List(original);
                    }
                }
            } else {
                Emit(part, false);
            }
        }
        std::cout << '\n';
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(duration);
}
}

/**
 * @brief Replays numbering, region and connectivity queries.
 * @param argc Argument count.
 * @param argv Optional connectivity, contact, part or separation query.
 * @return Nonzero for malformed input or a failed invariant.
 */
int main(int argc, char** argv) {
    const bool connectivity = argc == 2 && std::string_view(argv[1]) == "--connectivity";
    const bool contacts     = argc == 2 && std::string_view(argv[1]) == "--contacts";
    const bool parts        = argc == 2 && std::string_view(argv[1]) == "--parts";
    const bool separate     = argc == 2 && std::string_view(argv[1]) == "--separate";
    const bool compound     = argc == 2 && std::string_view(argv[1]) == "--compound";
    if (argc != 1 && !connectivity && !contacts && !parts && !separate && !compound) {
        return 2;
    }
    using Clock = std::chrono::steady_clock;
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::chrono::nanoseconds elapsed{};
    while (std::cin >> std::ws && !std::cin.eof()) {
        if (compound) {
            Compound();
            continue;
        }
        const auto    input = Read();
        TopologyError error;
        const auto    start    = Clock::now();
        const auto    topology = Topology::Canonical(input, &error);
        if (parts || separate) {
            elapsed += Parts(topology.value(), separate);
            continue;
        }
        if (contacts) {
            elapsed += Contacts(topology.value());
            continue;
        }
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (connectivity && topology) {
            const auto n = topology->Faces().Ids().size();
            std::cout << topology->IsSheet() << ' ' << n << ' ';
            for (std::size_t i = 0; i < n; ++i) {
                List(topology->FaceNeighbours(i));
            }
            std::cout << '\n';
            continue;
        }
        std::cout << unsigned(error) << ' ';
        if (topology) {
            Emit(*topology);
        }
        std::cout << '\n';
    }
    std::cerr << elapsed.count() << '\n';
    return !std::cin.eof() || !std::cout.flush();
}
