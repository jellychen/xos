/**
 * @file smlib-frame.cc
 * @brief Compares direction and frame construction using the same binary vector pairs.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmVector3d.h>
#else
#include <solid/affine/axes.h>
#include <solid/affine/orthogonal.h>
#endif

#include <array>
#include <iostream>

namespace {
#ifdef TS_REFERENCE_SMLIB
using Vector = SmVector3d;
#else
using Vector = glm::dvec3;
#endif

/**
 * @brief Writes three doubles without depending on vector padding.
 * @param destination Start of a three-scalar field.
 * @param vector Valid result from the tested call.
 */
void Store(double* destination, const Vector& vector) {
    destination[0] = vector.x;
    destination[1] = vector.y;
    destination[2] = vector.z;
}
}

/**
 * @brief Reads a direction, a reference axis and a flag selecting the reference.
 * @return Nonzero on partial input or failed output.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    std::array<double, 7> input;
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        if (!std::cin.read(reinterpret_cast<char*>(input.data()), sizeof(input))) {
            return 1;
        }
        Vector     x(input[0], input[1], input[2]), y(input[3], input[4], input[5]), z{};
        auto       direction = x;
        const bool supplied  = input[6] != 0.;
        std::array<double, 21> output{};
#ifdef TS_REFERENCE_SMLIB
        const auto reference = y;
        const auto source    = x;
        const bool unit      = direction.Unitize(FALSE) == SM_SUCCESS;
        const bool frame =
            source.MakeUnitOrthoVectors(supplied ? &reference : nullptr, x, y, z) == SM_SUCCESS;
        if (frame) {
            output[14] = 1.;
            Store(output.data() + 15, x);
            Store(output.data() + 18, y);
        }
#else
        const bool unit = XOS::TS::Solid::Detail::Unitize(direction);
        if (!supplied) {
            y = Vector(0.);
        }
        if (const auto axes = XOS::TS::Solid::OrthonormalAxes(x, y)) {
            output[14] = 1.;
            Store(output.data() + 15, (*axes)[0]);
            Store(output.data() + 18, (*axes)[1]);
        }
        const bool frame = XOS::TS::Solid::Detail::OrthogonalFrame(x, y, z);
#endif
        output[0] = unit ? 1. : 0.;
        Store(output.data() + 1, direction);
        if (frame) {
            output[4] = 1.;
            Store(output.data() + 5, x);
            Store(output.data() + 8, y);
            Store(output.data() + 11, z);
        }
        std::cout.write(reinterpret_cast<const char*>(output.data()), sizeof(output));
    }
    return !std::cin.eof() || !std::cout.flush();
}
