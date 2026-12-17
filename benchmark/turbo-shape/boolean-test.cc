/**
 * @file boolean-test.cc
 * @brief Analytic and randomized validation of closed shells, contacts and transforms.
 */

#include "solid-fixtures.h"

#include <random>
#include <stdexcept>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Validates the regression tests invariants.
 * @param a First operand.
 * @param b Second operand.
 * @param first First element or initial index.
 * @param second Second element or index.
 * @param overlap Overlap.
 * @throws std::runtime_error Boolean computation failed.
 */
void Check(const Solid& a, const Solid& b, double first, double second, double overlap) {
    const std::array volumes{
        first + second - overlap,
        overlap,
        first - overlap,
        second - overlap,
        first + second - 2 * overlap};
    CsgPolygon result;
    for (const auto op :
         {Boolean::UNION,
          Boolean::INTERSECTION,
          Boolean::A_NOT_B,
          Boolean::B_NOT_A,
          Boolean::XOR}) {
        if (!Compute(a.get(), b.get(), &result, op)) {
            throw std::runtime_error("Boolean computation failed");
        }
        Measure measure;
        result.LoopAsMeshSoup(&measure);
        const auto expected = volumes[static_cast<int>(op)];
        if (std::abs(measure.volume_ - expected) > 1e-5 * std::max({first, second, 1e-8}) ||
            measure.Unpaired() || measure.BrokenFans() || measure.repeated_ ||
            measure.degenerate_) {
            std::cerr << "operation " << static_cast<int>(op) << " expected " << expected
                      << " actual " << measure.volume_ << " open edges " << measure.Unpaired()
                      << " pinched " << measure.BrokenFans() << " repeated " << measure.repeated_
                      << '\n';
            throw std::runtime_error("Invalid solid boundary");
        }
    }
}

/**
 * @brief Verifies that an existing slit is completed with exactly one additional chord.
 * @throws std::runtime_error Support edge must be shared by two simple polygons.
 */
void CheckSlit() {
    CsgPolygonBuilder builder;
    for (auto point : std::array<glm::vec3, 8>{
             {{0, 0, 0},
              {4, 0, 0},
              {4, 4, 0},
              {0, 4, 0},
              {1, 1, 0},
              {1, 3, 0},
              {3, 3, 0},
              {3, 1, 0}}
    }) {
        builder.AddVertex(point);
    }
    builder.AddFace(std::vector<int>{0, 4, 5, 6, 7, 4, 0, 1, 2, 3});
    Measure result;
    builder.Build()->LoopAsMeshSoup(&result);
    if (result.faces_ != 2 || result.repeated_ || result.points_.size() != 8 ||
        result.edges_.size() != 12 || result.edges_[{0, 4}] != 1 || result.edges_[{4, 0}] != 1) {
        throw std::runtime_error("Support edge must be shared by two simple polygons");
    }
    size_t chords = 0;
    for (auto [edge, count] : result.edges_) {
        if (count != 1) {
            throw std::runtime_error("Repeated boundary edge");
        }
        chords += result.edges_.contains({edge.second, edge.first});
    }
    if (chords != 4) {
        throw std::runtime_error("Unexpected number of auxiliary diagonals");
    }
}

/**
 * @brief Checks the Euler characteristic and the polygon count of a drilled slab.
 * @param solid Solid.
 * @param holes Holes.
 * @param expected Expected.
 * @param maxFaces Max faces.
 * @throws std::runtime_error Drilled shell lost its topology.
 */
void CheckDrilled(const Solid& solid, size_t holes, double expected, size_t maxFaces) {
    Measure result;
    solid->LoopAsMeshSoup(&result);
    const auto euler = static_cast<int>(result.points_.size() + result.faces_) -
                       static_cast<int>(result.edges_.size() / 2);
    if (result.repeated_ || result.Unpaired() || result.BrokenFans() || result.faces_ > maxFaces ||
        euler != 2 - 2 * static_cast<int>(holes) || std::abs(result.volume_ - expected) > 1e-5) {
        std::cerr << "drilled volume " << result.volume_ << " faces " << result.faces_
                  << " vertices " << result.points_.size() << " euler " << euler << '\n';
        throw std::runtime_error("Drilled shell lost its topology");
    }
}

