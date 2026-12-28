/**
 * @file skin-example.cc
 * @brief Exports a continuous diamond lattice using the public Skin and Soup interfaces.
 */

#include "skin/skin.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <numbers>
#include <string>

namespace {

using namespace XOS::TS;

/**
 * @brief Number of crossings around the major circumference.
 */
constexpr unsigned kColumns = 16;

/**
 * @brief Even row count so staggered joints meet across the minor seam.
 */
constexpr unsigned kRows = 8;

/**
 * @brief Places a node on a three-lobed ring with a rotating elliptical cross section.
 * @param graph Destination skeleton.
 * @param column Fractional column in the staggered lattice.
 * @param row Fractional row around the cross section.
 * @param radius Local half width.
 * @return Index of the new section.
 */
uint32_t Place(Skin::Graph& graph, double column, double row, double radius) {
    /*
     * Rotate the ellipse by one and a half turns. Compensate its phase so that
     * both parameters are exactly periodic and seam vertices can share indices.
     */
    const double u    = 2 * std::numbers::pi * column / kColumns;
    const double spin = 1.5 * u;
    const double v    = 2 * std::numbers::pi * row / kRows - spin;
    const double x = 1.38 * std::cos(v), y = 0.95 * std::sin(v);
    const double distance = 3.6 + 0.29 * std::cos(3 * u) + x * std::cos(spin) - y * std::sin(spin);
    const double height   = 0.48 * std::sin(3 * u) + x * std::sin(spin) + y * std::cos(spin);
    return graph.Add({distance * std::cos(u), distance * std::sin(u), height}, radius);
}

/**
 * @brief Joins intersecting diagonal runs at common four-way nodes on both periodic seams.
 * @param width Half width at junctions in model units.
 * @return One connected closed skeleton.
 */
Skin::Graph Weave(double width) {
    /*
     * Allocate crossings before edge midpoints to obtain a rectangular index layout.
     */
    Skin::Graph graph;
    graph.nodes_.reserve(3 * kRows * kColumns);
    graph.edges_.reserve(4 * kRows * kColumns);
    for (unsigned row = 0; row < kRows; ++row) {
        for (unsigned col = 0; col < kColumns; ++col) {
            Place(graph, col + 0.5 * (row % 2), row, width);
        }
    }
    for (unsigned row = 0; row < kRows; ++row) {
        for (unsigned col = 0; col < kColumns; ++col) {
            /*
             * Both diagonals advance to the next row. The inserted midpoint
             * follows the torus surface and tapers each span away from the joint.
             */
            const unsigned start = row * kColumns + col;
            for (unsigned side = 0; side < 2; ++side) {
                const auto   next   = (col + kColumns + row % 2 + side - 1) % kColumns;
                const auto   end    = ((row + 1) % kRows) * kColumns + next;
                const double center = col + 0.5 * (row % 2) + 0.5 * side - 0.25;
                const auto   mid    = Place(graph, center, row + 0.5, width * 0.72);
                graph.Connect(start, mid);
                graph.Connect(mid, end);
            }
        }
    }
    return graph;
}

}

/**
 * @brief Exports the widest directly stitched candidate and checks the OBJ round trip.
 * @param argc Argument count including the executable.
 * @param argv Destination OBJ file path.
 * @return Zero for a closed, unchanged mesh after reimport.
 */
int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: ts-skin-example output.obj\n");
        return 1;
    }

    /*
     * Never substitute a sampled reconstruction for the original edge flow.
     */
    const std::filesystem::path path(argv[1]);
    for (double width : {0.105, 0.095, 0.085, 0.075, 0.065, 0.055}) {
        const auto   graph = Weave(width);
        Skin::Status status;
        auto         mesh = Skin::Build(graph, {.max_samples_ = 0, .max_bands_ = 2}, &status);
        if (!mesh || status != Skin::Status::CAGE) {
            continue;
        }

        /*
         * Check actual on-disk connectivity and float coordinates after decoding.
         */
        std::string error;
        if (!SoupIO::SaveFile(*mesh, path, SoupFormat::OBJ, &error)) {
            std::fprintf(stderr, "Save failed: %s\n", error.c_str());
            return 2;
        }
        const auto copy = SoupIO::LoadFile(path, {}, &error);
        if (!copy || !copy->IsManifoldSurface(true) ||
            !std::ranges::equal(mesh->Vertices().View(), copy->Vertices().View()) ||
            !std::ranges::equal(
                mesh->FacesVerticesCount().View(), copy->FacesVerticesCount().View()) ||
            !std::ranges::equal(mesh->FacesIndices().View(), copy->FacesIndices().View())) {
            std::fprintf(stderr, "OBJ round trip failed: %s\n", error.c_str());
            return 3;
        }
        const auto sizes = copy->FacesVerticesCount().View();
        std::printf(
            "width %.3f nodes %zu edges %zu cycles %zu vertices %zu faces %zu quads %zu\n",
            width,
            graph.nodes_.size(),
            graph.edges_.size(),
            graph.edges_.size() + 1 - graph.nodes_.size(),
            copy->Vertices().Count(),
            sizes.size(),
            size_t(std::ranges::count(sizes, 4u)));
        return 0;
    }
    std::fprintf(stderr, "No valid direct cage\n");
    return 4;
}
