/**
 * @file mesh-3d-test.cc
 * @brief Regression coverage for mesh 3d.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include <base/math/mesh-3d.h>

#include <cassert>
#include <initializer_list>
#include <numeric>
#include <utility>

namespace {

/**
 * @brief Creates the mesh.
 * @param vertexCount Vertex count.
 * @param indices Ordered index buffer.
 * @return Computed mesh3D.
 */
XOS::TS::Math::Mesh3D MakeMesh(std::size_t vertexCount, std::initializer_list<uint32_t> indices) {
    XOS::TS::Math::Mesh3D mesh;
    mesh.vertices_.resize(vertexCount);
    mesh.indices_.assign(indices);
    return mesh;
}

/**
 * @brief Checks valid topology.
 */
void TestValidTopology() {
    const auto openTriangle = MakeMesh(3, {0, 1, 2});
    assert(openTriangle.IsManifold());

    const auto tetrahedron = MakeMesh(4, {0, 2, 1, 0, 1, 3, 1, 2, 3, 2, 0, 3});
    assert(tetrahedron.IsManifold());
}

/**
 * @brief Checks tip to tip topology.
 */
void TestTipToTipTopology() {
    const auto mesh = MakeMesh(
        7,
        {
            0, 2, 1, 0, 1, 3, 1, 2, 3, 2, 0, 3, 0, 5, 4, 0, 4, 6, 4, 5, 6, 5, 0, 6,
        });
    assert(mesh.IsManifold());
}

/**
 * @brief Checks invalid triangles.
 */
void TestInvalidTriangles() {
    assert(!XOS::TS::Math::Mesh3D{}.IsManifold());
    assert(!MakeMesh(3, {0, 1}).IsManifold());
    assert(!MakeMesh(3, {0, 1, 3}).IsManifold());
    assert(!MakeMesh(3, {0, 1, 1}).IsManifold());
}

/**
 * @brief Checks non manifold edge.
 */
void TestNonManifoldEdge() {
    const auto mesh = MakeMesh(5, {0, 1, 2, 1, 0, 3, 0, 1, 4});
    assert(!mesh.IsManifold());
}

/**
 * @brief Checks large topology.
 */
void TestLargeTopology() {
    XOS::TS::Math::Mesh3D mesh;
    mesh.vertices_.resize(4500);
    mesh.indices_.resize(4500);
    std::iota(mesh.indices_.begin(), mesh.indices_.end(), 0u);
    assert(mesh.IsManifold());
}

/**
 * @brief Checks opacity ownership.
 */
void TestOpacityOwnership() {
    auto mesh = MakeMesh(3, {0, 1, 2});
    assert(mesh.opacities_.empty());
    mesh.opacities_   = {0.0f, 0.25f, 1.0f};
    const auto uid    = mesh.GetUID();
    auto       copied = mesh;
    assert(copied.GetUID() != uid && copied.opacities_ == mesh.opacities_);
    copied.opacities_[1] = 0.75f;
    assert(mesh.opacities_[1] == 0.25f);
    XOS::TS::Math::Mesh3D assigned;
    const auto            assignedUid = assigned.GetUID();
    assigned                          = mesh;
    assert(assigned.GetUID() == assignedUid && assigned.opacities_ == mesh.opacities_);
    auto moved = std::move(copied);
    assert(moved.opacities_[1] == 0.75f);
    assigned = std::move(moved);
    assert(assigned.GetUID() == assignedUid && assigned.opacities_[1] == 0.75f);
    const auto capacity = assigned.opacities_.capacity();
    assigned.Clear();
    assert(assigned.opacities_.empty() && assigned.vertices_.empty() && assigned.indices_.empty());
    assert(assigned.GetUID() == assignedUid && assigned.opacities_.capacity() == capacity);
}

/**
 * @brief Checks bucketed topology.
 */
void TestBucketedTopology() {
    auto sparse = MakeMesh(100000, {99997, 99998, 99999});
    assert(sparse.IsManifold());
    sparse.indices_.insert(sparse.indices_.end(), {99998, 99997, 1, 99997, 99998, 2});
    assert(!sparse.IsManifold());

    XOS::TS::Math::Mesh3D grid;

    /*
     * Width.
     */
    constexpr uint32_t kWidth = 32;
    grid.vertices_.resize(kWidth * kWidth);
    for (uint32_t y = 0; y + 1 < kWidth; ++y) {
        for (uint32_t x = 0; x + 1 < kWidth; ++x) {
            const uint32_t a = y * kWidth + x, b = a + 1, c = a + kWidth, d = c + 1;
            grid.indices_.insert(grid.indices_.end(), {a, b, d, a, d, c});
        }
    }
    assert(grid.IsManifold());
    const auto source = grid.indices_;
    grid.indices_.insert(grid.indices_.end(), {kWidth * kWidth - 1, kWidth * kWidth - 2, 0});
    assert(grid.IsManifold());
    grid.indices_.insert(grid.indices_.end(), {kWidth * kWidth - 2, kWidth * kWidth - 1, 1});
    assert(!grid.IsManifold());
    grid.indices_ = source;
    assert(grid.IsManifold());
}

}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    TestValidTopology();
    TestTipToTipTopology();
    TestInvalidTriangles();
    TestNonManifoldEdge();
    TestLargeTopology();
    TestBucketedTopology();
    TestOpacityOwnership();
    return 0;
}
