/**
 * @file require.h
 * @brief Standard facilities and the shared absolute tolerance for model coordinates.
 */

#ifndef TS_BASE_REQUIRE_H
#define TS_BASE_REQUIRE_H

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bitset>
#include <cassert>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <numeric>
#include <optional>
#include <queue>
#include <random>
#include <set>
#include <shared_mutex>
#include <span>
#include <sstream>
#include <stack>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace XOS::TS::Base {

/**
 * @brief Absolute tolerance used when testing model coordinates against zero.
 */
inline constexpr float kEpsilon = 1.0e-6f;

/**
 * @brief Checks a signed displacement against the inclusive tolerance interval.
 * @param value Displacement in model units.
 * @return True for finite values within tolerance.
 */
[[nodiscard]] constexpr bool IsZero(auto value) noexcept {
    return value >= -kEpsilon && value <= kEpsilon;
}

/**
 * @brief Compares coordinates without evaluating either argument twice.
 * @param lhs First coordinate.
 * @param rhs Second coordinate.
 * @return True when the difference is within the kernel tolerance.
 */
[[nodiscard]] constexpr bool Equal(auto lhs, auto rhs) noexcept {
    return IsZero(lhs - rhs);
}

}

#endif
