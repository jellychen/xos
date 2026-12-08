/**
 * @file protocol-tests.h
 * @brief Reports protocol test failures with locations in all build modes.
 */

#ifndef XOS_BENCHMARK_SERVICE_PROTOCOL_TESTS_H
#define XOS_BENCHMARK_SERVICE_PROTOCOL_TESTS_H

#include <cstdlib>
#include <iostream>
#include <source_location>
#include <string_view>

namespace XOS::Service::Tests {

inline void Check(
    bool                 condition,
    std::string_view     example  = {},
    std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::cerr << location.file_name() << ':' << location.line() << ": " << example << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void TestDns();
void TestHttp();
void TestMail();
void TestMqtt();
void TestWebSocket();
void TestSftp();
void TestSshKey();

}  // namespace XOS::Service::Tests

#endif  // XOS_BENCHMARK_SERVICE_PROTOCOL_TESTS_H
