/**
 * @file test-support.h
 * @brief Provides release-mode assertions for the native I/O test suite.
 */

#ifndef NXR_BENCHMARK_IO_TEST_SUPPORT_H
#define NXR_BENCHMARK_IO_TEST_SUPPORT_H

#include <components/io/io.h>

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace XOS::IO::Test {

/**
 * @brief Fail a test in any build mode, reporting the source location.
 * @param condition Expected condition.
 * @param message Description of the expectation.
 * @param location Call site of the assertion.
 * @throws std::runtime_error If the condition is false.
 */
inline void Require(
    bool                 condition,
    std::string_view     message,
    std::source_location location = std::source_location::current()) {
    if (!condition) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::runtime_error(
            std::string(location.file_name()) + ':' + std::to_string(location.line()) + ": " +
            std::string(message));
#else
        std::fprintf(
            stderr, "%s:%u: ", location.file_name(), static_cast<unsigned>(location.line()));
        std::fwrite(message.data(), 1, message.size(), stderr);
        std::fputc('\n', stderr);
        std::exit(EXIT_FAILURE);
#endif
    }
}

/**
 * @brief Extract a successful result, or fail with the native error.
 * @tparam T Result payload.
 * @param result Result to consume.
 * @param location Call site.
 * @return Owned result payload.
 * @throws std::runtime_error If the operation failed.
 */
template <class T>
T Take(Result<T>&& result, std::source_location location = std::source_location::current()) {
    if (!result) {
        Require(false, result.GetError().message(), location);
    }
    return std::move(result).GetValue();
}

/**
 * @brief Borrow text bytes as a binary span without transcoding.
 * @param text Borrowed byte contents stored as chars.
 * @return Borrowed byte span.
 */
inline std::span<const std::byte> AsBytes(std::string_view text) noexcept {
    return std::as_bytes(std::span(text));
}

/**
 * @brief Borrow bytes as a text-shaped test assertion value.
 * @param bytes Borrowed raw bytes.
 * @return Byte view with the same length and storage.
 */
inline std::string_view AsChars(std::span<const std::byte> bytes) noexcept {
    return bytes.empty()
               ? std::string_view{}
               : std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

/**
 * @brief Test binary and text memory stream semantics.
 * @throws std::runtime_error On assertion failure.
 */
void TestMemory();

/**
 * @brief Test buffering and seek behavior over native stream interfaces.
 * @throws std::runtime_error On assertion failure.
 */
void TestBuffered();

/**
 * @brief Exercise deterministic short-transfer and would-block cases.
 * @throws std::runtime_error On assertion failure.
 */
void TestNonblocking();

/**
 * @brief Exercise native text encodings, newline policies, and text cursor restoration.
 * @throws std::runtime_error On assertion failure.
 */
void TestText();

/**
 * @brief Verify path opens, buffering dispatch, ownership, and code-file hooks.
 * @throws std::runtime_error On assertion failure.
 */
void TestFiles();

}  // namespace XOS::IO::Test

#endif  // NXR_BENCHMARK_IO_TEST_SUPPORT_H
