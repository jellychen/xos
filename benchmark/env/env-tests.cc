/**
 * @file env-tests.cc
 * @brief Exercises process mutations in a disposable test executable.
 */

#include "components/env/env.h"

#include <string>
#include <string_view>

/**
 * @brief Checks lookups, ownership and mutations before clearing this process only.
 * @return Zero on success or the failing test stage.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
int main() {
    using namespace XOS::Env;
    using namespace std::string_view_literals;

    /*
     * Slice a key out of a longer buffer to detect accidental C string lookups.
     */
    constexpr auto kName = "XOS_ENV_TEST_KEY!"sv.substr(0, 16);

    /*
     * Reuse one output to verify that each operation replaces the previous status.
     */
    Status status = Status::OK;
    if (Get("", &status) || status != Status::INVALID_NAME || Set(kName, "a\0b"sv, &status) ||
        status != Status::INVALID_VALUE) {
        return 8;
    }

#if defined(XOS_ENV_TEST_READ_ONLY)
    /*
     * Standard-only targets must report unsupported operations without emulating writes.
     */
    return All(&status) || status != Status::UNSUPPORTED || Set(kName, "x", &status) ||
           status != Status::UNSUPPORTED || Add(kName, "x") || Remove(kName) || Clear() ||
           Get("") || GetOr("", "fallback") != "fallback";
#else
    if (!Remove(kName) || Has(kName, &status) || status != Status::NOT_FOUND ||
        GetOr(kName, "default", &status) != "default" || status != Status::NOT_FOUND) {
        return 1;
    }

    /*
     * Empty entries must prevent insertion and suppress the fallback.
     */
    if (!Add(kName, "", &status) || status != Status::OK || Add(kName, "replacement", &status) ||
        status != Status::ALREADY_EXISTS || !Has(kName) || !GetOr(kName, "default").empty()) {
        return 2;
    }

    /*
     * Invalid names and values must never mutate a valid prefix.
     */
    if (Set("", "x") || Add("a=b", "x") || Set(kName, "a\0b"sv) ||
        Remove("XOS_ENV_TEST_KEY\0suffix"sv) || Get("XOS_ENV_TEST_KEY\0"sv) || Get(kName) != "") {
        return 3;
    }

    /*
     * Exercise Unicode conversion, embedded separators and dynamic buffer growth.
     */
    const std::string value = std::string(4096, 'a') + "=\xe4\xb8\xad";
    if (!Set(kName, value) || Get(kName) != value) {
        return 4;
    }

#if defined(_WIN32) && !defined(__CYGWIN__)
    /*
     * Native Windows lookups must preserve case-insensitive insertion semantics.
     */
    if (Get("xos_env_test_key") != value || Add("xos_env_test_key", "other") ||
        Set(kName, "\xff", &status) || status != Status::ENCODING_ERROR || Get(kName) != value) {
        return 7;
    }
#endif

    /*
     * Snapshots must survive subsequent updates and removals.
     */
    const auto snapshot = All();
    if (!snapshot || !snapshot->contains(kName) || !Remove(kName) || Has(kName) ||
        snapshot->find(kName)->second != value) {
        return 5;
    }

    /*
     * Run destructive checks last so the test runner retains its own environment.
     */
    if (!Set(kName, "one") || !Set("XOS_ENV_SECOND", "two") || !Clear(&status) ||
        status != Status::OK || Has(kName) || All() != Environment{} || !Clear() ||
        !Add(kName, "new") || Get(kName) != "new") {
        return 6;
    }
    return 0;
#endif
}
