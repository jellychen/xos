/**
 * @file solid-piece-compare.cc
 * @brief Exports internal points of box faces in a common world order.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmFace.h>
#include <SmPrimitiveCreation.h>
#else
#include <solid/solid.h>
#endif

#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>

/**
 * @brief Generates identical dyadic and non-dyadic dimensions for both kernels.
 * @return Nonzero if a box or a witness could not be constructed.
 */
int main() {
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#else
    using namespace XOS::TS::Solid;
#endif
    std::cout << std::setprecision(17);
    std::mt19937 random(20261218);
    for (unsigned i = 0; i < 2048; ++i) {
        const auto dimension = [&] {
            return 1. + (i < 1024 ? (random() % 8192) / 64. : random() / 33554431.);
        };
        const double                         a = dimension(), b = dimension(), c = dimension();
        std::array<std::array<double, 3>, 6> points;
#ifdef TS_REFERENCE_SMLIB
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     create(body->GetInfiniteRegion());
        create.CreateBox(a, b, c, SmAxis2Placement());
        SmTArray<SmFace*> faces;
        body->GetFaces(faces);
        if (faces.GetSize() != 6) {
            return 1;
        }
        for (unsigned j = 0; j < 6; ++j) {
            SmPoint3d p;
            if (faces[j]->CalculateAnInternalPoint(p) != SM_SUCCESS) {
                return 2;
            }
            points[j] = {p.x, p.y, p.z};
        }
#else
        const BodyQuery query(Box({a, b, c}));
        for (unsigned j = 0; j < 6; ++j) {
            const auto p = query.FaceInternalPoint(j);
            if (!p) {
                return 2;
            }
            points[j] = {p->x, p->y, p->z};
        }
#endif
        std::sort(points.begin(), points.end());
        for (const auto& p : points) {
            std::cout << i << ' ' << p[0] << ' ' << p[1] << ' ' << p[2] << '\n';
        }
    }
}
