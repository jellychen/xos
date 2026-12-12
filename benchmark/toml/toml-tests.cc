/**
 * @file toml-tests.cc
 * @brief Verifies configuration lookups and failure handling for text and file loads.
 */

#include "components/toml/toml.h"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

/**
 * @brief Check an invariant in debug and release builds.
 * @param condition Condition that must hold.
 * @param message Diagnostic for a failed check.
 * @throws std::runtime_error If the condition is false.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check that an operation fails with the expected exception type.
 * @tparam Error Expected exception type.
 * @tparam Operation Callable under test.
 * @param operation Operation expected to fail.
 * @return Copy of the exception for inspection.
 * @throws std::runtime_error If the operation succeeds.
 */
template <typename Error, typename Operation>
Error ExpectError(Operation&& operation) {
    try {
        std::forward<Operation>(operation)();
    } catch (const Error& error) {
        return error;
    }
    throw std::runtime_error("Expected operation to fail");
}

/**
 * @brief Owns a fresh directory for TOML file fixtures.
 */
struct FixtureDirectory {
    /**
     * @brief Create an exclusive directory under the system temporary directory.
     */
    FixtureDirectory() {
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / ("xos-toml-tests-" + std::to_string(id));
        Require(std::filesystem::create_directory(path_), "Fixture directory already exists");
    }

    /**
     * @brief Remove the fixture directory on success or failure.
     */
    ~FixtureDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    /**
     * @brief Filesystem path owned by this fixture.
     */
    std::filesystem::path path_;
};

/**
 * @brief Write a binary TOML fixture and check for write or close errors.
 * @param path Destination inside the fixture directory.
 * @param text Bytes to write.
 * @throws std::ios_base::failure If the file cannot be written.
 */
void WriteFile(const std::filesystem::path& path, std::string_view text) {
    std::ofstream file;
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(path, std::ios::binary);
    file << text;
    file.close();
}

/**
 * @brief Verify typed lookups, composite values and configuration defaults.
 */
void TestLookups() {
    const auto config = XOS::Toml::Parse(R"toml(
name = "demo"
"a.b" = "literal key"
started = 2026-12-07T09:30:00+08:00
opens = 09:30

[server]
host = ""
port = 8_080
enabled = false
timeout = 2.5
limits = {
    connections = 32,
}

[[workers]]
name = "first"
[[workers]]
name = "second"
)toml");

    Require(config.Get("name") == "demo", "Default lookup type must be a string view");
    Require(config.Get("missing", "local") == "local", "A missing string must use its default");
    Require(!config.Get("missing"), "A missing key must produce an empty optional");
    Require(config.Get("missing", std::string("owned")) == "owned", "Owning string default lost");
    Require(config.Get("server.host", "local").empty(), "An empty string is a configured value");
    Require(config.Require<int>("server.port") == 8080, "Required nested integer lookup failed");
    Require(
        config.Require<std::string>("server.port") == "8080", "Required scalar formatting failed");
    Require(config.Get("server.enabled", true) == false, "False is a configured value");
    Require(config.Get<double>("server.timeout") == 2.5, "Floating-point lookup failed");
    Require(config.Get("server.limits.connections", 0) == 32, "Inline table lookup failed");
    Require(config.Get("workers[1].name", "unknown") == "second", "Array table lookup failed");
    Require(
        config.Get("workers[2].name", "unknown") == "unknown", "Missing index lost its default");
    Require(!config.Find("workers[2]"), "Out-of-bounds index must return an empty view");
    const auto* workers = config.Find("workers").as_array();
    Require(workers && workers->size() == 2, "Array node lost its entries");
    Require(config.Root()["a.b"].value<std::string_view>() == "literal key", "Literal key lost");
    Require(config.Get<toml::date_time>("started").has_value(), "Timestamp lookup failed");
    Require(config.Get<toml::time>("opens") == toml::time{9, 30, 0}, "Local time lookup failed");
}

/**
 * @brief Verify that typed queries distinguish missing values from configuration errors.
 */
