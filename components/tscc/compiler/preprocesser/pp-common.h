/**
 * @file pp-common.h
 * @brief Pool-backed strings, portable formatting and arithmetic helper functions.
 */

#ifndef TSCC_PP_COMMON_H
#define TSCC_PP_COMMON_H

#include "pp-strings.h"

#include <algorithm>
#include <cassert>
#ifdef _MSC_VER
#include <cfloat>
#else
#include <cmath>
#endif
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__ANDROID__)
#include <sstream>

namespace std {

/**
 * @brief Provides a stream-based numeric-to-string fallback on Android.
 *
 * @tparam T Type that supports insertion into a standard output stream.
 * @param val Value formatted using a temporary output string stream.
 * @return New string containing the streamed value.
 */
template <typename T>
std::string to_string(const T& val) {
    std::ostringstream os;
    os << val;
    return os.str();
}
}  // namespace std

#endif

#if defined(MINGW_HAS_SECURE_API) && MINGW_HAS_SECURE_API
#include <basetsd.h>
#ifndef snprintf

/**
 * @brief Uses the platform secure formatting function under the MinGW secure API.
 */
#define snprintf sprintf_s
#endif

/**
 * @brief Formats a printf-style diagnostic into bounded character storage.
 *
 * @param buf Writable destination buffer with capacity max bytes.
 * @param max Destination capacity including the terminating NUL; must be positive.
 * @param format Borrowed NUL-terminated printf-style format string.
 * @param args Initialized argument list matching the format string.
 * @return Platform formatting result; truncation and error conventions follow the selected C
 * runtime.
 */
#define safe_vsprintf(buf, max, format, args) vsnprintf_s((buf), (max), (max), (format), (args))
#elif defined(solaris)

/**
 * @brief Formats a printf-style diagnostic into bounded character storage.
 *
 * @param buf Writable destination buffer with capacity max bytes.
 * @param max Destination capacity including the terminating NUL; must be positive.
 * @param format Borrowed NUL-terminated printf-style format string.
 * @param args Initialized argument list matching the format string.
 * @return Platform formatting result; truncation and error conventions follow the selected C
 * runtime.
 */
#define safe_vsprintf(buf, max, format, args) vsnprintf((buf), (max), (format), (args))
#include <sys/int_types.h>

/**
 * @brief Unsigned integer type large enough to represent a pointer value.
 */
#define UINT_PTR uintptr_t
#else

/**
 * @brief Formats a printf-style diagnostic into bounded character storage.
 *
 * @param buf Writable destination buffer with capacity max bytes.
 * @param max Destination capacity including the terminating NUL; must be positive.
 * @param format Borrowed NUL-terminated printf-style format string.
 * @param args Initialized argument list matching the format string.
 * @return Platform formatting result; truncation and error conventions follow the selected C
 * runtime.
 */
#define safe_vsprintf(buf, max, format, args) vsnprintf((buf), (max), (format), (args))
#include <stdint.h>

/**
 * @brief Unsigned integer type large enough to represent a pointer value.
 */
#define UINT_PTR uintptr_t
#endif

#if defined(_MSC_VER)

/**
 * @brief Selects the Microsoft spelling of the heap string-duplication function.
 */
#define strdup _strdup
#endif

#ifdef _MSC_VER
#pragma warning(disable : 4786)
#pragma warning(disable : 4514)
#pragma warning(disable : 4201)
#endif

#ifdef __wasi__

/**
 * @brief Disables thread-local state on the WASI configuration.
 */
#define DISABLE_THREAD_SUPPORT
#endif

#include "pp-pool-allocator.h"

namespace XOS::TSCC::PP {

/**
 * @brief Allocator used for pool-backed character buffers.
 */
typedef PoolAllocator<char> TStringAllocator;

/**
 * @brief String whose storage is reclaimed with the active pool scope.
 */
typedef std::basic_string<char, std::char_traits<char>, TStringAllocator> TString;

}  // namespace XOS::TSCC::PP

namespace std {}

