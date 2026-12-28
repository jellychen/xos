/**
 * @file solid-removing-compare.cc
 * @brief Checks the raw and retained overflow-first operations against identical ordered picks.
 */

#include "solid/held/held-kernel.h"
#include "solid/historical/body-history.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Checks assertions in all build modes.
 * @param ok Required condition.
 * @param message Failure diagnostic.
 */
void Require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks that every welded triangle side has one opposing side.
 * @param body Checked solid.
 */
void Mesh(const Body& body) {
    const auto mesh = body.Triangulate(.04, {});
    Require(mesh && !mesh.triangles_.empty(), "missing triangles");
    std::vector<std::pair<unsigned, unsigned>> edges;
    edges.reserve(mesh.triangles_.size() * 3);
    for (const auto triangle : mesh.triangles_) {
        for (unsigned i = 0; i < 3; ++i) {
            const auto a = mesh.weld_.at(triangle[i]), b = mesh.weld_.at(triangle[(i + 1) % 3]);
            Require(a != b, "collapsed triangle");
            edges.emplace_back(a, b);
        }
    }
    std::ranges::sort(edges);
    Require(std::ranges::adjacent_find(edges) == edges.end(), "repeated directed edge");
    for (const auto& [a, b] : edges) {
        Require(std::ranges::binary_search(edges, std::pair{b, a}), "missing opposite");
    }
}

/**
 * @brief Verifies immutable input, body identity and geometric deletion flags on both entry points.
 * @param size Physical box dimensions.
 * @param picks Locations in application order.
 * @param radius Common radius.
 * @param turn Turn rule.
 * @param emit Whether to stream the checked result.
 * @return The raw result, empty if both paths refused.
 */
std::optional<RemovingResult<Body>>
Check(Point size, std::span<const Point> picks, double radius, FilletTurn turn, bool emit) {
    const auto stock  = HeldKernel::Hold(Box(size)).value();
    const auto before = stock.Native().Volume();
    auto       out    = FilletRemoving(stock.Native(), picks, radius, turn);
    const auto held   = HeldKernel::FilletRemoving(stock, picks, radius, turn);
    Require(bool(out) == bool(held), "inconsistent refusal");
    Require(
        stock.Native().Volume() == before && stock.Native().Counts().faces_ == 6 &&
            stock.Native().Check(),
        "mutated stock");
    if (!out) {
        if (emit) {
            std::cout << " refused";
        }
        return {};
    }
    const auto& body = out->body_;
    Require(
        body.Shell().IsClosedManifold() && body.Check(CheckLevel::ALL) && body.Volume() > 0. &&
            body.Volume() < before,
        "invalid output");
    Require(
        out->dropped_ == held->dropped_ && body.Volume() == held->body_.Native().Volume() &&
            body.Area() == held->body_.Native().Area() &&
            body.Shell().vertices_ == held->body_.Native().Shell().vertices_,
        "retained mismatch");
    // All reference picks are exact midpoints. A removed span must have left
    // the original midpoint behind, including when the far corner was kept.
    for (auto p : out->dropped_) {
        const auto source = NearestEdge(stock.Native(), p);
        const auto target = NearestEdge(body, p);
        Require(
            source && source->distance_ < 1.e-8 && target && target->distance_ > 1.e-8,
            "deletion still present");
    }
    Mesh(body);
    BodyHistory history(2);
    Require(
        history.Commit(stock.Native()) && history.Commit(body) && history.Undo() &&
            &history.Current().Shell() == &stock.Native().Shell() &&
            history.Current().Volume() == before,
        "undo stock");
    Require(
        !history.Commit({}) && history.Redo() && &history.Current().Shell() == &body.Shell(),
        "recover result after rejected edit");
    if (emit) {
        const auto count = body.Counts();
        std::cout << " ok true " << count.vertices_ << ' ' << count.edges_ << ' ' << count.faces_
                  << ' ' << body.Area() << ' ' << body.Volume() << ' ';
        auto next = out->dropped_.begin();
        for (auto p : picks) {
            const bool gone = next != out->dropped_.end() && *next == p;
            std::cout << int(gone);
            if (gone) {
                ++next;
            }
        }
        Require(next == out->dropped_.end(), "report order");
        for (auto p : body.Shell().vertices_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    return out;
}

/**
 * @brief Exercises every side of the box through the shared comparison protocol.
 * @return Zero on complete input.
 */
int Compare() {
    std::cout << std::setprecision(17);
    unsigned id, turn, n;
    Point    size;
    double   radius;
    while (std::cin >> id) {
        if (!(std::cin >> size.x >> size.y >> size.z >> radius >> turn >> n) || n > 12 ||
            turn > 3) {
            return 1;
        }
        std::vector<Point> picks(n);
        for (auto& p : picks) {
            if (!(std::cin >> p.x >> p.y >> p.z)) {
                return 1;
            }
        }
        std::cout << id;
        Check(size, picks, radius, static_cast<FilletTurn>(turn), true);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Checks the first pass with two disappearing picks, one retained far edge and invalid
 * requests.
 */
void Smoke() {
    const Point      size{40., 15., 25.}, lead{20., 0., 0.}, left{0., 7.5, 0.}, right{40., 7.5, 0.};
    const std::array picks{right, lead, left};
    const auto       trimmed = Check(size, picks, 17., FilletTurn::MITRE, false);
    Require(
        trimmed && trimmed->dropped_ == std::vector<Point>{right, left} &&
            std::abs(trimmed->body_.Volume() - 12522.346569523199) < 1.e-7,
        "two removed edges");
    const auto kept = Check(size, std::array{lead}, 17., FilletTurn::MITRE, false);
    Require(
        kept && kept->dropped_.empty() && kept->body_.Volume() > trimmed->body_.Volume(),
        "far edge");
    Require(!Check(size, std::array{left, left}, 17., FilletTurn::MITRE, false), "duplicate");
    Require(
        !Check(size, std::array{lead, Point(0., 0., 10.)}, 17., FilletTurn::AUTO, false),
        "partial survivor");
    Require(!Check(size, picks, 0., FilletTurn::MITRE, false), "radius");
    const auto body = HeldKernel::Hold(Box(size)).value();
    Stop       stop;
    WorkScope  scope(stop);
    stop.Request();
    Require(
        !FilletRemoving(body.Native(), picks, 17.) && !HeldKernel::FilletRemoving(body, picks, 17.),
        "cancelled");
}

}

/**
 * @brief Runs deletion and rollback checks or the separate comparison stream.
 * @param argc Argument count.
 * @param argv Optional --compare flag.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare();
    }
    if (argc != 1) {
        return 1;
    }
    Smoke();
    std::cout << "overflow-first smoke passed\n";
}
