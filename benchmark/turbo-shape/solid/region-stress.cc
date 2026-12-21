/**
 * @file region-stress.cc
 * @brief Exhaustively compares directed sketch boundaries with exact integer cell differences.
 */

#include <solid/boolean/boolean.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <optional>
#include <vector>
#include <glm/vec2.hpp>

namespace {
using namespace XOS::TS::Solid;
using Ring          = std::vector<glm::dvec2>;
constexpr int kSize = 18;
using Grid          = std::array<std::array<int, kSize + 2>, kSize + 2>;

/**
 * @brief Constructs a rectangular sketch loop.
 * @param x Left boundary.
 * @param y Lower boundary.
 * @param u Right boundary.
 * @param v Upper boundary.
 * @return Counterclockwise vertices.
 */
[[nodiscard]] Ring Rectangle(int x, int y, int u, int v) {
    return {
        {x, y},
        {u, y},
        {u, v},
        {x, v}
    };
}

/**
 * @brief Consumes each directed unit segment exactly once with material to the left.
 * @param ring Boundary of the measured region.
 * @param alongX Expected signed horizontal edges.
 * @param alongY Expected signed vertical edges.
 * @return Whether all vertices and directed segments are valid.
 */
[[nodiscard]] bool Consume(const Ring& ring, Grid& alongX, Grid& alongY) {
    if (ring.size() < 4) {
        return false;
    }
    for (const auto b : ring) {
        if (!(b.x >= 0 && b.x <= kSize && b.y >= 0 && b.y <= kSize && std::round(b.x) == b.x &&
              std::round(b.y) == b.y)) {
            return false;
        }
    }
    auto a = ring.back();
    for (const auto b : ring) {
        if ((a.x == b.x) == (a.y == b.y)) {
            return false;
        }
        const bool horizontal = a.y == b.y;
        const int  sign       = horizontal ? (b.x > a.x ? 1 : -1) : (b.y > a.y ? 1 : -1);
        auto&      edges      = horizontal ? alongX : alongY;
        while (a != b) {
            const int x = int(a.x) - (horizontal && sign < 0);
            const int y = int(a.y) - (!horizontal && sign < 0);
            if (edges[y][x] != sign) {
                return false;
            }
            edges[y][x] = 0;
            a[horizontal ? 0 : 1] += sign;
        }
    }
    return true;
}

/**
 * @brief Compares signed boundary incidence, including rejected diagonal contacts.
 * @param cells Exact occupancy with a one-cell empty margin.
 * @param result Actual output.
 * @param pinched Reports whether a boundary vertex has four incident edges.
 * @return True if every expected segment matches or unsafe contact was refused.
 */
[[nodiscard]] bool
Verify(const Grid& cells, const std::optional<std::vector<Region>>& result, bool& pinched) {
    Grid alongX{}, alongY{};
    for (int y = 0; y <= kSize; ++y) {
        for (int x = 0; x <= kSize; ++x) {
            const int sw = cells[y][x], se = cells[y][x + 1];
            const int nw = cells[y + 1][x], ne = cells[y + 1][x + 1];
            if (sw == ne && se == nw && sw != se) {
                pinched = true;
                return !result;
            }
            alongX[y][x] = ne - se;
            alongY[y][x] = nw - ne;
        }
    }
    if (!result) {
        return false;
    }
    for (const auto& region : *result) {
        if (region.frame_.origin_ != glm::dvec3{} || region.frame_.du_ != glm::dvec3{1., 0., 0.} ||
            region.frame_.dv_ != glm::dvec3{0., 1., 0.} ||
            !Consume(region.outer_, alongX, alongY)) {
            return false;
        }
        for (const auto& hole : region.holes_) {
            if (!Consume(hole, alongX, alongY)) {
                return false;
            }
        }
    }
    return alongX == Grid{} && alongY == Grid{};
}

/**
 * @brief Tests a cutter and its optional hole using exact per-cell membership.
 * @param plate Oriented stock sketch.
 * @param variant Independent stock occupancy rule.
 * @param lower Minimum rectangular corner.
 * @param upper Maximum rectangular corner.
 * @param counts Totals for nonempty, empty and pinched outputs.
 * @return Whether all three directed boundaries agree.
 */
[[nodiscard]] bool CheckTool(
    const Region&       plate,
    int                 variant,
    glm::ivec2          lower,
    glm::ivec2          upper,
    std::array<int, 3>& counts) {
    const int  x = lower.x, y = lower.y, u = upper.x, v = upper.y;
    Region     tool{Rectangle(x, y, u, v), {}, {}};
    const bool hollow = u - x >= 3 && v - y >= 3 && ((x + y + u + v) % 2);
    if (hollow) {
        tool.holes_.push_back(Rectangle(x + 1, y + 1, u - 1, v - 1));
    }
    if (x % 2) {
        std::ranges::reverse(tool.outer_);
    }
    if (y % 2) {
        tool.frame_.origin_.y = y + v;
        tool.frame_.dv_.y     = -1.;
    }
    for (const auto op : {BoolOp::UNION, BoolOp::CUT, BoolOp::INTERSECT}) {
        Grid cells{};
        for (int j = 0; j < kSize; ++j) {
            for (int i = 0; i < kSize; ++i) {
                const bool a = i >= 2 && i < 16 && j >= 2 && j < 16 &&
                               !((variant & 1) && i >= 4 && i < 7 && j >= 4 && j < 14) &&
                               !((variant & 2) && ((i >= 9 && i < 14 && j >= 6 && j < 11) ||
                                                   (i >= 10 && i < 13 && j >= 13)));
                const bool b = i >= x && i < u && j >= y && j < v &&
                               !(hollow && i > x && i < u - 1 && j > y && j < v - 1);
                cells[j + 1][i + 1] = op == BoolOp::UNION ? a || b
                                      : op == BoolOp::CUT ? a && !b
                                                          : a && b;
            }
        }
        bool       pinched = false;
        const auto result  = RegionBoolean(plate, tool, op);
        if (!Verify(cells, result, pinched)) {
            std::cerr << "Mismatch " << variant << ' ' << x << ' ' << y << ' ' << u << ' ' << v
                      << ' ' << int(op) << " pinched " << pinched << " returned " << bool(result)
                      << '\n';
            return false;
        }
        ++counts[pinched ? 2 : result->empty() ? 1 : 0];
    }
    return true;
}

/**
 * @brief Checks every rectangle against one perforated or notched plate.
 * @param variant Plate geometry and winding choice.
 * @param counts Accumulates successful nonempty, empty and rejected operations.
 * @return Whether the entire family agreed.
 */
[[nodiscard]] bool CheckPlate(int variant, std::array<int, 3>& counts) {
    Region plate{Rectangle(2, 2, 16, 16), {}, {}};
    if (variant & 1) {
        plate.holes_.push_back(Rectangle(4, 4, 7, 14));
    }
    if (variant & 2) {
        plate.holes_.push_back(Rectangle(9, 6, 14, 11));
        plate.outer_.insert(
            plate.outer_.begin() + 3,
            {
                {13, 16},
                {13, 13},
                {10, 13},
                {10, 16}
        });
    }
    for (int x = 0; x < kSize; ++x) {
        for (int u = x + 1; u <= kSize; ++u) {
            for (int y = 0; y < kSize; ++y) {
                for (int v = y + 1; v <= kSize; ++v) {
                    if (!CheckTool(plate, variant, {x, y}, {u, v}, counts)) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}
}

/**
 * @brief Runs an exhaustive finite grid of sketches through all three material rules.
 * @return Nonzero on the first unexpected boundary or failure.
 */
int main() {
    std::array<int, 3> counts{};
    for (int i = 0; i < 4; ++i) {
        if (!CheckPlate(i, counts)) {
            return 1;
        }
    }
    std::cout << "nonempty " << counts[0] << " empty " << counts[1] << " pinched " << counts[2]
              << '\n';
    return 0;
}
