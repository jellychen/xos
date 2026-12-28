/**
 * @file solid-contact-compare.cc
 * @brief Replays immutable contact queries and prints bit-exact bounds and topology counts.
 */

#include "solid/held/held-kernel.h"

#include "solid/topo/body.h"
#include "solid/topo/periodic-turn.h"

#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Builds one validated native solid from the primitive stream.
 * @return Closed checked body.
 */
HeldBody Primitive() {
    char       kind;
    glm::dvec3 p, size;
    if (!(std::cin >> kind)) {
        throw std::runtime_error("invalid contact primitive");
    }
    /*
     * Formatted double extraction rejects representable subnormals on some
     * libraries. Preserve each binary64 input, including single-ULP offsets.
     */
    std::string token;
    for (auto* value : {&p.x, &p.y, &p.z, &size.x, &size.y, &size.z}) {
        if (!(std::cin >> token)) {
            throw std::runtime_error("missing primitive coordinate");
        }
        const auto* end    = token.data() + token.size();
        const auto  parsed = std::from_chars(token.data(), end, *value);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(*value)) {
            throw std::runtime_error("invalid primitive coordinate");
        }
    }
    std::optional<HeldBody> body;
    if (kind == 'C' || kind == 'T') {
        const auto       bore = kind == 'T' ? size.z : 0.;
        const std::array section{
            glm::dvec2(bore, 0.),
            glm::dvec2(size.x, 0.),
            glm::dvec2(size.x, size.y),
            glm::dvec2(bore, size.y)};
        PlaneForm base{};
        base.origin_ = p;
        body         = HeldKernel::Hold(Detail::PeriodicTurn::Create(section, base));
    } else if (kind == 'S') {
        body = HeldKernel::Ball(p, size.x);
    } else if (kind == 'B') {
        body = HeldKernel::Hold(Box(size, p));
    }
    if (!body || !body->Native().Shell().IsClosedManifold()) {
        throw std::runtime_error("invalid candidate topology");
    }
    return *body;
}

/**
 * @brief Converts a contact verdict into the shared reference spelling.
 * @param result Certified predicate or refusal.
 * @return Portable status token.
 */
const char* Name(ContactVerdict result) {
    switch (result) {
    case ContactVerdict::YES:         return "yes";
    case ContactVerdict::NO:          return "no";
    case ContactVerdict::UNDECIDED:   return "undecided";
    case ContactVerdict::INVALID:     return "invalid";
    case ContactVerdict::UNSUPPORTED: return "unsupported";
    }
    throw std::runtime_error("unknown predicate");
}

/**
 * @brief Converts a depth answer into the shared reference spelling.
 * @param status Bracket or refusal.
 * @return Portable status token.
 */
const char* Name(DepthStatus status) {
    switch (status) {
    case DepthStatus::BRACKET:     return "bracket";
    case DepthStatus::UNDECIDED:   return "undecided";
    case DepthStatus::WORK_LIMIT:  return "work-limit";
    case DepthStatus::INVALID:     return "invalid";
    case DepthStatus::UNSUPPORTED: return "unsupported";
    }
    throw std::runtime_error("unknown depth status");
}

/**
 * @brief Verifies that each operation kept the original shell alive and writes its exact counts.
 * @param body Operand after the query.
 * @param shell Borrowed original shell.
 */
void Counts(const HeldBody& body, const Boundary& shell) {
    if (&body.Native().Shell() != &shell || !shell.IsClosedManifold()) {
        throw std::runtime_error("query changed its operand");
    }
    const auto counts = body.Native().Counts();
    std::cout << ' ' << counts.faces_ << ' ' << counts.edges_ << ' ' << counts.vertices_;
}

/**
 * @brief Exercises both chart layouts, reversed axes and adjacent representable dimensions.
 */
