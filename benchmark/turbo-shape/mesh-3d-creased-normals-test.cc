/**
 * @file mesh-3d-creased-normals-test.cc
 * @brief Regression coverage for mesh 3d creased normals.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include <base/math/mesh-3d-creased-normals.h>
#include <base/math/mesh-3d.h>

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

/**
 * @brief Tolerance.
 */
constexpr float kTolerance = 1.0e-5f;

/**
 * @brief Exercises expect normal in the mesh 3D creased normals test.
 * @param normals Normals.
 * @param corner Corner.
 * @param expected Expected.
 */
void ExpectNormal(
    const std::vector<float>*   normals,
    std::size_t                 corner,
    const std::array<float, 3>* expected) {
    const std::size_t offset = corner * 3;
    assert(std::abs((*normals)[offset] - (*expected)[0]) <= kTolerance);
    assert(std::abs((*normals)[offset + 1] - (*expected)[1]) <= kTolerance);
    assert(std::abs((*normals)[offset + 2] - (*expected)[2]) <= kTolerance);
}

/**
 * @brief Exercises expect indexed equivalent in the mesh 3D creased normals test.
 * @param vertices Vertex data in traversal order.
 * @param indices Ordered index buffer.
 * @param angle Rotation or opening angle in radians.
 */
void ExpectIndexedEquivalent(
    std::span<const float>    vertices,
    std::span<const uint32_t> indices,
    float                     angle) {
    XOS::TS::Math::Mesh3DCreasedNormals corners, indexed;
    corners.Build(vertices, indices, angle);
    indexed.Build(vertices, indices, angle, true);
    assert(indexed.GetIndices()->size() == indices.size());
    assert(indexed.GetVertices()->size() <= corners.GetVertices()->size());
    assert(indexed.GetNormals()->size() == indexed.GetVertices()->size());
    for (std::size_t corner = 0; corner < indices.size(); ++corner) {
        const auto vertex = (*indexed.GetIndices())[corner];
        assert(vertex < indexed.GetVertices()->size() / 3);
        for (const auto& pair : {
                 std::pair{corners.GetVertices(), indexed.GetVertices()},
                 std::pair{ corners.GetNormals(),  indexed.GetNormals()}
        }) {
            assert(
                std::memcmp(
                    pair.first->data() + corner * 3,
                    pair.second->data() + vertex * 3,
                    3 * sizeof(float)) == 0);
        }
    }
    indexed.Build(vertices, indices, angle);
    assert(*indexed.GetIndices() == *corners.GetIndices());
}

/**
 * @brief Checks hard edge.
 */
void TestHardEdge() {
    const std::array<float, 12> vertices = {
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        0.0f,
        0.0f,
        1.0f,
    };
    const std::array<uint32_t, 6>       indices = {0, 1, 2, 1, 0, 3};
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    builder.Build(vertices, indices, std::numbers::pi_v<float> / 4.0f);

    const std::array<float, 3> first  = {0.0f, 0.0f, 1.0f};
    const std::array<float, 3> second = {0.0f, 1.0f, 0.0f};
    assert(builder.GetVertices()->size() == 18);
    assert(builder.GetIndices()->size() == 6);
    assert(builder.GetNormals()->size() == 18);
    ExpectNormal(builder.GetNormals(), 0, &first);
    ExpectNormal(builder.GetNormals(), 3, &second);

    ExpectIndexedEquivalent(vertices, indices, std::numbers::pi_v<float> / 4.0f);
    builder.Build(std::span<const float>{}, std::span<const uint32_t>{}, 1.0f, true);
    assert(builder.GetVertices()->empty());
    assert(builder.GetIndices()->empty());
    assert(builder.GetNormals()->empty());
}

/**
 * @brief Checks soft edge.
 */