void TestLookupErrors() {
    using Error = XOS::TomlError;
    const auto config =
        XOS::Toml::Parse("server.port = 8080\nserver.token = 'private'\nlist = [1]\n");

    const auto missing = ExpectError<Error>([&] { (void)config.Require("server.host"); });
    Require(missing.Code() == Error::Kind::MISSING_KEY, "Required key lost its error category");
    Require(
        std::string_view(missing.what()).find("server.host") != std::string_view::npos,
        "Missing key was not named");

    const auto             type = ExpectError<Error>([&] { (void)config.Get("server.token", 0); });
    const std::string_view message = type.what();
    Require(type.Code() == Error::Kind::INVALID_VALUE, "Wrong type used a fallback");
    Require(message.find("TOML:2:16") != std::string_view::npos, "Value location was not reported");
    Require(message.find("server.token") != std::string_view::npos, "Wrong value was not named");
    Require(
        message.find("expected integer, found string") != std::string_view::npos,
        "Wrong type was not described");
    Require(
        message.find("private") == std::string_view::npos, "Error exposed the configured value");

    const auto range = ExpectError<Error>([&] { (void)config.Get<std::uint8_t>("server.port"); });
    Require(range.Code() == Error::Kind::INVALID_VALUE, "Range error lost its category");
    Require(
        std::string_view(range.what()).find("range") != std::string_view::npos,
        "Range error lost its reason");

    const auto parent = ExpectError<Error>([&] { (void)config.Get("server.port.child", 0); });
    Require(parent.Code() == Error::Kind::INVALID_VALUE, "Scalar parent used a fallback");
    Require(
        std::string_view(parent.what()).find("expected table") != std::string_view::npos,
        "Invalid parent type was not described");

    const auto path = ExpectError<Error>([&] { (void)config.Get("missing[invalid]", 0); });
    Require(path.Code() == Error::Kind::INVALID_PATH, "Malformed lookup path used a fallback");
    const auto index = ExpectError<Error>([&] { (void)config.Get("list[0", 0); });
    Require(index.Code() == Error::Kind::INVALID_PATH, "Unclosed array index was accepted");
}

/**
 * @brief Verify diagnostics and atomic replacement across failed loads.
 */
void TestLoads() {
    using Error = XOS::TomlError;
    const FixtureDirectory fixture;
    const auto             file = fixture.path_ / u8"config-\u4E2D.toml";

    WriteFile(file, "\xEF\xBB\xBF# header\r\nname = \"\\u4E2D\"\r\n");
    auto       config = XOS::Toml::FromFile(file);
    const auto name   = config.Get("name");
    Require(name == "\xE4\xB8\xAD", "File lookup must decode UTF-8 and TOML escapes");

    const auto value = ExpectError<Error>([&] { (void)config.Require<int>("name"); });
    Require(
        std::string_view(value.what()).find(".toml:2:8") != std::string_view::npos,
        "Invalid setting must report its source file and location");

    WriteFile(file, "name = 'new'\nname = 'duplicate'\n");
    const auto syntax = ExpectError<Error>([&] { config.LoadFile(file); });
    Require(syntax.Code() == Error::Kind::SYNTAX, "Malformed file lost its error category");
    Require(
        std::string_view(syntax.what()).find(".toml:2:") != std::string_view::npos,
        "Malformed file must report its path and line");
    const auto absent =
        ExpectError<Error>([&] { config.LoadFile(fixture.path_ / "missing.toml"); });
    Require(absent.Code() == Error::Kind::FILE, "A missing file must report a file error");
    Require(config.Status() == XOS::Toml::LoadStatus::IO_ERROR, "A missing file lost its status");
    auto invalid = file.native();
    invalid.push_back(std::filesystem::path::value_type{});
    const auto invalidPath = ExpectError<Error>([&] { config.LoadFile(invalid); });
    Require(
        invalidPath.Code() == Error::Kind::FILE &&
            config.Status() == XOS::Toml::LoadStatus::INVALID_INPUT,
        "A path with an embedded null byte was accepted");
    const auto directory = ExpectError<Error>([&] { config.LoadFile(fixture.path_); });
    Require(directory.Code() == Error::Kind::FILE, "A directory must report a file error");
    const auto text = ExpectError<Error>([&] { config.Load("name = ["); });
    Require(text.Code() == Error::Kind::SYNTAX, "Malformed text lost its error category");
    Require(config.Get("name") == name, "Failed loads must preserve prior values and views");

    // Put the final assignment past the read buffer boundary.
    WriteFile(file, "#" + std::string(16 * 1024, ' ') + "\nname = 'replacement'");
    config.LoadFile(file);
    Require(config.Get("name") == "replacement", "Reload must read the current file contents");
    WriteFile(file, "");
    config.LoadFile(file);
    Require(!config.Find("name"), "Loading an empty file must clear prior entries");
    config.Load("name = 'new'");
    config.Load("");
    Require(!config.Find("name"), "Loading empty text must clear prior entries");
}

}  // namespace

/**
 * @brief Run the exception and local file tests from the shared test entry point.
 */
void TestDesktopToml() {
    TestLookups();
    TestLookupErrors();
    TestLoads();
}
