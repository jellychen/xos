/**
 * @file solid-crossing-compare.cc
 * @brief Exchanges framed STEP boxes and checks all geometric marks.
 */
#include <solid/solid.h>

#include <cmath>
#include <iostream>
#include <iterator>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Generates deterministic dimensions with exact binary representations.
 * @param i Fixture number.
 * @return Positive box dimensions.
 */
glm::dvec3 Size(unsigned i) {
    return {1. + i / 64., 2. + (i % 19) / 8., 3. + (i % 41) / 16.};
}

/**
 * @brief Verifies face and edge marks by coordinate rank on an axis-aligned box.
 * @param body Body under test.
 * @param size Expected dimensions.
 * @return True when every mark is interior to its entity.
 */
bool Check(const Body& body, glm::dvec3 size) {
    if (!body || !body.Check() || std::abs(body.Volume() - size.x * size.y * size.z) > 1.e-9) {
        return false;
    }
    const auto marks = StepCrossing::Marks(body);
    if (!marks || marks->faces_.size() != 6 || marks->edges_.size() != 12) {
        return false;
    }
    for (unsigned group = 0; group < 2; ++group) {
        const auto& points = group ? marks->edges_ : marks->faces_;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto point = points[i];
            unsigned   rank  = 0;
            for (unsigned d = 0; d < 3; ++d) {
                if (point[d] < -1.e-10 || point[d] > size[d] + 1.e-10) {
                    return false;
                }
                if (std::abs(point[d]) < 1.e-10 || std::abs(point[d] - size[d]) < 1.e-10) {
                    ++rank;
                } else if (group && std::abs(point[d] - .5 * size[d]) > 1.e-10) {
                    return false;
                }
            }
            if (rank != 1 + group) {
                return false;
            }
            for (std::size_t j = 0; j < i; ++j) {
                if (glm::distance(points[j], point) < 1.e-10) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Rejects malformed encodings, incomplete documents and multiple roots.
 * @return True if the whole transaction is rejected for each invalid input.
 */
bool Guards() {
    for (auto label :
         {"\xc0\x80",
          "\xe0\x9f\xbf",
          "\xed\xa0\x80",
          "\xf0\x80\x80\x80",
          "\xf4\x90\x80\x80",
          "\xff",
          "\xe2\x82",
          "\xc2!"}) {
        if (!StepString(label).empty()) {
            return false;
        }
    }
    Geometry data;
    data.bodies_ = {Box(Size(2)), Box(Size(3))};
    std::string bytes;
    return SaveGeometry(data, GeometryFormat::STEP, bytes) && !StepCrossing::Read(bytes) &&
           !StepCrossing::Read(bytes.substr(0, bytes.size() / 2)) && !StepCrossing::Write({}) &&
           !StepCrossing::Marks({}) && !StepCrossing::Read({});
}
}

/**
 * @brief Encodes UTF-8 or exchanges complete STEP documents with the reference.
 * @param argc Argument count.
 * @param argv Mode selecting labels, emission or verification.
 * @return Zero when all cases and marks agree.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (argc != 2 || !Guards()) {
        return 1;
    }
    const std::string_view mode = argv[1];
    if (mode == "--labels") {
        const std::string text(std::istreambuf_iterator<char>{std::cin}, {});
        std::cout << StepString(text);
        return 0;
    }
    for (unsigned i = 0; i < 256; ++i) {
        const auto size = Size(i);
        if (mode == "--write") {
            const auto body = Box(size);
            if (!Check(body, size)) {
                return 2;
            }
            const auto bytes = StepCrossing::Write(body);
            if (!bytes || !Check(StepCrossing::Read(*bytes), size)) {
                return 3;
            }
            std::cout << bytes->size() << '\n' << *bytes;
        } else if (mode == "--read") {
            std::size_t count = 0;
            if (!(std::cin >> count) || std::cin.get() != '\n' || count > 1048576) {
                return 4;
            }
            std::string bytes(count, '\0');
            if (!std::cin.read(bytes.data(), count) || !Check(StepCrossing::Read(bytes), size)) {
                return 5;
            }
        } else {
            return 6;
        }
    }
    return mode == "--read" && std::cin.peek() != std::char_traits<char>::eof() ? 7 : 0;
}