void TestSoftEdge() {
    const std::array<float, 12> vertices = {
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        0.0f,
        0.0f,
        4.0f,
    };
    const std::array<uint32_t, 6>       indices = {0, 1, 2, 1, 0, 3};
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    builder.Build(vertices, indices, 2.0f);

    const float                diagonal = std::sqrt(0.5f);
    const std::array<float, 3> expected = {0.0f, diagonal, diagonal};
    ExpectNormal(builder.GetNormals(), 0, &expected);
    ExpectNormal(builder.GetNormals(), 4, &expected);
    ExpectIndexedEquivalent(vertices, indices, 2.0f);
    builder.Build(vertices, indices, 2.0f, true);

    /*
     * The two smooth triangles share an edge.
     */
    assert(builder.GetVertices()->size() == 12);
}

/**
 * @brief Checks planar subdivision normals.
 */
void TestPlanarSubdivisionNormals() {
    const std::array<float, 15> vertices = {
        0,
        0,
        0,
        1,
        0,
        0,
        0,
        1,
        0,
        0,
        0,
        1,
        0.7f,
        0.3f,
        0,
    };
    const std::array<uint32_t, 6>       coarse = {0, 1, 2, 1, 0, 3};
    const std::array<uint32_t, 9>       split  = {0, 1, 4, 0, 4, 2, 1, 0, 3};
    XOS::TS::Math::Mesh3DCreasedNormals before, after;
    before.Build(vertices, coarse, 2.0f);
    after.Build(vertices, split, 2.0f);
    const auto*                expected = before.GetNormals();
    const std::array<float, 3> normal   = {(*expected)[0], (*expected)[1], (*expected)[2]};
    ExpectNormal(after.GetNormals(), 0, &normal);
    ExpectNormal(after.GetNormals(), 3, &normal);
    ExpectNormal(after.GetNormals(), 7, &normal);
    ExpectIndexedEquivalent(vertices, split, 2.0f);
}

/**
 * @brief Checks transitive soft fan.
 */
void TestTransitiveSoftFan() {
    const float                 angle    = 50.0f * std::numbers::pi_v<float> / 180.0f;
    const float                 cosine   = std::cos(angle);
    const float                 sine     = std::sin(angle);
    const std::array<float, 15> vertices = {
        0.0f,
        0.0f,
        0.0f,
        0.0f,
        -cosine,
        sine,
        1.0f,
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        -cosine,
        0.0f,
        sine,
    };
    const std::array<uint32_t, 9>       indices = {0, 1, 2, 0, 2, 3, 0, 3, 4};
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    builder.Build(vertices, indices, std::numbers::pi_v<float> / 3.0f);

    const std::vector<float>*  normals  = builder.GetNormals();
    const std::array<float, 3> expected = {(*normals)[0], (*normals)[1], (*normals)[2]};
    ExpectNormal(normals, 3, &expected);
    ExpectNormal(normals, 6, &expected);
    ExpectIndexedEquivalent(vertices, indices, std::numbers::pi_v<float> / 3.0f);
}

/**
 * @brief Checks invalid index.
 */
void TestInvalidIndex() {
    const std::array<float, 9>          vertices = {};
    const std::array<uint32_t, 3>       indices  = {0, 1, 3};
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    bool                                threw = false;
    try {
        builder.Build(vertices, indices);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    assert(threw);
}

/**
 * @brief Checks mesh3D input.
 */
void TestMesh3DInput() {
    XOS::TS::Math::Mesh3D mesh;
    mesh.vertices_ = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f}
    };
    mesh.indices_ = {0, 1, 2};

    XOS::TS::Math::Mesh3DCreasedNormals builder;
    builder.Build(&mesh);
    assert(builder.GetVertices()->size() == 9);
    assert(builder.GetIndices()->size() == 3);
    assert(builder.GetNormals()->size() == 9);
    builder.Build(&mesh, 1.0f, true);
    assert(builder.GetVertices()->size() == 9 && builder.GetIndices()->size() == 3);

    bool threw = false;
    try {
        builder.Build(static_cast<const XOS::TS::Math::Mesh3D*>(nullptr));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
    assert(builder.GetVertices()->empty());
}

/**
 * @brief Checks many groups.
 */
