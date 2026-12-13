/**
 * @file feather.cc
 * @brief Builds a one-pixel coverage ramp around winding interiors.
 */

#include "feather.h"
#include "feather-triangulator.h"
#include "feather-band.h"
#include "../../geometry/boolean/convert.h"
#include "../../geometry/rasterize.h"
#include "../../geometry/region-runs.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Build a shared vector ramp where independent half-pixel offsets would overlap.
 * @param stream Borrowed triangle destination and device mapping.
 * @param path Device-space contour after clipping.
 * @param rule Resolved winding convention.
 * @param tolerance Curve flatness in pixels.
 * @param bounds Visible half-open device rectangle.
 * @param smooth Integrate the winding intervals for antialiasing.
 * @param opacity Paint opacity to combine with coverage before source scaling.
 * @param workspace Renderer-owned storage borrowed exclusively for this sweep.
 * @param region Optional disjoint integer bands restricting the visible mesh.
 * @param dx Horizontal displacement of region coordinates into the active attachment.
 * @param dy Vertical displacement of region coordinates into the active attachment.
 * @throws std::bad_alloc On scan or triangle stream allocation failure.
 */
void AppendJoinedFeather(
    const TriangleStream&               stream,
    const Path&                         path,
    FillRule                            rule,
    double                              tolerance,
    PixelRect                           bounds,
    bool                                smooth,
    unsigned                            opacity,
    Picasso::Detail::CoverageWorkspace& workspace,
    const Region*                       region,
    int                                 dx,
    int                                 dy) {
    if (region) {
        /*
         * A canonical band is aligned to pixel edges. Intersect each coverage
         * interval once without introducing new curve endpoints or winding ties.
         */
        FeatherBand band(stream, opacity);
        /**
         * @brief Trim one constant-weight interval to the visible region.
         * @details The half-open run is in device coordinates. Its coverage
         * is the weight shared by all vertices on this plateau.
         */
        auto trim = [&](PixelRect run, unsigned coverage) {
            Picasso::Detail::VisitRegionRuns(*region, dx, dy, run, nullptr, [&](PixelRect r) {
                FeatherBand::Append(&band, r, coverage);
            });
        };
        Picasso::Detail::RasterizePath(
            path,
            bounds,
            rule,
            smooth ? Antialias::GRAY : Antialias::NONE,
            tolerance,
            &trim,
            [](void* context, PixelRect run, unsigned coverage) {
                (*static_cast<decltype(trim)*>(context))(run, coverage);
            },
            nullptr,
            &workspace);
        band.Finish();
        return;
    }
    if (!smooth) {
        /*
         * Binary winding spans already resolve half-pixel ties. One opaque
         * strip covers each interval without introducing a second edge bias.
         */
        auto emit = [&](PixelRect r) {
            const double left = r.left_, top = r.top_, bottom = r.bottom_, right = r.right_;
            stream.Emit(
                {left, top}, {right, top}, {left, bottom}, {right, bottom}, opacity * 0x01010101u);
        };
        Picasso::Detail::RasterizePath(
            path,
            bounds,
            rule,
            Antialias::NONE,
            tolerance,
            &emit,
            [](void* data, PixelRect r, unsigned) { (*static_cast<decltype(emit)*>(data))(r); },
            nullptr,
            &workspace);
        return;
    }
    FeatherBand band(stream, opacity);
    Picasso::Detail::RasterizePath(
        path,
        bounds,
        rule,
        Antialias::GRAY,
        tolerance,
        &band,
        FeatherBand::Append,
        nullptr,
        &workspace);
    band.Finish();
}

/**
 * @brief Integrate fractional edges without allocating a path.
 * @param output Painter-ordered strips.
 * @param bounds Rectangle in device pixels.
 * @param width Physical width.
 * @param height Physical height.
 * @param color Premultiplied ARGB.
 * @param opacity Paint opacity in units of 1/255.
 * @throws std::bad_alloc On stream growth failure.
 */
void AppendRectangle(
    std::vector<Instance>& output,
    Picasso::Rect          bounds,
    int                    width,
    int                    height,
    std::uint32_t          color,
    unsigned               opacity) {
    TriangleStream runs{output, 2.0 / width, -2.0 / height, color};
    FeatherBand    band(runs, opacity);
    Picasso::Detail::RasterizeRectangle(
        bounds, {0, 0, width, height}, Picasso::Antialias::GRAY, &band, FeatherBand::Append);
    band.Finish();
}

/**
 * @brief Triangulate the selected interior in device space with optional vertex coverage.
 * @param stream Painter-ordered triangle output and device mapping.
 * @param path Device contours after clipping.
 * @param rule Interior winding convention.
 * @param tolerance Maximum subdivision error in device pixels.
 * @param smooth Whether to generate paired half-pixel offset boundaries.
 * @return Number of emitted vertices, or zero for empty geometry.
 * @throws std::bad_alloc On arena or stream growth failure.
 * @throws std::invalid_argument On invalid subdivision tolerance.
 * @throws std::length_error On tessellation failure or excessive geometry.
 */
int AppendTriangles(
    const TriangleStream& stream,
    const Path&           path,
    FillRule              rule,
    double                tolerance,
    bool                  smooth) {
    if (!std::isfinite(tolerance) || tolerance < 1.0 / 65536.0) {
        throw std::invalid_argument("Invalid device curve tolerance");
    }
    /*
     * Convert each control once to the same binary32 coordinates used by the sweep.
     * Picasso has no inverse path verb. Clipping is resolved before triangulation.
     *
     * Borrow only idle storage. A nested invocation gets a separate workspace, and an
     * exception destroys the partial graph instead of retaining stale links.
     */
    thread_local std::unique_ptr<Mesh::Workspace> idle;
    auto                                          workspace = std::move(idle);
    if (!workspace) {
        workspace = std::make_unique<Mesh::Workspace>();
    }
    auto& input = workspace->input_;
    Picasso::Detail::Boolean::ConvertInto(path, rule, input);
    const Mesh::FloatRect clip{};
    bool                  linear = false;
    const auto            count  = smooth ? Mesh::FeatherTriangulator::PathToAATriangles(
                                    *workspace, input, float(tolerance), clip, stream)
                                          : Mesh::Triangulator::PathToTriangles(
                                    *workspace, input, float(tolerance), clip, stream, &linear);
    if (count < 0) {
        throw std::length_error("Device path could not be triangulated");
    }
    workspace->Reset();
    idle = std::move(workspace);
    return count;
}

}
