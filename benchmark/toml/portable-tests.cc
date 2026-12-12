/**
 * @file portable-tests.cc
 * @brief Verifies TOML conversions and file capabilities with and without exceptions.
 */

#include "components/toml/toml.h"

#include <cstdint>
#include <cstdio>

#if defined(XOS_TOML_TEST_FILES)
/**
 * @brief Run the additional checks requiring a writable native filesystem.
 */
void TestDesktopToml();
#endif

namespace {

/**
 * @brief Verify conversion failures in both exception modes.
 * @tparam T Destination scalar.
 * @param config Configuration containing the setting.
 * @param key Key with an invalid value.
 * @return True if the conversion failed as specified.
 */
template <typename T>
bool Rejects(const XOS::Toml& config, std::string_view key) {
#if TOML_EXCEPTIONS
    try {
        (void)config.Get<T>(key);
    } catch (const XOS::TomlError& error) {
        return error.Code() == XOS::TomlError::Kind::INVALID_VALUE;
    }
    return false;
#else
    return !config.Get<T>(key);
#endif
}

/**
 * @brief Check scalar conversion and retained state without assuming local file access.
 * @param fixture Optional host-provided file with a string port.
 * @return Zero on success or the failed check number.
 */
int TestPortable(const char* fixture) {
    using Status = XOS::Toml::LoadStatus;
    auto config  = XOS::Toml::Parse(R"(
        port = "+8080"
        flags = ["YES", "oFf", "1", "false"]
        enabled = true
        zero = 0
        whole = 42.0
        fraction = 1.25
        exponent = "-1.25e2"
        bad = "15ms"
        negative = "-1"
        overflow = "18446744073709551616"
        maximum = "18446744073709551615"
        tooBig = "1e9999"
        tooSmall = "1e-9999"
        tiny = -1e-80
        tinyText = "-1e-80"
        floatZero = 0.0
        malformed = "+-1"
        empty = ""
        hex = "0x10"
        invalidFloat = "1.5ms"
        fractionalFlag = 0.5
        id = 2
        date = 2026-12-12
    )");
    if (config.Status() != Status::LOADED || config.Get("port", 80) != 8080 ||
        config.Get("missing", 80) != 80 || config.Get("port") != "+8080" ||
        config.Get<double>("exponent") != -125.0 || config.Get<float>("exponent") != -125.0f ||
        config.Get<std::uint64_t>("maximum") != UINT64_MAX) {
        return 1;
    }
    if (!config.Get("flags[0]", false) || config.Get("flags[1]", true) ||
        !config.Get("flags[2]", false) || config.Get("flags[3]", true) ||
        config.Get<bool>("zero") != false || config.Get<int>("enabled") != 1 ||
        config.Get<double>("enabled") != 1.0 || config.Get<int>("whole") != 42 ||
        config.Get<double>("id") != 2.0 || config.Get<float>("floatZero") != 0.0f ||
        config.Get<double>("tiny") != -1e-80) {
        return 2;
    }
    if (config.Get<std::string>("zero") != "0" || config.Get<std::string>("enabled") != "true" ||
        config.Get<std::string>("fraction") != "1.25" ||
        config.Get<std::string>("date") != "2026-12-12") {
        return 3;
    }
    if (!Rejects<int>(config, "fraction") || !Rejects<bool>(config, "id") ||
        !Rejects<int>(config, "bad") || !Rejects<unsigned>(config, "negative") ||
        !Rejects<std::uint64_t>(config, "overflow") || !Rejects<double>(config, "tooBig") ||
        !Rejects<double>(config, "tooSmall") || !Rejects<int>(config, "malformed") ||
        !Rejects<float>(config, "tiny") || !Rejects<float>(config, "tinyText") ||
        !Rejects<bool>(config, "empty") || !Rejects<double>(config, "hex") ||
        !Rejects<double>(config, "invalidFloat") || !Rejects<bool>(config, "fractionalFlag") ||
        !Rejects<std::string>(config, "flags")) {
        return 4;
    }
    const auto port = config.Get("port");
#if !TOML_EXCEPTIONS
    if (config.Load("port = [") != Status::INVALID_INPUT || config.Get("bad", 99) != 99 ||
        config.Get<int>("id.child") || config.Get<int>("flags[0")) {
        return 5;
    }
#endif
#if defined(XOS_TOML_TEST_MEMORY_ONLY)
    (void)fixture;
    if (XOS::Toml::IsCurrentSystemSupported() != XOS::SystemSupport::PARTIALLY_SUPPORTED ||
        config.LoadFile("app.toml") != Status::UNSUPPORTED ||
        config.Status() != Status::UNSUPPORTED) {
        return 6;
    }
#if TOML_EXCEPTIONS
    try {
        (void)XOS::Toml::FromFile("app.toml");
        return 7;
    } catch (const XOS::TomlError& error) {
        if (error.Code() != XOS::TomlError::Kind::UNSUPPORTED) {
            return 8;
        }
    }
#else
    if (XOS::Toml::FromFile("app.toml").Status() != Status::UNSUPPORTED) {
        return 9;
    }
#endif
#else
    if (XOS::Toml::IsCurrentSystemSupported() != XOS::SystemSupport::SUPPORTED) {
        return 10;
    }
#if !TOML_EXCEPTIONS
    if (config.LoadFile("") != Status::IO_ERROR) {
        return 11;
    }
#endif
    if (fixture) {
        const auto fromFile = XOS::Toml::FromFile(fixture);
        if (fromFile.Status() != Status::LOADED || fromFile.Get<int>("port") != 8080) {
            return 12;
        }
    }
#endif
    if (port != "+8080" || config.Get("port") != port || config.Load("ok=true") != Status::LOADED ||
        config.Status() != Status::LOADED || !config.Get("ok", false)) {
        return 13;
    }
    return 0;
}

}  // namespace

/**
 * @brief Run the shared tests and any additional native checks.
 * @param argc Number of command-line arguments.
 * @param argv Optional fixture path after the executable name.
 * @return Zero on success or a failing check number.
 */
int main(int argc, char** argv) {
    const char* fixture = argc > 1 ? argv[1] : nullptr;
#if defined(__EMSCRIPTEN__) && !defined(XOS_TOML_TEST_MEMORY_ONLY)
    // Exercise the virtual filesystem in the Node-hosted test process.
    fixture    = "/tmp/toml-test.toml";
    auto* file = std::fopen(fixture, "wb");
    if (!file) {
        return 14;
    }
    const int written = std::fputs("port = \"8080\"\n", file);
    if (std::fclose(file) || written < 0) {
        return 15;
    }
#endif
    const int result = TestPortable(fixture);
    if (result != 0) {
        std::fprintf(stderr, "TOML portable check %d failed\n", result);
        return result;
    }
#if defined(XOS_TOML_TEST_FILES)
    TestDesktopToml();
#endif
    return 0;
}