void TestManyGroups() {
    /*
     * Side.
     */
    constexpr uint32_t    kSide = 48;
    std::vector<float>    vertices;
    std::vector<uint32_t> indices;
    for (uint32_t y = 0; y <= kSide; ++y) {
        for (uint32_t x = 0; x <= kSide; ++x) {
            vertices.insert(vertices.end(), {float(x), float(y), float(x) * 0.125f});
        }
    }

    for (uint32_t y = 0; y < kSide; ++y) {
        for (uint32_t x = 0; x < kSide; ++x) {
            const uint32_t a = y * (kSide + 1) + x;
            indices.insert(
                indices.end(), {a, a + 1, a + kSide + 1, a + 1, a + kSide + 2, a + kSide + 1});
        }
    }
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    const float                         length   = std::sqrt(1.0f + 0.125f * 0.125f);
    const std::array<float, 3>          expected = {-0.125f / length, 0.0f, 1.0f / length};
    for (int repeat = 0; repeat < 3; ++repeat) {
        builder.Build(vertices, indices);
        assert(builder.GetNormals()->size() == indices.size() * 3);
        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            ExpectNormal(builder.GetNormals(), corner, &expected);
        }
    }
    ExpectIndexedEquivalent(vertices, indices, 1.04719755f);
    std::vector<float> opacity(vertices.size() / 3);
    for (std::size_t index = 0; index < opacity.size(); ++index) {
        opacity[index] = float(index % 17) / 16;
    }

    for (const bool indexed : {false, true}) {
        builder.Build(vertices, indices, 1.04719755f, indexed, opacity);
        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            assert(
                (*builder.GetOpacities())[(*builder.GetIndices())[corner]] ==
                opacity[indices[corner]]);
        }
    }
}

/**
 * @brief Checks indexed position groups.
 */
void TestIndexedPositionGroups() {
    std::vector<float> vertices = {
        0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 4, -0.0f, 0, 0, 1, -0.0f, 0, 99, 99, 99,
    };
    const std::vector<uint32_t>         indices = {4, 1, 2, 5, 0, 3, 0, 4, 2, 2, 1, 4};
    XOS::TS::Math::Mesh3DCreasedNormals indexed, expanded;
    for (const bool sparse : {false, true}) {
        if (sparse) {
            /*
             * Unreferenced vertices must not allocate a source map.
             */
            vertices.resize(300, 123.0f);
        }
        std::vector<float> corners;
        for (uint32_t vertex : indices) {
            corners.insert(
                corners.end(), vertices.begin() + vertex * 3, vertices.begin() + vertex * 3 + 3);
        }
        std::vector<uint32_t> sequential(indices.size());
        std::iota(sequential.begin(), sequential.end(), 0u);
        for (float angle : {0.0f, 1.04719755f, std::numbers::pi_v<float>}) {
            ExpectIndexedEquivalent(vertices, indices, angle);
            indexed.Build(vertices, indices, angle);
            expanded.Build(corners, sequential, angle);
            assert(*indexed.GetIndices() == *expanded.GetIndices());
            for (const auto& pair : {
                     std::pair{indexed.GetVertices(), expanded.GetVertices()},
                     std::pair{ indexed.GetNormals(),  expanded.GetNormals()}
            }) {
                assert(pair.first->size() == pair.second->size());
                assert(
                    std::memcmp(
                        pair.first->data(),
                        pair.second->data(),
                        pair.first->size() * sizeof(float)) == 0);
            }
        }
    }
}

/**
 * @brief Checks vertex opacity.
 */