/**
 * @brief Checks the holes.
 * @throws std::runtime_error Single cut failed.
 */
void CheckHoles() {
    const auto slab    = Box({0, 0, 0}, {8, 4, 1});
    const auto left    = Box({1, 1, -1}, {2, 3, 2});
    const auto right   = Box({5, 1, -1}, {6, 3, 2});
    auto       cutters = std::make_shared<CsgPolygon>();
    auto       one     = std::make_shared<CsgPolygon>();
    auto       two     = std::make_shared<CsgPolygon>();
    if (!Compute(slab.get(), left.get(), one.get(), Boolean::A_NOT_B)) {
        throw std::runtime_error("Single cut failed");
    }
    CheckDrilled(one, 1, 30, 12);
    if (!Compute(left.get(), right.get(), cutters.get(), Boolean::UNION) ||
        !Compute(slab.get(), cutters.get(), two.get(), Boolean::A_NOT_B)) {
        throw std::runtime_error("Simultaneous cuts failed");
    }
    CheckDrilled(two, 2, 28, 18);
    if (!Compute(one.get(), right.get(), two.get(), Boolean::A_NOT_B)) {
        throw std::runtime_error("Sequential cuts failed");
    }
    CheckDrilled(two, 2, 28, 18);
}
}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero on success and a nonzero status on failure.
 * @throws std::runtime_error An open boundary replaced the last valid result.
 */
int main() {
    CsgPolygonBuilder sheet;
    sheet.AddVertex(8, 0, 0);
    sheet.AddVertex(9, 0, 0);
    sheet.AddVertex(8, 1, 0);
    sheet.AddFace(0, 1, 2);
    auto       kept = Box({0, 0, 0}, {1, 1, 1});
    const auto open = sheet.Build();
    if (Compute(kept.get(), open.get(), kept.get(), Boolean::UNION) || kept->VerticesCount() != 8 ||
        kept->FacesCount() != 6) {
        throw std::runtime_error("An open boundary replaced the last valid result");
    }
    CheckSlit();
    CheckHoles();
    const auto a = Box({0, 0, 0}, {1, 1, 1});
    Check(a, a, 1, 1, 1);
    Check(a, Box({1, 0, 0}, {2, 1, 1}), 1, 1, 0);
    Check(a, Box({0.5, 0, 0}, {1.5, 1, 1}), 1, 1, 0.5);
    Check(a, Box({0.25, 0.25, 0.25}, {0.75, 0.75, 0.75}), 1, 0.125, 0.125);
    Check(a, Box({0.25, 0.25, -1}, {0.75, 0.75, 2}), 1, 0.75, 0.25);
    Check(a, Box({1, 1, 1}, {2, 2, 2}), 1, 1, 0);
    Check(a, Box({1, 1, 0}, {2, 2, 1}), 1, 1, 0);
    Check(a, Box({1.25, 1, 0}, {2.25, 2, 1}), 1, 1, 0);
    auto rotated = Box({-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5});
    auto matrix  = glm::translate(glm::mat4(1), glm::vec3(0.5));
    rotated->SetTransform(glm::rotate(matrix, glm::radians(45.f), glm::vec3(0, 0, 1)));
    Check(a, rotated, 1, 1, 2 * std::sqrt(2.) - 2);
    rotated->ResetTransform();
    Check(a, rotated, 1, 1, 0.125);
    std::mt19937                          generator(42);
    std::uniform_real_distribution<float> random(-1.2f, 1.2f);
    for (int i = 0; i < 240; ++i) {
        glm::vec3 lo{random(generator), random(generator), random(generator)};
        if (i % 4 == 0) {
            lo[i % 3] = 0;
        }
        const auto hi = lo + glm::vec3(1);
        auto       overlap =
            glm::max(glm::vec3(0), glm::min(hi, glm::vec3(1)) - glm::max(lo, glm::vec3(0)));
        Check(a, Box(lo, hi), 1, 1, overlap.x * overlap.y * overlap.z);
    }
    auto b = Box({0.5, 0, 0}, {1.5, 1, 1});
    if (!Compute(a.get(), b.get(), b.get(), Boolean::INTERSECTION)) {
        return 1;
    }
    Check(a, b, 1, 0.5, 0.5);
    return 0;
}