void CheckCylinders() {
    const auto verify = [](const HeldBody& a, const HeldBody& b, ContactVerdict expected) {
        const auto& x = a.Native().Shell();
        const auto& y = b.Native().Shell();
        if (a.InteriorsDisjoint(b) != expected || b.InteriorsDisjoint(a) != expected ||
            &x != &a.Native().Shell() || &y != &b.Native().Shell() || !x.IsClosedManifold() ||
            !y.IsClosedManifold()) {
            throw std::runtime_error("unsafe or asymmetric cylinder query");
        }
    };
    for (int i = 0; i < 3; ++i) {
        const glm::dmat3 axes(1.);
        const auto       n = axes[i], u = axes[(i + 1) % 3], v = axes[(i + 2) % 3];
        const PlaneForm  base{{}, u, v}, reversed{10. * n, u, -v};
        const auto       tube = HeldKernel::Hold(Tube(8., 3., 10., base)).value();
        const auto       pin  = HeldKernel::Hold(Cylinder(3., 10., reversed)).value();
        const std::array section{
            glm::dvec2(3., 0.), glm::dvec2(8., 0.), glm::dvec2(8., 10.), glm::dvec2(3., 10.)};
        const auto turned =
            HeldKernel::Hold(Detail::PeriodicTurn::Create(section, reversed)).value();
        verify(tube, pin, ContactVerdict::YES);
        verify(turned, pin, ContactVerdict::YES);
        const auto wide = HeldKernel::Hold(Cylinder(std::nextafter(3., 4.), 10., base)).value();
        verify(tube, wide, ContactVerdict::UNDECIDED);
        verify(turned, wide, ContactVerdict::UNDECIDED);
        const auto end = HeldKernel::Hold(Box({1., 1., 1.}, 10. * n)).value();
        verify(pin, end, ContactVerdict::YES);
        const auto cross = HeldKernel::Hold(Cylinder(1., 5., PlaneForm{{}, v, n})).value();
        verify(tube, cross, ContactVerdict::UNSUPPORTED);
        const auto cone = HeldKernel::Hold(Frustum(2., 3., 10., base)).value();
        verify(tube, cone, ContactVerdict::UNSUPPORTED);
    }
}

/**
 * @brief Checks refusal paths without interpreting an unavailable solver as clearance.
 */
void CheckRefusals() {
    auto       left   = HeldKernel::Hold(Box({2., 2., 2.})).value();
    const auto right  = HeldKernel::Hold(Box({2., 2., 2.}, {1., 0., 0.})).value();
    auto       budget = std::size_t{100000};
    if (left.Meets(left, 1.e-6) != ContactVerdict::YES ||
        left.InteriorsDisjoint(left) != ContactVerdict::NO ||
        left.Penetration(right, 1.e-6, budget).status_ != DepthStatus::UNSUPPORTED ||
        budget != 100000) {
        throw std::runtime_error("unavailable deep block query consumed the budget");
    }
    auto placed          = glm::dmat4(1.);
    placed[0][0]         = 2.;
    const auto ellipsoid = HeldKernel::Ball({}, 1., placed).value();
    if (ellipsoid.Meets(left, 1.e-6) != ContactVerdict::UNSUPPORTED ||
        left.InteriorsDisjoint(ellipsoid) != ContactVerdict::UNSUPPORTED ||
        left.Penetration(ellipsoid, 1.e-6, budget).status_ != DepthStatus::UNSUPPORTED ||
        budget != 100000) {
        throw std::runtime_error("unsupported contact misreported as a certified answer");
    }
    const auto retained = std::move(left);
    if (left.Meets(retained, 1.e-6) != ContactVerdict::INVALID ||
        left.InteriorsDisjoint(retained) != ContactVerdict::INVALID ||
        left.Penetration(retained, 1.e-6, budget).status_ != DepthStatus::INVALID ||
        budget != 100000) {
        throw std::runtime_error("empty snapshot accepted");
    }
}

}

/**
 * @brief Reads the same fixture stream as the Rust runner.
 * @return Zero after replaying every complete query.
 */
int main() {
    CheckRefusals();
    CheckCylinders();
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    const auto* count   = std::getenv("TS_CONTACT_REPEAT");
    const auto  repeats = count ? std::stoull(count) : 0;
    char        op;
    while (std::cin >> op) {
        std::uint64_t bits;
        std::size_t   budget;
        if (!(std::cin >> bits >> budget)) {
            throw std::runtime_error("incomplete query");
        }
        const double tol = std::bit_cast<double>(bits);
        const auto   a   = Primitive();
        const auto   b   = Primitive();
        const auto&  x   = a.Native().Shell();
        const auto&  y   = b.Native().Shell();
        ContactDepth depth{};
        if (op == 'M') {
            std::cout << Name(a.Meets(b, tol));
        } else if (op == 'I') {
            const auto expected = a.InteriorsDisjoint(b);
            if (repeats) {
                /*
                 * Both runners warm each pair once and time only the retained query.
                 * A changed verdict invalidates the timing sample.
                 */
                const auto begin = std::chrono::steady_clock::now();
                for (std::size_t i = 0; i < repeats; ++i) {
                    if (a.InteriorsDisjoint(b) != expected) {
                        throw std::runtime_error("contact changed during timing");
                    }
                }
                const auto elapsed = std::chrono::steady_clock::now() - begin;
                std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()
                          << '\n';
            }
            std::cout << Name(expected);
        } else if (op == 'P') {
            depth = a.Penetration(b, tol, budget);
            std::cout << Name(depth.status_);
        } else {
            throw std::runtime_error("invalid query");
        }
        std::cout << ' ' << budget << ' ' << std::bit_cast<std::uint64_t>(depth.lower_) << ' '
                  << std::bit_cast<std::uint64_t>(depth.upper_);
        Counts(a, x);
        Counts(b, y);
        std::cout << '\n';
    }
    return 0;
}