void TestVertexOpacity() {
    XOS::TS::Math::Mesh3D mesh;
    mesh.vertices_ = {
        {0, 0, 0},
        {1, 0, 0},
        {0, 1, 0},
        {1, 0, 0},
        {1, 1, 0},
        {0, 1, 0}
    };
    mesh.indices_   = {0, 1, 2, 3, 4, 5};
    mesh.opacities_ = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 0.5f};
    XOS::TS::Math::Mesh3DCreasedNormals expanded, indexed;
    for (float angle : {0.0f, 1.04719755f, std::numbers::pi_v<float>}) {
        expanded.Build(&mesh, angle);
        indexed.Build(&mesh, angle, true);
        for (std::size_t corner = 0; corner < mesh.indices_.size(); ++corner) {
            const auto vertex = (*indexed.GetIndices())[corner];
            assert((*expanded.GetOpacities())[corner] == mesh.opacities_[mesh.indices_[corner]]);
            assert((*indexed.GetOpacities())[vertex] == mesh.opacities_[mesh.indices_[corner]]);
            for (const auto& pair : {
                     std::pair{expanded.GetVertices(), indexed.GetVertices()},
                     std::pair{ expanded.GetNormals(),  indexed.GetNormals()}
            }) {
                assert(
                    std::memcmp(
                        pair.first->data() + corner * 3,
                        pair.second->data() + vertex * 3,
                        3 * sizeof(float)) == 0);
            }
        }
        assert((*indexed.GetIndices())[1] != (*indexed.GetIndices())[3]);
        assert((*indexed.GetIndices())[2] == (*indexed.GetIndices())[5]);
    }
    auto baseline = mesh;
    baseline.opacities_.clear();
    XOS::TS::Math::Mesh3DCreasedNormals noOpacity;
    noOpacity.Build(&baseline);
    assert(*noOpacity.GetNormals() == *expanded.GetNormals());
    const auto* data = indexed.GetOpacities()->data();
    for (unsigned repeat = 0; repeat < 32; ++repeat) {
        indexed.Build(&mesh, 1.04719755f, true);
        assert(indexed.GetOpacities()->data() == data);
    }

    for (float invalid :
         {-0.1f,
          1.1f,
          std::numeric_limits<float>::infinity(),
          std::numeric_limits<float>::quiet_NaN()}) {
        mesh.opacities_[0] = invalid;
        bool rejected      = false;
        try {
            indexed.Build(&mesh, 1.0f, true);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected && indexed.GetOpacities()->empty() && indexed.GetVertices()->empty());
    }
    mesh.opacities_.resize(2);
    bool rejected = false;
    try {
        indexed.Build(&mesh, 1.0f, true);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    indexed.Build(&baseline, 1.0f, true);
    assert(indexed.GetOpacities()->empty());
    indexed.Build(std::span<const float>{}, std::span<const uint32_t>{}, 1.0f, true);
    assert(indexed.GetOpacities()->empty());
}

/**
 * @brief Checks vertex paint.
 */