namespace XOS::TSCC::PP {

/**
 * @brief Copies a NUL-terminated string into the current thread pool.
 *
 * @param s Non-null NUL-terminated text copied into the current thread pool.
 * @return Pool-owned string pointer valid until the current pool scope is reclaimed.
 */
inline TString* NewPoolTString(const char* s) {
    void* memory = GetThreadPoolAllocator().Allocate(sizeof(TString));
    return new (memory) TString(s);
}

/**
 * @brief Constructs objects in the current thread pool using the supplied type tag.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param type_tag Unused value used only to infer T; no ownership is transferred and pointer tags
 * are not dereferenced.
 * @return Pool-owned object or array pointer; storage lasts until the pool scope is reclaimed.
 */
template <class T>
inline T* NewPoolObject(T* type_tag) {
    return new (GetThreadPoolAllocator().Allocate(sizeof(T))) T;
}

/**
 * @brief Constructs objects in the current thread pool using the supplied type tag.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param type_tag Unused value used only to infer T; no ownership is transferred and pointer tags
 * are not dereferenced.
 * @param instances Number of default-constructed objects; must be nonnegative and fit the pool
 * size.
 * @return Pool-owned object or array pointer; storage lasts until the pool scope is reclaimed.
 */
template <class T>
inline T* NewPoolObject(T type_tag, int instances) {
    return new (GetThreadPoolAllocator().Allocate(instances * sizeof(T))) T[instances];
}

/**
 * @brief Checks whether a pooled string begins with a NUL-terminated prefix.
 *
 * @param str Pooled string borrowed for a prefix comparison or hash computation.
 * @param prefix Non-null NUL-terminated prefix compared without taking ownership.
 * @return True if str begins with every character of prefix, including an empty prefix.
 */
inline bool StartsWith(TString const& str, const char* prefix) {
    return str.compare(0, strlen(prefix), prefix) == 0;
}

/**
 * @brief String with standard heap ownership that may outlive temporary pool scopes.
 */
typedef std::basic_string<char> TPersistString;

/**
 * @brief Returns the smaller of two comparable values.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param a First comparable value.
 * @param b Second comparable value.
 * @return The smaller value, copied by value.
 */
template <class T>
T Min(const T a, const T b) {
    return a < b ? a : b;
}

/**
 * @brief Returns the larger of two comparable values.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param a First comparable value.
 * @param b Second comparable value.
 * @return The larger value, copied by value.
 */
template <class T>
T Max(const T a, const T b) {
    return a > b ? a : b;
}

#if defined(_MSC_VER) || (defined(MINGW_HAS_SECURE_API) && MINGW_HAS_SECURE_API)

/**
 * @brief Formats an integer in the requested radix using the platform secure conversion API.
 *
 * @param i Integer value to convert.
 * @param base Numeric radix accepted by _itoa_s, normally in [2, 36].
 * @return Pool-backed string containing the formatted integer.
 */
inline const TString String(const int i, const int base = 10) {
    char text[16];
    _itoa_s(i, text, sizeof(text), base);
    return text;
}
#else

/**
 * @brief Formats an integer as a pooled string.
 *
 * @param i Integer value converted to text.
 * @param value_2 Unused radix argument retained for API compatibility; portable builds always
 * produce decimal text.
 * @return Pool-backed decimal text on portable builds, or text in the requested base on supported
 * builds.
 */
inline const TString String(const int i, const int value_2 = 10) {
    char text[16];

    snprintf(text, sizeof(text), Text::kDecimalFormat, i);

    return text;
}

#endif

/**
 * @brief Maximum preprocessing token spelling length, excluding its terminating NUL.
 */
const int MaxTokenLength = 1024;

/**
 * @brief Checks whether a value is a positive power of two.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param powerOf2 Positive power-of-two value used as an alignment or checked for that property.
 * @return True if the value is positive and has exactly one set bit.
 */
template <class T>
bool IsPow2(T powerOf2) {
    if (powerOf2 <= 0) {
        return false;
    }

    return (powerOf2 & (powerOf2 - 1)) == 0;
}

/**
 * @brief Rounds a number upward to a multiple of a power-of-two alignment.
 *
 * powerOf2 must be positive and a power of two. The addition must be representable in T; this
 * helper does not check arithmetic overflow.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param number Integer value to test or round; modified in place when passed by non-const
 * reference.
 * @param powerOf2 Positive power-of-two value used as an alignment or checked for that property.
 */
template <class T>
void RoundToPow2(T& number, int powerOf2) {
    assert(IsPow2(powerOf2));
    number = (number + powerOf2 - 1) & ~(powerOf2 - 1);
}

/**
 * @brief Checks whether a number is a multiple of a power-of-two alignment.
 *
 * powerOf2 must be positive and a power of two; debug builds assert this precondition.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param number Integer value to test or round; modified in place when passed by non-const
 * reference.
 * @param powerOf2 Positive power-of-two value used as an alignment or checked for that property.
 * @return True if number is divisible by powerOf2 without a remainder.
 */
template <class T>
bool IsMultipleOfPow2(T number, int powerOf2) {
    assert(IsPow2(powerOf2));
    return !(number & (powerOf2 - 1));
}

/**
 * @brief Computes the base-two logarithm of a positive power of two.
 *
 * The input must be a positive power of two; arbitrary positive integers are not accepted.
 *
 * @tparam T Element or arithmetic value type used by this operation.
 * @param n Positive power of two; the debug build asserts this precondition.
 * @return Integer exponent k such that n equals 2 raised to k.
 */
template <class T>
int IntLog2(T n) {
    assert(IsPow2(n));
    int result = 0;
    while ((T(1) << result) != n) {
        result++;
    }
    return result;
}

}  // namespace XOS::TSCC::PP

#endif
