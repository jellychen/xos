/**
 * @file solid-stroke-compare.cc
 * @brief Replays projected strokes and prints all fields including signed zeros.
 */

#include <solid/sketch/outline.h>

#include <bit>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;
using namespace XOS::TS::Solid::Outline;

/**
 * @brief Reads one field or rejects a truncated fixture.
 * @param cursor First unread character of the current drawing.
 * @return Numeric value.
 * @throws std::runtime_error On invalid data.
 */
double Number(std::string_view& cursor) {
    while (cursor.starts_with(' ')) {
        cursor.remove_prefix(1);
    }
    double value;
    const auto [end, error] = std::from_chars(cursor.data(), cursor.data() + cursor.size(), value);
    if (error != std::errc{}) {
        throw std::runtime_error("Incomplete stroke");
    }
    cursor.remove_prefix(static_cast<std::size_t>(end - cursor.data()));
    return value;
}

/**
 * @brief Reads a local point in coordinate order.
 * @param cursor First unread character of the current drawing.
 * @return Two coordinates.
 */
glm::dvec2 Point(std::string_view& cursor) {
    return {Number(cursor), Number(cursor)};
}

/**
 * @brief Reads a bounded test vector length.
 * @param cursor First unread character of the current drawing.
 * @return Element count.
 * @throws std::runtime_error On an invalid length.
 */
std::size_t Count(std::string_view& cursor) {
    const double value = Number(cursor);
    if (!(value >= 0. && value <= 65536.)) {
        throw std::runtime_error("Bad stroke count");
    }
    return static_cast<std::size_t>(value);
}

/**
 * @brief Decodes one piece with all spline attributes.
 * @param cursor First unread character of the current drawing.
 * @return Owned outline geometry.
 * @throws std::runtime_error For unknown geometry.
 */
Piece Read(std::string_view& cursor) {
    switch (Count(cursor)) {
    case 0: return Point(cursor);
    case 1: return PlanarLine{Point(cursor), Point(cursor)};
    case 2: return SketchCircle{Point(cursor), Number(cursor)};
    case 3: return Arc{Point(cursor), Point(cursor), Point(cursor)};
    case 4: return ProjectedConic{Point(cursor), Point(cursor), Point(cursor), Number(cursor)};
    case 5: return ProjectedEllipse{Point(cursor), Point(cursor), Number(cursor)};
    case 6: {
        Spline s;
        s.control_  = Count(cursor) != 0;
        s.degree_   = static_cast<unsigned>(Count(cursor));
        s.periodic_ = Count(cursor) != 0;
        s.points_.resize(Count(cursor));
        for (auto& p : s.points_) {
            p = Point(cursor);
        }
        if (Count(cursor)) {
            auto& [k, w] = s.nurbs_.emplace();
            for (auto* array : {&k, &w}) {
                array->resize(Count(cursor));
                for (auto& v : *array) {
                    v = Number(cursor);
                }
            }
        }
        return s;
    }
    default: throw std::runtime_error("Bad stroke kind");
    }
}

/**
 * @brief Appends one unsigned field without stream locale conversion.
 * @param row Reusable drawing buffer.
 * @param value Bit pattern, count or index.
 */
void Field(std::string& row, std::uint64_t value) {
    char digits[21];
    auto end = std::to_chars(digits, digits + 20, value).ptr;
    *end++   = ' ';
    row.append(digits, end);
}

/**
 * @brief Writes all output fields
 * @param row Reusable drawing buffer. in original order as integers.
 * @param pieces Results to compare.
 */