void TestVertexPaint() {
    XOS::TS::Math::Mesh3D mesh;
    mesh.vertices_ = {
        {0, 0, 0},
        {1, 0, 0},
        {0, 1, 0},
        {1, 0, 0},
        {1, 1, 0},
        {0, 1, 0}
    };
    mesh.indices_ = {0, 1, 2, 3, 4, 5};
    mesh.paints_  = {1, 0,     0, 1,     0.25f, 0, 0, 0.25f, 0, 0, 0.5f, 0.5f,
                     0, 0.25f, 0, 0.25f, 0,     0, 0, 1,     0, 0, 0.5f, 0.5f};
    XOS::TS::Math::Mesh3DCreasedNormals expanded, indexed;
    expanded.Build(&mesh);
    indexed.Build(&mesh, 1.0f, true);
    for (std::size_t corner = 0U; corner < mesh.indices_.size(); ++corner) {
        const auto vertex = (*indexed.GetIndices())[corner];
        for (unsigned channel = 0U; channel < 4U; ++channel) {
            const float expected = mesh.paints_[mesh.indices_[corner] * 4U + channel];
            assert((*expanded.GetPaints())[corner * 4U + channel] == expected);
            assert((*indexed.GetPaints())[vertex * 4U + channel] == expected);
        }
    }
    assert((*indexed.GetIndices())[1] != (*indexed.GetIndices())[3]);
    assert((*indexed.GetIndices())[2] == (*indexed.GetIndices())[5]);
    const float* storage = indexed.GetPaints()->data();
    for (unsigned repeat = 0U; repeat < 16U; ++repeat) {
        indexed.Build(&mesh, 1.0f, true);
        assert(indexed.GetPaints()->data() == storage);
    }

    for (float invalid : {-0.1f, 1.1f, std::numeric_limits<float>::quiet_NaN()}) {
        mesh.paints_[0] = invalid;
        bool rejected   = false;
        try {
            indexed.Build(&mesh);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }
    mesh.paints_.clear();
    indexed.Build(&mesh);
    assert(indexed.GetPaints()->empty());
}

/**
 * @brief Checks scale invariant thin faces.
 */
void TestScaleInvariantThinFaces() {
    const std::array<uint32_t, 6> indices = {0, 1, 2, 1, 0, 3};
    const std::array<float, 12>   source  = {0, 0, 0, 1, 0, 0, 0, 1.0e-8f, 0, 0, -1.0e-8f, 1.0e-8f};
    XOS::TS::Math::Mesh3DCreasedNormals reference, actual;
    reference.Build(source, indices, 1.04719755f);
    for (float scale : {1.0e-6f, 0.01f, 1.0f, 100000.0f}) {
        auto vertices = source;
        for (float& value : vertices) {
            value *= scale;
        }
        actual.Build(vertices, indices, 1.04719755f);
        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            const auto* normals = actual.GetNormals();
            const auto  offset  = corner * 3;
            const float length =
                std::hypot((*normals)[offset], (*normals)[offset + 1], (*normals)[offset + 2]);
            assert(std::abs(length - 1.0f) < kTolerance);
            for (std::size_t axis = 0; axis < 3; ++axis) {
                assert(
                    std::abs((*normals)[offset + axis] - (*reference.GetNormals())[offset + axis]) <
                    kTolerance);
            }
        }
        ExpectIndexedEquivalent(vertices, indices, 1.04719755f);
    }
}

/**
 * @brief Checks transported normal compaction.
 */
void TestTransportedNormalCompaction() {
    for (uint32_t count : {24U, 96U, 4096U}) {
        std::vector<float>    vertices, normals, opacity, paint;
        std::vector<uint32_t> indices;
        for (uint32_t face = 0; face < count; ++face) {
            const float angle = float(face % 17U) * 0.07f;
            for (uint32_t corner = 0; corner < 3U; ++corner) {
                vertices.insert(
                    vertices.end(), {corner == 1U ? 1.0f : 0.0f, corner == 2U ? 1.0f : 0.0f, 0.0f});
                normals.insert(normals.end(), {std::sin(angle), 0.0f, std::cos(angle)});
                opacity.push_back(face % 3U == 0U ? 0.5f : 1.0f);
                paint.insert(paint.end(), {face % 5U == 0U ? 0.25f : 0.5f, 0.0f, 0.0f, 1.0f});
                indices.push_back(uint32_t(indices.size()));
            }
        }
        XOS::TS::Math::Mesh3DCreasedNormals builder;
        builder.Build(vertices, indices, 1.0f, true, opacity, paint, normals);
        const auto firstIndices = *builder.GetIndices();
        assert(builder.GetVertices()->size() <= vertices.size());
        if (count > 96U) {
            assert(builder.GetVertices()->size() < vertices.size());
        }

        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            const uint32_t vertex = firstIndices[corner];
            assert(vertex < builder.GetVertices()->size() / 3U);
            assert(
                std::memcmp(
                    vertices.data() + corner * 3U,
                    builder.GetVertices()->data() + vertex * 3U,
                    3U * sizeof(float)) == 0);
            assert(
                std::memcmp(
                    normals.data() + corner * 3U,
                    builder.GetNormals()->data() + vertex * 3U,
                    3U * sizeof(float)) == 0);
            assert(opacity[corner] == (*builder.GetOpacities())[vertex]);
            for (std::size_t channel = 0; channel < 4U; ++channel) {
                assert(
                    paint[corner * 4U + channel] == (*builder.GetPaints())[vertex * 4U + channel]);
            }
        }
        builder.Build(vertices, indices, 1.0f, true, opacity, paint, normals);
        assert(firstIndices == *builder.GetIndices());
        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            normals[corner * 3U] = normals[corner * 3U + 1U] = 0.0f;
            normals[corner * 3U + 2U]                        = 1.0f;
        }
        builder.Build(vertices, indices, 1.0f, true, {}, {}, normals);
        assert(builder.GetVertices()->size() == 9U);
        for (std::size_t corner = 0; corner < indices.size(); ++corner) {
            assert((*builder.GetIndices())[corner] == corner % 3U);
        }
    }
}

