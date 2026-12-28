/**
 * @file solid-pipe-compare.cc
 * @brief Replays pipe operations and writes lossless coordinate and connectivity records.
 */

#include "solid/pipe/pipe-geometry.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;
using Path  = std::vector<Point>;

/**
 * @brief Reads one required input value.
 * @param T Numeric field type.
 * @return Parsed field or an exception on malformed data.
 */
template <class T>
T Number() {
    T value{};
    if (!(std::cin >> value)) {
        throw std::runtime_error("incomplete pipe input");
    }
    return value;
}

/**
 * @brief Reads an allocation count from the test stream.
 * @return Bounded number of entries.
 */
std::size_t Count() {
    const auto n = Number<std::size_t>();
    if (n > 50000) {
        throw std::runtime_error("oversized test fixture");
    }
    return n;
}

/**
 * @brief Consumes a single ordered position.
 * @return Cartesian triple.
 */
Point Vector() {
    return {Number<double>(), Number<double>(), Number<double>()};
}

/**
 * @brief Reads a complete point array.
 * @return Owned point sequence.
 */
Path Points() {
    Path path(Count());
    for (auto& p : path) {
        p = Vector();
    }
    return path;
}

/**
 * @brief Parallel buffers for numeric results and exact topology.
 */
struct Record {
    /**
     * @brief Coordinates and scalar results, in source order.
     */
    std::vector<double> values_;
    /**
     * @brief Nonnegative connectivity and array sizes.
     */
    std::vector<std::uint64_t> ids_;

    /**
     * @brief Appends Cartesian coordinates without GLM padding.
     * @param p Position or direction.
     */
    void Add(Point p) {
        values_.insert(values_.end(), {p.x, p.y, p.z});
    }

    /**
     * @brief Appends all controls and the directed face indices.
     * @param cage Complete sweep or appended junction.
     * @param rim Number of vertices on one terminal, zero for junctions.
     */
    void Mesh(const CagePiece& cage, std::size_t rim) {
        ids_ = {cage.points_.size(), cage.faces_.size(), rim};
        for (auto p : cage.points_) {
            Add(p);
        }
        for (const auto& face : cage.faces_) {
            ids_.insert(ids_.end(), face.begin(), face.end());
        }
    }

    /**
     * @brief Writes a length-prefixed native binary record.
     * @param ok Whether the operation was accepted.
     */
    void Write(bool ok) const {
        const std::array<std::uint64_t, 3> header{std::uint64_t(ok), values_.size(), ids_.size()};
        std::cout.write(reinterpret_cast<const char*>(header.data()), sizeof(header));
        if (!values_.empty()) {
            std::cout.write(
                reinterpret_cast<const char*>(values_.data()), values_.size() * sizeof(double));
        }
        if (!ids_.empty()) {
            std::cout.write(
                reinterpret_cast<const char*>(ids_.data()), ids_.size() * sizeof(std::uint64_t));
        }
    }
};

/**
 * @brief Reads the requested operation and records successful output.
 * @param kind Operation code from the shared generator.
 * @param out Fresh result buffer.
 * @return Acceptance flag.
 */
bool Run(unsigned kind, Record& out) {
    using Pipe = PipeGeometry;
    switch (kind) {
    case 0: {
        std::vector<Path>       paths(Count());
        std::vector<Pipe::Path> views;
        for (auto& p : paths) {
            p = Points();
            views.emplace_back(p);
        }
        const auto value = Pipe::PrepareNetwork(views);
        if (!value) {
            return false;
        }
        out.ids_.push_back(value->paths_.size());
        for (const auto& path : value->paths_) {
            out.ids_.push_back(path.size());
            for (auto p : path) {
                out.Add(p);
            }
        }
        out.ids_.push_back(value->nodes_.size());
        for (auto p : value->nodes_) {
            out.Add(p);
        }
        for (auto e : value->ends_) {
            out.ids_.insert(out.ids_.end(), e.begin(), e.end());
        }
        return true;
    }
    case 1: {
        const auto                      average = Count(), minimum = Count();
        std::vector<Path>               paths(Count());
        std::vector<Pipe::OrientedPath> views;
        for (auto& p : paths) {
            const bool forward = Number<bool>();
            p                  = Points();
            views.emplace_back(p, forward);
        }
        const auto value = Pipe::Sample(views, average, minimum);
        if (!value) {
            return false;
        }
        for (auto p : *value) {
            out.Add(p);
        }
        return true;
    }
    case 2: {
        std::vector<PipeChord> chords(Count());
        for (auto& chord : chords) {
            chord = {Vector(), Vector(), Number<double>()};
        }
        const auto value = Pipe::Clearance(chords);
        if (!value) {
            return false;
        }
        out.values_.push_back(*value);
        return true;
    }
    case 3: {
        const auto start = Number<double>(), end = Number<double>();
        const auto value = Pipe::Trim(Points(), start, end);
        if (!value) {
            return false;
        }
        for (auto p : *value) {
            out.Add(p);
        }
        return true;
    }
    case 4: {
        const auto tangent = Vector();
        const auto value   = Pipe::OutwardPort(tangent, Count());
        if (!value) {
            return false;
        }
        out.Add(*value);
        return true;
    }
    case 5: {
        const auto       radius  = Number<double>();
        const auto       density = Count();
        const auto       closed  = Number<bool>();
        const std::array caps{Number<bool>(), Number<bool>()};
        const auto       value = Pipe::Sweep(Points(), radius, density, closed, caps);
        if (!value) {
            return false;
        }
        out.Mesh(value->cage_, value->ends_[0].size());
        for (auto p : value->tangents_) {
            out.Add(p);
        }
        for (const auto& ring : value->ends_) {
            out.ids_.insert(out.ids_.end(), ring.begin(), ring.end());
        }
        return true;
    }
    case 6: {
        const auto                            faces   = Count();
        const auto                            center  = Vector();
        const auto                            density = Count();
        const auto                            points  = Points();
        std::vector<std::vector<std::size_t>> rings(Count());
        std::vector<JunctionPort>             ports;
        for (auto& ring : rings) {
            const auto dir     = Vector();
            const auto radius  = Number<double>();
            const auto reverse = Number<bool>();
            ring.resize(Count());
            for (auto& id : ring) {
                id = Count();
            }
            ports.push_back({dir, ring, radius, reverse});
        }
        const auto value = Pipe::Junction(points, faces, center, ports, density);
        if (!value) {
            return false;
        }
        out.Mesh(*value, 0);
        return true;
    }
    default: throw std::runtime_error("unknown pipe operation");
    }
}
}

/**
 * @brief Consumes one operation per input record.
 * @return Zero when all requests and results are complete.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    unsigned kind{};
    while (std::cin >> kind) {
        Record     out;
        const bool ok = Run(kind, out);
        out.Write(ok);
    }
    return std::cin.eof() && std::cout ? 0 : 1;
}
