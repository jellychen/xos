/**
 * @file voxel-corpus.cc
 * @brief Samples narrow bands, level-set filters and boolean operations on 144 fixtures.
 */

#include <voxels/initialize.h>
#include <voxels/voxels-builder.h>
#include <voxels/build-mesh.h>
#include <voxels/csg.h>

#include <cstdio>
#include <algorithm>
#include <tuple>
#include <vector>

#include <glm/glm.hpp>
using namespace XOS::TS;

/**
 * @brief Writer for regression tests.
 */
struct Writer final : VoxelsMeshAdapter {
    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Total polygon count and the number of triangular faces.
     */
    int count_ = 0, triangles_ = 0;

    /**
     * @brief Accumulated signed volume in cubic model units.
     */
    double volume_ = 0;

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void NewVertex(float x, float y, float z) override {
        points_.emplace_back(x, y, z);
    }

    /**
     * @brief Computes the signed tetrahedral volume relative to the origin.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     * @return Signed contribution in cubic model units.
     */
    double SignedVolume(int a, int b, int c) {
        return glm::dot(points_[a], glm::cross(points_[b], points_[c])) / 6.;
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     */
    void NewFace(int a, int b, int c) override {
        volume_ += SignedVolume(a, b, c);
        count_++;
        triangles_++;
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     * @param d Fourth corner in boundary order.
     */
    void NewFace(int a, int b, int c, int d) override {
        volume_ += SignedVolume(a, b, c) + SignedVolume(a, c, d);
        count_++;
    }

    /**
     * @brief Writes deterministic counts, volume and vertex coordinates to standard output.
     */
    void Report() {
        std::sort(points_.begin(), points_.end(), [](auto a, auto b) {
            return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
        });
        printf("%zu %d %d %.10g", points_.size(), count_, triangles_, volume_);
        for (size_t i = 0; i < points_.size(); i++) {
            auto p = points_[i];
            printf(" %.9g,%.9g,%.9g", p.x, p.y, p.z);
        }
        puts("");
    }
};

/**
 * @brief Builds a cube or tetrahedron distance grid for one voxel regression.
 * @param dim Dim.
 * @param dx Step along the X axis.
 * @param band Half-width of the narrow band in voxels.
 * @param tetra Flag controlling tetra.
 * @param origin Origin in model coordinates.
 * @return Owned narrow-band level set for the requested input.
 */
Voxels MakeGrid(float dim, float dx, float band, bool tetra = false, float origin = 0) {
    VoxelsBuilder b;
    if (!tetra) {
        for (int i = 0; i < 8; i++) {
            b.AddVertex((i & 1 ? dim : -dim) + origin, (i & 2 ? dim : -dim), (i & 4 ? dim : -dim));
        }
        b.AddFace(0, 2, 3, 1);
        b.AddFace(4, 5, 7, 6);
        b.AddFace(0, 4, 6, 2);
        b.AddFace(1, 3, 7, 5);
        b.AddFace(0, 1, 5, 4);
        b.AddFace(2, 6, 7, 3);
    } else {
        b.AddVertex(0, 0, 0);
        b.AddVertex(dim, 0, 0);
        b.AddVertex(0, dim, 0);
        b.AddVertex(0, 0, dim);
        b.AddFace(0, 2, 1);
        b.AddFace(0, 1, 3);
        b.AddFace(1, 2, 3);
        b.AddFace(0, 3, 2);
    }

    return b.Build(dx, band);
}

/**
 * @brief Writes deterministic voxel cases for comparison with the reference data.
 * @return Zero when the checks complete successfully.
 */
int main() {
    InitializeVoxelContext();
    for (bool tetra : {false, true}) {
        for (float dim : {1.f, 0.94f}) {
            for (float step : {0.25f, 0.125f}) {
                for (float band : {3.f, 1.f}) {
                    auto g = MakeGrid(dim, step, band, tetra);
                    auto h = MakeGrid(dim * 0.64f, step, band, false, 0.65f);
                    for (int op = 0; op < 9; ++op) {
                        auto   v   = g.DeepClone();
                        double iso = 0;
                        if (op == 1) {
                            iso = 0.05;
                        }
                        if (op == 2) {
                            iso = -0.05;
                        }
                        if (op == 3) {
                            v.Offset(0.08f);
                        }
                        if (op == 4) {
                            v.Offset(-0.08f);
                        }
                        if (op == 5) {
                            v.Laplacian();
                        }
                        if (op == 6) {
                            VoxelsCSGBoolean::Union(&g, &h, &v);
                        }
                        if (op == 7) {
                            VoxelsCSGBoolean::Intersection(&g, &h, &v);
                        }
                        if (op == 8) {
                            VoxelsCSGBoolean::Difference(&g, &h, &v);
                        }
                        Writer w;
                        VoxelsBuildMesh::Build(&v, &w, iso);
                        printf("%d %g %g %g %d ", tetra, dim, step, band, op);
                        w.Report();
                    }
                }
            }
        }
    }
}
