/**
 * @file display-smlib.cc
 * @brief Queries the NVIDIA point and derivative routines at display-plan tensor parameters.
 */

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>

namespace {
/**
 * @brief Reads one complete primitive from the comparison wire.
 * @return Decoded scalar.
 */
template <typename T>
T Read() {
    T value{};
    if (!std::cin.read(reinterpret_cast<char*>(&value), sizeof(value))) {
        throw std::runtime_error("truncated display surface");
    }
    return value;
}

/**
 * @brief Reads one native knot vector.
 * @return All knots with multiplicity.
 */
std::vector<double> Knots() {
    std::vector<double> result(Read<std::uint64_t>());
    for (auto& v : result) {
        v = Read<double>();
    }
    return result;
}

/**
 * @brief Writes one Cartesian result without padding.
 * @param p Original SMLib evaluation.
 */
void Emit(const NL_POINT& p) {
    const double values[] = {p.x, p.y, p.z};
    std::cout.write(reinterpret_cast<const char*>(values), sizeof(values));
}
}

/**
 * @brief Evaluates original surface points and first partials in the input node order.
 * @return Zero when the original accepted every call.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    SmContext context;
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        if (Read<std::uint64_t>() != 1) {
            return 1;
        }
        const auto pu = Read<std::uint64_t>(), pv = Read<std::uint64_t>();
        auto       u = Knots(), v = Knots();
        const auto nu = u.size() - pu - 1, nv = v.size() - pv - 1;
        Read<std::uint64_t>();
        Read<std::uint64_t>();
        std::vector<NL_CPOINT>  controls(nu * nv);
        std::vector<NL_CPOINT*> rows(nu);
        for (std::size_t j = 0; j < nv; ++j) {
            for (std::size_t i = 0; i < nu; ++i) {
                rows[i] = controls.data() + i * nv;
                auto& h = rows[i][j];
                h.x     = Read<double>();
                h.y     = Read<double>();
                h.z     = Read<double>();
                h.w     = Read<double>();
            }
        }
        NL_CNET       net{NL_INDEX(nu - 1), NL_INDEX(nv - 1), rows.data()};
        NL_KNOTVECTOR ku{NL_INDEX(u.size() - 1), u.data()}, kv{NL_INDEX(v.size() - 1), v.data()};
        NL_SURFACE    surface{&net, NL_DEGREE(pu), NL_DEGREE(pv), &ku, &kv};
        const auto    count = Read<std::uint64_t>();
        for (std::size_t k = 0; k < count; ++k) {
            const double x = Read<double>(), y = Read<double>();
            NL_POINT     p{}, values[2][2]{};
            NL_POINT*    jet[] = {values[0], values[1]};
            if (N_SrfEvalPt(&surface, x, y, NL_LEFT, NL_LEFT, &p) ||
                N_SrfDerivs(&surface, x, y, NL_LEFT, NL_LEFT, NL_TRUE, 1, 1, jet)) {
                return 2;
            }
            Emit(p);
            Emit(values[1][0]);
            Emit(values[0][1]);
        }
    }
    return 0;
}
