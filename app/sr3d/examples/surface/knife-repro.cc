// SOLID-007. Two planar patches share a quadratic edge on the top of a 40 mm box.
#include "solid/topo/body.h"
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

using namespace XOS::TS::Solid;

int main() {
    std::vector<glm::dvec3> points = {
        {-20, -20, -20}, {20, -20, -20}, {20, 20, -20}, {-20, 20, -20},
        {-20, -20, 20},  {20, -20, 20},  {20, 20, 20},  {-20, 20, 20},
        {-20, 0, 20},    {20, 0, 20}
    };
    std::vector<PlanarFace> rings = {
        {{0, 3, 2, 1}}, {{0, 1, 5, 4}}, {{1, 2, 6, 9, 5}}, {{2, 3, 7, 6}},
        {{3, 0, 4, 8, 7}}, {{4, 5, 9, 8}}, {{8, 9, 6, 7}}
    };
    auto stock = Body::FromFaces(points, rings);
    if (!stock) return 2;
    std::vector<TrimmedFace> faces;
    for (size_t i = 0; i < rings.size(); ++i) {
        auto& f = faces.emplace_back();
        f.surface_ = Surface::Plane(stock.Shell().faces_[i].plane_);
        f.outer_ = rings[i].outer_;
    }
    auto valid = [](const Body& body) {
        return body && body.Counts().faces_ == 7 && body.Shell().IsClosedManifold() &&
               std::abs(body.Volume() - 64000.) < 1.e-6 && std::abs(body.Area() - 9600.) < 1.e-6;
    };
    if (!valid(Body::FromPatches(points, faces))) return 2;
    bool pass = true;
    for (double y : {0., 4., 12., -12., 30., -30., 39., -39., 40., -40., 50., -50.}) {
        auto arc = Curve::FromEuclidean(
            *Basis::Uniform(2), {{-20, 0, 20, 1}, {0, y, 20, 1}, {20, 0, 20, 1}});
        auto r = Body::FromPatches(points, faces, std::array{CurveEdge{{8, 9}, *arc}});
        std::cout << y << " status=" << int(r.Status()) << " volume=" << r.Volume()
                  << " area=" << r.Area() << '\n';
        pass &= std::abs(y) >= 40. ? !r : valid(r);
    }
    return pass ? 0 : 1;
}