/**
 * @brief Checks high valence adjacency.
 */
void TestHighValenceAdjacency() {
    /*
     * Count.
     */
    constexpr uint32_t    kCount = 96U;
    std::vector<float>    vertices{0, 0, 0};
    std::vector<uint32_t> indices;
    for (uint32_t fan = 0; fan < 2U; ++fan) {
        const uint32_t first = static_cast<uint32_t>(vertices.size() / 3U);
        for (uint32_t i = 0; i < kCount; ++i) {
            const double angle = 2.0 * std::numbers::pi * i / kCount;
            const float  x = std::cos(angle), y = std::sin(angle);
            if (fan == 0U) {
                vertices.insert(vertices.end(), {x, y, 0});
            } else {
                vertices.insert(vertices.end(), {0, x * 2.0f, y * 2.0f});
            }
            indices.insert(indices.end(), {0U, first + i, first + (i + 1U) % kCount});
        }
    }
    indices.insert(indices.end(), {0U, 0U, 1U});
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    builder.Build(vertices, indices, std::numbers::pi_v<float>);
    const std::array<float, 3> z{0, 0, 1}, x{1, 0, 0}, zero{0, 0, 0};
    for (uint32_t face = 0; face < kCount * 2U; ++face) {
        for (uint32_t corner = 0; corner < 3U; ++corner) {
            ExpectNormal(builder.GetNormals(), face * 3U + corner, face < kCount ? &z : &x);
        }
    }

    for (uint32_t corner = kCount * 6U; corner < indices.size(); ++corner) {
        ExpectNormal(builder.GetNormals(), corner, &zero);
    }
    ExpectIndexedEquivalent(vertices, indices, std::numbers::pi_v<float>);
}

/**
 * @brief Checks analytic normal reuse.
 */
void TestAnalyticNormalReuse() {
    const std::vector<float>            positions{0, 0, 0, 1, 0, 0, 0, 1, 0};
    const std::vector<uint32_t>         faces{0, 1, 2};
    const std::vector<float>            analytic{0, 1, 0, 0, 1, 0, 0, 1, 0};
    XOS::TS::Math::Mesh3DCreasedNormals builder;
    for (bool indexed : {false, true, false}) {
        builder.Build(positions, faces, 1.0f, indexed, {}, {}, analytic);
        assert(*builder.GetVertices() == positions);
        assert(*builder.GetNormals() == analytic);
        builder.Build(positions, faces, 1.0f, indexed);
        const std::vector<float> computed{0, 0, 1, 0, 0, 1, 0, 0, 1};
        assert(*builder.GetNormals() == computed);
        bool rejected = false;
        try {
            builder.Build(positions, faces, 1.0f, indexed, {}, {}, positions);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }
}

}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    TestAnalyticNormalReuse();
    TestTransportedNormalCompaction();
    TestScaleInvariantThinFaces();
    TestHardEdge();
    TestSoftEdge();
    TestPlanarSubdivisionNormals();
    TestTransitiveSoftFan();
    TestHighValenceAdjacency();
    TestInvalidIndex();
    TestMesh3DInput();
    TestManyGroups();
    TestIndexedPositionGroups();
    TestVertexOpacity();
    TestVertexPaint();
    return 0;
}