void Emit(std::string& row, std::span<const Piece> pieces) {
    const auto number = [&](double x) { Field(row, std::bit_cast<std::uint64_t>(x)); };
    const auto point  = [&](glm::dvec2 p) {
        number(p.x);
        number(p.y);
    };
    Field(row, pieces.size());
    for (const auto& g : pieces) {
        Field(row, g.index());
        if (auto* p = std::get_if<glm::dvec2>(&g)) {
            point(*p);
        } else if (auto* line = std::get_if<PlanarLine>(&g)) {
            point(line->front());
            point(line->back());
        } else if (auto* circle = std::get_if<SketchCircle>(&g)) {
            point(circle->center_);
            number(circle->radius_);
        } else if (auto* arc = std::get_if<Arc>(&g)) {
            point(arc->center_);
            point(arc->start_);
            point(arc->end_);
        } else if (auto* c = std::get_if<ProjectedConic>(&g)) {
            point(c->start_);
            point(c->apex_);
            point(c->end_);
            number(c->rho_);
        } else if (auto* e = std::get_if<ProjectedEllipse>(&g)) {
            point(e->center_);
            point(e->major_end_);
            number(e->minor_);
        } else {
            const auto& s = std::get<Spline>(g);
            Field(row, s.control_);
            Field(row, s.degree_);
            Field(row, s.periodic_);
            Field(row, s.points_.size());
            for (auto v : s.points_) {
                point(v);
            }
            Field(row, s.nurbs_.has_value());
            if (s.nurbs_) {
                for (auto* a : {&s.nurbs_->first, &s.nurbs_->second}) {
                    Field(row, a->size());
                    for (double x : *a) {
                        number(x);
                    }
                }
            }
        }
    }
}

/**
 * @brief Checks major and minor arc distinction, joining, joint priority and bridge order.
 * @throws std::runtime_error If a geometric invariant fails.
 */
void Check() {
    const glm::dvec2         center{0., 0.}, a{1., 0.}, b{1., 5.e-8};
    const std::vector<Piece> arcs{
        Arc{center, a, b},
        Arc{center, b, a}
    };
    const auto joined = TidySilhouette(arcs);
    if (DropCoincident(arcs, 1.e-7).size() != 2 || joined.size() != 1 ||
        std::get<SketchCircle>(joined.front()).radius_ != 1. || Near(arcs[0], {-1., 0.}, 1.e-6) ||
        !Near(arcs[1], {-1., 0.}, 1.e-6)) {
        throw std::runtime_error("Complementary arcs");
    }
    std::vector<Piece> bridge{
        PlanarLine{            center, {4., 0.}},
        PlanarLine{glm::dvec2{0., 2.}, {4., 2.}},
        PlanarLine{                 a, {1., 2.}}
    };
    if (InteriorLineIndexes(bridge, 0.) != std::vector<std::size_t>{2}) {
        throw std::runtime_error("Missing bridge");
    }
    bridge.push_back(PlanarLine{
        b, {1., 3.}
    });
    MeetAtSharedEnds(bridge, 1.e-7);
    if (std::get<PlanarLine>(bridge.back())[0] != a) {
        throw std::runtime_error("Moved representative");
    }
}

}

/**
 * @brief Runs independent checks and six queries for each input collection.
 * @param argc Number of command arguments.
 * @param argv Optional timing switch.
 * @return Zero on successful replay.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Check();

    using Clock = std::chrono::steady_clock;
    Clock::duration elapsed{};
    std::string     input, row;
    while (std::getline(std::cin, input)) {
        std::string_view   cursor    = input;
        const double       tolerance = Number(cursor);
        const auto         point     = Point(cursor);
        std::vector<Piece> pieces(Count(cursor));
        for (auto& piece : pieces) {
            piece = Read(cursor);
        }

        /*
         * Time the six calls and their input copies together, excluding
         * text parsing, formatting and process startup on both sides.
         */
        const auto                 begin = Clock::now();
        std::vector<std::uint64_t> hits;
        hits.reserve(pieces.size());
        for (const auto& piece : pieces) {
            hits.push_back(Near(piece, point, tolerance));
        }
        const auto ids        = InteriorLineIndexes(pieces, tolerance);
        const auto stretch    = TidyStretch(pieces);
        const auto silhouette = TidySilhouette(pieces);
        auto       joints     = pieces;
        MeetAtSharedEnds(joints, tolerance);
        const auto merged = DropCoincident(std::move(pieces), tolerance);
        elapsed += Clock::now() - begin;

        row.clear();
        for (auto hit : hits) {
            Field(row, hit);
        }
        Field(row, ids ? ids->size() : 0);
        if (ids) {
            for (auto i : *ids) {
                Field(row, i);
            }
        }
        Emit(row, stretch);
        Emit(row, silhouette);
        Emit(row, joints);
        Emit(row, merged);
        std::cout << row << '\n';
    }
    if (argc == 2 && std::string_view(argv[1]) == "--timing") {
        std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    }
}
