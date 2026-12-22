/**
 * @file solid-section-box-compare.cc
 * @brief Reports the exact plane section endpoints of independent SMLib boxes.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmCurve.h>
#include <SmPrimitiveCreation.h>

#include <iomanip>
#include <iostream>
#include <memory>

/**
 * @brief Reads boxes and section frames and projects every section endpoint.
 * @return Zero after all native intersections succeeded.
 */
int main() {
    std::cout << std::setprecision(17);
    SmPoint3d  low, origin;
    SmVector3d size, x, y;
    const auto read = [](auto& p) { return bool(std::cin >> p.x >> p.y >> p.z); };
    while (read(low)) {
        if (!read(size) || !read(origin) || !read(x) || !read(y)) {
            return 2;
        }
        SmContext               context;
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     create(body->GetInfiniteRegion());
        SmAxis2Placement        place(low.x, low.y, low.z, 1., 0., 0., 0., 1., 0.);
        auto                    normal = x * y;
        SmTArray<SmCurve*>      curves;
        if (create.CreateBox(size.x, size.y, size.z, place) != SM_SUCCESS ||
            !body->IsManifoldSolid() || normal.Unitize() != SM_SUCCESS ||
            body->CreatePlanarSectionCurves(
                context, origin, normal, nullptr, nullptr, &curves, nullptr, nullptr) !=
                SM_SUCCESS) {
            return 3;
        }
        SmObjsDelete<SmCurve*> cleanup(&curves);
        std::cout << curves.GetSize();
        for (unsigned i = 0; i < curves.GetSize(); ++i) {
            SmPoint3d a, b;
            curves[i]->GetEnds(a, b);
            for (const auto& p : {a, b}) {
                const SmVector3d v(p.x - origin.x, p.y - origin.y, p.z - origin.z);
                std::cout << ' ' << v.Dot(x) << ' ' << v.Dot(y);
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 4;
}

#endif
