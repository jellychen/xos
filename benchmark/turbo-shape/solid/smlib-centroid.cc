/**
 * @file smlib-centroid.cc
 * @brief Calls the original SMLib face integration with the SM_API centroid flags.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmBSplineCurve.h>
#include <SmPlane.h>
#include <SmFace.h>
#include <SmPrimitiveCreation.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string_view>

namespace {

/**
 * @brief Serializes oriented UV splines without modifying the primitive or its surfaces.
 * @param face Oriented planar face.
 * @param box Original integration box.
 * @return True if all homogeneous control points were readable.
 */
bool Export(SmFace& face, const SmExtent3d& box) {
    const auto* plane = dynamic_cast<const SmPlane*>(face.GetSurface());
    if (!plane) {
        return false;
    }
    const auto& frame = plane->GetPosition();
    const auto  scale = plane->GetUVScale();
    const auto  xyz   = [](auto point) {
        std::cout << point.x << ' ' << point.y << ' ' << point.z << ' ';
    };
    xyz(frame.GetOriginRef());
    xyz(frame.GetXAxisRef());
    xyz(frame.GetYAxisRef());
    std::cout << scale.x << ' ' << scale.y << ' ';
    xyz(box.GetMin());
    xyz(box.GetMax());
    SmTArray<ULONG>               loops;
    SmTArray<SmBSplineCurve*>     curves;
    SmObjsDelete<SmBSplineCurve*> cleanup(&curves);
    if (face.CreateOrientedTrimBoundary(*face.GetContext(), TRUE, TRUE, loops, curves) !=
        SM_SUCCESS) {
        return false;
    }
    std::cout << face.GetUVDomain().GetMin().y << ' ' << curves.GetSize();
    for (unsigned i = 0; i < curves.GetSize(); ++i) {
        const auto*      curve = curves[i];
        SmTArray<double> knots;
        if (curve->GetKnotsAll(knots) != SM_SUCCESS) {
            return false;
        }
        const auto n = curve->GetNumberControlPoints();
        if (knots.GetSize() != n + curve->GetDegree() + 1) {
            return false;
        }
        std::cout << ' ' << curve->GetDegree() << ' ' << n << ' ' << bool(curve->IsRational());
        for (unsigned j = 0; j < knots.GetSize(); ++j) {
            std::cout << ' ' << knots[j];
        }
        for (unsigned j = 0; j < n; ++j) {
            SmPoint3d p;
            double    w;
            if (curve->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, j, p, w) != SM_SUCCESS) {
                return false;
            }
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << w;
        }
    }
    std::cout << '\n';
    return true;
}

}

/**
 * @brief Emits the area and centroid of the lower cap or all planar faces.
 * @param argc Number of command-line arguments.
 * @param argv UV export or all-plane comparison mode.
 * @return Nonzero for a failed primitive, missing face or failed property integration.
 */
int main(int argc, char** argv) {
    const auto mode   = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
    const bool caps   = mode == "--cap-uv";
    const bool planes = mode == "--planes" || caps;
    SmContext  context;
    std::cout << std::setprecision(17);
    unsigned kind;
    double   x, y, z, w, h, depth;
    while (std::cin >> kind >> x >> y >> z >> w >> h >> depth) {
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     create(body->GetInfiniteRegion());
        double                  ux = 1., uy = 0., uz = 0., vx = 0., vy = 1., vz = 0.;
        if (kind == 5 || kind == 6) {
            if (!(std::cin >> ux >> uy >> uz >> vx >> vy >> vz)) {
                return 6;
            }
            kind -= 4;
        }
        const SmAxis2Placement frame(x, y, z, ux, uy, uz, vx, vy, vz);
        const auto             status = kind == 0   ? create.CreateBox(w, h, depth, frame)
                                        : kind == 1 ? create.CreateCylinder(depth, w, frame)
                                                    : create.CreateCone(depth, w, h, 0., 360., frame);
        if (status != SM_SUCCESS) {
            return 1;
        }
        SmTArray<SmFace*> faces;
        body->GetFaces(faces);
        unsigned found = 0;
        for (unsigned i = 0; i < faces.GetSize(); ++i) {
            SmExtent3d box;
            if (faces[i]->CalculateBoundingBox(box) != SM_SUCCESS) {
                return 2;
            }
            if (mode == "--box-uv") {
                if (kind != 0 || !Export(*faces[i], box)) {
                    return 5;
                }
                ++found;
                continue;
            }
            const auto origin = box.GetMid();
            const auto size   = box.GetSize();
            if (planes) {
                const auto* plane = dynamic_cast<const SmPlane*>(faces[i]->GetSurface());
                if (!plane) {
                    continue;
                }
                const auto normal = plane->GetPosition().GetZAxis();
                std::cout << normal.x << ' ' << normal.y << ' ' << normal.z << ' ';
            } else if (std::abs(origin.z - z) > .1 * depth || size.z > .1 * depth) {
                continue;
            }
            const double         side = std::max({size.x, size.y, size.z});
            double               area, volume;
            SmTArray<SmVector3d> moments;
            if (faces[i]->ComputePreciseProperties(
                    SM_OT_SAME,
                    1.e-8,
                    origin,
                    side * side / 100.,
                    0.,
                    area,
                    volume,
                    moments,
                    SM_PPF_AREA | SM_PPF_AREA_FIRST_MOMENTS) != SM_SUCCESS ||
                std::abs(area) < 1.e-12) {
                return 3;
            }
            const auto center = origin + moments[0] / area;
            std::cout << std::abs(area) << ' ' << center.x << ' ' << center.y << ' ' << center.z
                      << '\n';
            if ((caps || mode == "--uv") && !Export(*faces[i], box)) {
                return 5;
            }
            ++found;
        }
        if (found != ((planes || mode == "--box-uv") ? (kind == 0 ? 6u : 2u) : 1u)) {
            return 4;
        }
    }
    return !std::cin.eof() || !std::cout.flush();
}
