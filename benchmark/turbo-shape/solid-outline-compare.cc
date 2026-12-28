/**
 * @file solid-outline-compare.cc
 * @brief Replays view-dependent intervals on immutable boundary snapshots.
 */

#include <solid/solid.h>

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Checks refusal and visibility semantics on an axis-aligned box.
 * @return True after all independent checks succeed.
 */
bool Boundaries() {
    const BodyQuery q(Box({1., 2., 3.}));
    const Point     z{0., 0., 1.};
    if (BodyQuery(Body{}).OutlineStretches(z, 1.) || q.OutlineStretches({}, 1.) ||
        q.OutlineStretches(z * 2., 1.) || q.OutlineStretches(z, 0.) ||
        q.OutlineStretches(z, std::numeric_limits<double>::infinity())) {
        return false;
    }
    const Point y{0., 1., 0.};
    for (const auto& body : {Cylinder(2., 4.), Frustum(2., 3., 4.)}) {
        const auto side = BodyQuery(body).OutlineStretches(y, 9.);
        if (!side || side->size() != 2) {
            return false;
        }
        for (const auto& part : *side) {
            if (part.ends_[0].z != part.ends_[1].z) {
                return false;
            }
        }
    }
    const auto ball = BodyQuery(Ball({}, 2.)).OutlineStretches(y, 4.);
    if (!ball || !ball->empty()) {
        return false;
    }
    const auto top     = q.OutlineStretches(z, 3.);
    const auto oblique = q.OutlineStretches(glm::normalize(Point(1.)), 3.);
    if (!top || top->size() != 4 || !oblique || oblique->size() != 6) {
        return false;
    }
    for (const auto& s : *top) {
        if (!s.whole_ || s.ends_[0].z != 3. || s.ends_[1].z != 3.) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Writes a point in world coordinates.
 * @param p Position of one interval endpoint.
 */
void Write(Point p) {
    std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
}
}

/**
 * @brief Runs each supplied box, cylinder and frustum view.
 * @return Zero on success including documented refusals.
 */
int main() {
    if (!Boundaries()) {
        return 1;
    }
    std::cout << std::setprecision(17);
    unsigned kind;
    double   a, b, h;
    Point    p, view;
    while (std::cin >> kind) {
        if (!(std::cin >> p.x >> p.y >> p.z >> a >> b >> h >> view.x >> view.y >> view.z)) {
            return 2;
        }
        const PlaneForm frame{
            p, {1., 0., 0.},
             {0., 1., 0.}
        };
        const auto body = kind == 0   ? Box({a, b, h}, p)
                          : kind == 1 ? Cylinder(a, h, frame)
                                      : Frustum(a, b, h, frame);
        if (!body || !body.Check() || !body.Shell().IsClosedManifold()) {
            return 3;
        }
        const BodyQuery q(body);
        const auto      parts = q.OutlineStretches(view, a + b + h);
        if (!parts) {
            std::cout << "-1\n";
            continue;
        }
        std::cout << parts->size();
        for (const auto& part : *parts) {
            const auto interval = q.EdgeInterval(part.edge_);
            if (!interval || part.range_.x < interval->x || part.range_.y > interval->y ||
                part.range_.x > part.range_.y || part.whole_ != (*interval == part.range_)) {
                return 4;
            }
            std::cout << ' ' << part.edge_ << ' ' << part.whole_ << ' ' << part.range_.x << ' '
                      << part.range_.y;
            for (unsigned i = 0; i < 2; ++i) {
                const auto hit = q.EdgeAt(part.edge_, part.range_[i]);
                if (!hit || hit->first != part.ends_[i]) {
                    return 5;
                }
                Write(hit->first);
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 6;
}
