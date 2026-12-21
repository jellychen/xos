/**
 * @file fit-time.cc
 * @brief Measures planar interpolation separately from data loading and cross-checks.
 */

#include <solid/curve/fit.h>

#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

/**
 * @brief Measures open or cyclic interpolation with all returned coefficients consumed.
 * @param argc Argument count including executable.
 * @param argv Optional repeat count after the executable name.
 * @return Zero for valid input and a finite checksum.
 */
int main(int argc, char** argv) {
    const unsigned rounds = argc == 2 ? unsigned(std::stoul(argv[1])) : 128;
    using Input           = std::pair<bool, std::vector<glm::dvec2>>;
    std::vector<Input> data;
    unsigned           n;
    bool               periodic;
    while (std::cin >> periodic >> n) {
        if (n < 2 || n > 16384) {
            return 2;
        }
        auto& points = data.emplace_back(periodic, std::vector<glm::dvec2>(n)).second;
        for (auto& p : points) {
            if (!(std::cin >> p.x >> p.y)) {
                return 2;
            }
        }
    }
    if (data.empty() || !rounds) {
        return 2;
    }

    /*
     * The first pass writes every coefficient for cross-language checking.
     * Later passes consume the same data without formatting or input time.
     */
    std::cout << std::setprecision(17);
    double checksum = 0.;
    for (unsigned pass = 0; pass < 2; ++pass) {
        const auto start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < (pass ? rounds : 1); ++i) {
            for (const auto& [closed, p] : data) {
                const auto spans = XOS::TS::Solid::FitBeziers(p, closed);
                if (!spans) {
                    return 3;
                }
                for (const auto& span : *spans) {
                    for (auto v : span) {
                        if (pass) {
                            checksum += v.x + v.y;
                        } else {
                            std::cout << v.x << ' ' << v.y << ' ';
                        }
                    }
                }
                if (!pass) {
                    std::cout << '\n';
                }
            }
        }
        if (pass) {
            const auto time = std::chrono::steady_clock::now() - start;
            std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(time).count() << ' '
                      << std::setprecision(17) << checksum << '\n';
        } else {
            std::cout.flush();
        }
    }
    return std::isfinite(checksum) ? 0 : 4;
}
