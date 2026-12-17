/**
 * @file tessellation-test.cc
 * @brief Regression coverage for tessellation.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <tessellation/tess.h>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace Geo = XOS::TS;

/**
 * @brief Exercises require in the tessellation test.
 * @param condition Flag controlling condition.
 * @param message Message.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

/**
 * @brief Retrieves the triangle area.
 * @param positions Positions.
 * @param triangle Triangle under consideration.
 * @return Triangle area.
 */
float GetTriangleArea(const float* positions, const std::array<unsigned int, 3>& triangle) {
    const auto point = [positions](unsigned int index) {
        return glm::vec2(positions[index * 3], positions[index * 3 + 1]);
    };
    const auto a = point(triangle[0]);
    const auto b = point(triangle[1]);
    const auto c = point(triangle[2]);
    return std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * 0.5f;
}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    /*
     * Pentagon.
     */
    constexpr unsigned int kPentagon[] = {0, 1, 2, 3, 4};

    /*
     * Pentagon xy.
     */
    constexpr float kPentagonXy[] = {
        0.0f,
        0.0f,
        0.0f,
        2.0f,
        0.0f,
        0.0f,
        3.0f,
        1.0f,
        0.0f,
        1.5f,
        2.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
    };
    Geo::Tess tess(kPentagonXy);
    tess.Subdivision(kPentagon, 5);
    Require(tess.TrianglesCount() == 3, "an XY pentagon must produce three triangles");

    /*
     * Pentagon yz.
     */
    constexpr float kPentagonYz[] = {
        7.0f,
        0.0f,
        0.0f,
        7.0f,
        2.0f,
        0.0f,
        7.0f,
        3.0f,
        1.0f,
        7.0f,
        1.5f,
        2.0f,
        7.0f,
        0.0f,
        1.0f,
    };
    tess.SetPosition(kPentagonYz);
    tess.Subdivision(kPentagon, 5);
    Require(tess.TrianglesCount() == 3, "a YZ pentagon must project without collapsing");

    /*
     * Quad.
     */
    constexpr unsigned int kQuad[] = {0, 1, 2, 3};

    /*
     * Concave quad.
     */
    constexpr float kConcaveQuad[] = {
        0.0f,
        0.0f,
        0.0f,
        2.0f,
        0.0f,
        0.0f,
        0.5f,
        0.5f,
        0.0f,
        0.0f,
        2.0f,
        0.0f,
    };
    tess.SetPosition(kConcaveQuad);
    tess.Subdivision(kQuad, 4);
    Require(tess.TrianglesCount() == 2, "a concave quad must produce two triangles");
    float area = 0.0f;
    for (const auto& triangle : tess.Triangles()) {
        area += GetTriangleArea(kConcaveQuad, triangle);
    }
    Require(std::fabs(area - 1.0f) < 1.0e-6f, "a concave quad must use its interior diagonal");

    /*
     * Repeated vertex.
     */
    constexpr float kRepeatedVertex[] = {
        0.0f,
        0.0f,
        0.0f,
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        1.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
    };
    tess.SetPosition(kRepeatedVertex);
    tess.Subdivision(kQuad, 4);
    Require(tess.TrianglesCount() == 2, "Direct mode must preserve all corners");
    tess.Subdivision(kQuad, 4, Geo::TriangulationMode::CHECKED);
    Require(
        tess.TrianglesCount() == 1, "a repeated quad vertex must not emit a zero-area triangle");

    /*
     * Large quad.
     */
    constexpr float kLargeQuad[] = {
        0.0f,
        0.0f,
        0.0f,
        1.0e20f,
        0.0f,
        0.0f,
        1.0e20f,
        1.0e20f,
        0.0f,
        0.0f,
        1.0e20f,
        0.0f,
    };
    tess.SetPosition(kLargeQuad);
    tess.Subdivision(kQuad, 4);
    Require(tess.TrianglesCount() == 2, "a large finite quad must avoid float overflow");

    /*
     * Crossed quad.
     */
    constexpr float kCrossedQuad[] = {
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        1.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        1.0f,
        0.0f,
        0.0f,
    };
    tess.SetPosition(kCrossedQuad);
    tess.Subdivision(kQuad, 4);
    Require(tess.TrianglesCount() == 2, "Direct mode must preserve all corners");
    tess.Subdivision(kQuad, 4, Geo::TriangulationMode::CHECKED);
    Require(tess.TrianglesCount() == 0, "a self-crossing quad must be rejected");

    /*
     * Collinear.
     */
    constexpr float kCollinear[] = {
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        0.0f,
        0.0f,
        2.0f,
        0.0f,
        0.0f,
        3.0f,
        0.0f,
        0.0f,
        4.0f,
        0.0f,
        0.0f,
    };
    tess.SetPosition(kCollinear);
    tess.Subdivision(kPentagon, 5);
    Require(tess.TrianglesCount() == 3, "Direct mode must preserve all corners");
    tess.Subdivision(kPentagon, 5, Geo::TriangulationMode::CHECKED);
    Require(tess.TrianglesCount() == 0, "a collinear polygon must not produce triangles");

    float nonFinite[15] = {};
    nonFinite[3]        = std::numeric_limits<float>::quiet_NaN();
    tess.SetPosition(nonFinite);
    tess.Subdivision(kPentagon, 5);
    Require(tess.TrianglesCount() == 0, "non-finite positions must be rejected");

    tess.SetPosition(nullptr);
    bool threw = false;
    try {
        tess.Subdivision(kQuad, 4);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "a missing position buffer must be rejected");
    return 0;
}
