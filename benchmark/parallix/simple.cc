/**
 * @file simple.cc
 * @brief Check the public entry point without any compiler or backend headers.
 */

#include <parallix/parallix.h>

#include <array>
#include <span>
#include <stdexcept>
#include <vector>

/**
 * @brief Verify the minimal CPU examples and public argument checks.
 * @return Zero for success and a distinct failure code for each unexpected behavior.
 */
int main() {
    using namespace XOS::Parallix;

    /*
     * Keep the minimal API usable from the public umbrella header alone.
     * Only Get should materialize the final host vector.
     */
    const Computer resident(Backend::CPU);
    const auto     squares       = resident.Map({1, 2, 3}, [](auto x) { return x * x; });
    const auto     add           = [](auto x, auto y) { return x + y; };
    const auto     sums          = resident.Map({1, 2, 3}, {4, 5, 6}, add);
    const auto     shifted       = resident.Map(squares, {1, 1, 1}, add);
    const auto     combinedLists = resident.Map({1, 2, 3}, sums, add);
    if (resident.ArrayTransfers().downloaded_bytes_ ||
        squares.Get() != std::vector<float>{1, 4, 9} || sums.Get() != std::vector<float>{5, 7, 9} ||
        shifted.Get() != std::vector<float>{2, 5, 10} ||
        combinedLists.Get() != std::vector<float>{6, 9, 12}) {
        throw std::runtime_error("Inline input example failed");
    }

    /*
     * Record an in-place update once and reuse it with a resident output.
     */
    const Kernel twiceInPlace([] {
        const auto x = Buffer("x");
        const auto i = Tid();
        x.Store(i, x[i] * 2);
    });
    resident.Run(twiceInPlace, squares);
    resident.Run(twiceInPlace, squares);
    if (squares.Get() != std::vector<float>{4, 16, 36}) {
        throw std::runtime_error("Reusable kernel example failed");
    }
    const auto input    = resident.Upload({1, 2, 3});
    const auto repeated = resident.Iterate(input, 1024, [](auto v) { return v + 1.f; });
    if (repeated.Get() != std::vector<float>{1025, 1026, 1027}) {
        throw std::runtime_error("Resident loop example failed");
    }
    const auto twice    = resident.Map(input, [](auto v) { return v * 2.f; });
    const auto combined = resident.Map(input, twice, [](auto a, auto b) { return a + b; });
    if (combined.Get() != std::vector<float>{3, 6, 9}) {
        throw std::runtime_error("Resident array example failed");
    }

    /*
     * The expression runs once to build the graph, regardless of the number of elements.
     */
    const std::vector<float> x{1, 2, 3};
    int                      recordings = 0;
    const Computer           computer(Backend::CPU);
    const auto               handle = computer.Map(x, [](auto v) { return v + v * 2.0f; });
    if (computer.ArrayTransfers().downloaded_bytes_ ||
        handle.Get() != std::vector<float>{3, 6, 9}) {
        throw std::runtime_error("Host input did not produce a resident result");
    }
    const auto y = computer.MapHost(x, [&](auto v) {
        ++recordings;
        return v * 2.0f;
    });
    if (recordings != 1 || y != std::vector<float>{2, 4, 6}) {
        return 1;
    }

    /*
     * The explicit backend uses its first device. Both sources should remain unchanged.
     */
    const auto sum = MapHost(x, y, [](auto a, auto b) { return a + b; }, Backend::CPU);
    if (sum != std::vector<float>{3, 6, 9} || x != std::vector<float>{1, 2, 3} ||
        y != std::vector<float>{2, 4, 6}) {
        return 2;
    }

    /*
     * Empty arrays are valid but mismatched binary arguments must be rejected.
     */
    const std::vector<float> empty;
    if (!MapHost(empty, [](auto v) { return v; }).empty()) {
        return 3;
    }

    /*
     * Overlapping source ranges are legal. Returning the inputs in reverse
     * order would expose an early write into either borrowed range.
     */
    const float source[]{1, 2, 3, 4};
    const auto  first = std::span{source}.first<3>(), last = std::span{source}.last<3>();
    const auto [next, prior] = computer.MapHost(first, last, y, [&](auto a, auto b, auto c) {
        ++recordings;
        return std::array{b + c, a};
    });
    if (next != std::vector<float>{4, 7, 10} || prior != x || recordings != 2 || source[0] != 1 ||
        source[3] != 4) {
        return 5;
    }
    const auto total = computer.MapHost(
        first, last, x, y, [](auto a, auto b, auto c, auto d) { return a + b + c + d; });
    if (total != std::vector<float>{6, 11, 16}) {
        return 6;
    }
    const auto [value, square] = computer.MapHost(empty, [&](auto v) {
        ++recordings;
        return std::array{v, v * v};
    });
    if (!value.empty() || !square.empty() || recordings != 3) {
        return 7;
    }
    try {
        (void)computer.MapHost(x, y, empty, [&](auto a, auto b, auto c) {
            ++recordings;
            return std::array{a, b, c};
        });
        return 8;
    } catch (const std::invalid_argument&) {
        if (recordings != 3) {
            return 9;
        }
    }
    /*
     * Double precision literals and vector results survive the minimal
     * public entry point, including a zero-sized domain.
     */
    const std::vector<double> precise{0x1.0000000000001p0, -2.0};
    const std::array          weights{2.0, 3.0};
    if (MapHost(precise, weights, [](auto a, auto b) { return a * b; }) !=
            std::vector<double>{0x1.0000000000001p1, -6.0} ||
        !MapHost(std::span<const double>{}, [](auto a) { return a + 1.0; }).empty()) {
        return 41;
    }
    try {
        (void)computer.MapHost(
            precise, std::span(weights).first(1), [](auto a, auto b) { return a + b; });
        return 42;
    } catch (const std::invalid_argument&) {
        /*
         * Reject unequal lengths before recording or staging.
         */
    }
    try {
        (void)MapHost(x, empty, [](auto a, auto b) { return a + b; });
    } catch (const std::invalid_argument&) {
        return 0;
    }
    return 4;
}
