/**
 * @file lip-smlib.cc
 * @brief Constructs the same two rings with unmodified NVIDIA primitives and Boolean operations.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmMerge.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <iomanip>
#include <iostream>
#include <memory>

namespace {
using Stock = std::unique_ptr<SmBrep>;

/**
 * @brief Creates a circular annulus or the difference of two concentric square blocks.
 * @param context Original allocator.
 * @param round Use a cylindrical primitive.
 * @param z Bottom height.
 * @param outer Exterior radius or half width.
 * @param inner Interior radius or half width.
 * @param height Axial span.
 * @return Native closed ring or an empty result.
 */
Stock Ring(SmContext& context, bool round, double z, double outer, double inner, double height) {
    Stock               stock(new (context) SmBrep());
    SmPrimitiveCreation make(stock->GetInfiniteRegion());
    Stock               tool(new (context) SmBrep());
    SmPrimitiveCreation cut(tool->GetInfiniteRegion());
    const auto solid = [&](SmPrimitiveCreation& builder, double radius, double start, double span) {
        const auto             base = round ? 0. : -radius;
        const SmAxis2Placement frame(base, base, start, 1., 0., 0., 0., 1., 0.);
        return round ? builder.CreateCylinder(span, radius, frame)
                     : builder.CreateBox(radius * 2., radius * 2., span, frame);
    };
    if (solid(make, outer, z, height) != SM_SUCCESS ||
        solid(cut, inner, z - 1., height + 2.) != SM_SUCCESS) {
        return {};
    }
    SmMerge merge(context, stock.get(), tool.release());
    SmBrep* result = nullptr;
    if (merge.ManifoldBoolean(SM_BO_DIFFERENCE, result) != SM_SUCCESS || result != stock.get()) {
        return {};
    }
    if (!stock->IsManifoldSolid()) {
        return {};
    }
    return stock;
}

/**
 * @brief Joins two native operands and measures the returned B-rep as constructed.
 * @param context Native allocator.
 * @param stock Lower or upper tube.
 * @param lip Separate band touching its selected cap.
 */
void Measure(SmContext& context, Stock stock, Stock lip) {
    if (!stock || !lip) {
        std::cout << "stock";
        return;
    }
    SmMerge    merge(context, stock.get(), lip.release());
    SmBrep*    result = nullptr;
    const auto status = merge.ManifoldBoolean(SM_BO_UNION, result);
    if (status != SM_SUCCESS || result != stock.get()) {
        std::cout << "refused " << status;
        return;
    }
    if (!stock->IsManifoldSolid()) {
        std::cout << "open";
        return;
    }
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmFace*>   faces;
    stock->GetVertices(vertices);
    stock->GetEdges(edges);
    stock->GetFaces(faces);
    SmTArray<SmVector3d> moments;
    double               area, volume, mass;
    if (stock->ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
        SM_SUCCESS) {
        std::cout << "properties";
        return;
    }
    std::cout << "closed " << vertices.GetSize() << ' ' << edges.GetSize() << ' ' << faces.GetSize()
              << ' ' << area << ' ' << volume;
}
}

/**
 * @brief Reads the same cases as the lip comparison executable.
 * @return Zero after all inputs were consumed.
 */
int main() {
    SmContext context;
    std::cout << std::setprecision(17);
    unsigned id;
    bool     round, outside, bottom;
    double   radius, gap, height, width, rise;
    while (std::cin >> id >> round >> outside >> bottom >> radius >> gap >> height >> width >>
           rise) {
        const auto edge = radius - gap;
        auto       base = Ring(context, round, 0., radius, edge, height);
        auto       lip  = Ring(
            context,
            round,
            bottom ? -rise : height,
            outside ? radius : edge + width,
            outside ? radius - width : edge,
            rise);
        std::cout << id << ' ';
        Measure(context, std::move(base), std::move(lip));
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
