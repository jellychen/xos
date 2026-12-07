/**
 * @file ini-tests.cc
 * @brief Verifies INI lookups and replacement from both supported inputs.
 */

#include "components/ini/ini.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace {

/**
 * @brief Throw for a failed check in both debug and release builds.
 * @param condition Condition that must hold.
 * @param message Diagnostic for a false condition.
 * @throws std::runtime_error If the condition is false.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check the expected exception type for a failed load.
 * @param operation Load expected to fail.
 * @return The diagnostic from the expected exception.
 * @throws std::runtime_error If the load succeeds.
 */
template <typename Error, typename Operation>
std::string ExpectError(Operation&& operation) {
    try {
        std::forward<Operation>(operation)();
    } catch (const Error& error) {
        return error.what();
    }
    throw std::runtime_error("Invalid load succeeded");
}

/**
 * @brief Owns a fresh test fixture directory for the duration of a test.
 */
struct FixtureDirectory {
    /**
     * @brief Create a directory and require exclusive ownership of it.
     */
    FixtureDirectory() {
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / ("xos-ini-tests-" + std::to_string(id));
        Require(std::filesystem::create_directory(path_), "Fixture directory already exists");
    }

    /**
     * @brief Remove the fixture even after a test failure.
     */
    ~FixtureDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    /**
     * @brief Path of the directory created for the test.
     */
    std::filesystem::path path_;
};

/**
 * @brief Replace the fixture contents and report write or close errors.
 * @param path Path inside the fixture directory.
 * @param contents Bytes to write.
 * @throws std::ios_base::failure If the fixture cannot be written.
 */
void WriteFile(const std::filesystem::path& path, std::string_view contents) {
    std::ofstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(path, std::ios::binary);
    stream << contents;
    stream.close();
}

/**
 * @brief Exercise text parsing, owned storage, defaults and failed replacement.
 */
void TestMemory() {
    XOS::Ini ini;
    Require(!ini.Get("mode"), "A new configuration must be empty");
    ini.Load(
        std::string(
            "\xEF\xBB\xBF; header\r\n"
            " mode = release \r\n"
            "\t# ignored\r\n"
            " [ network ] \r\n"
            " host = first.example \r\n"
            " port = 8080 \r\n"
            " empty = \r\n"
            " endpoint = https://example.org/?a=b;c=d#anchor \r\n"
            "[other]\r\n"
            "host=other.example\r\n"
            "[network]\r\n"
            "host=latest.example"));

    Require(ini.Get("mode") == "release", "Global keys must be readable after input expires");
    Require(ini.Get("network", "host") == "latest.example", "The last duplicate key must win");
    Require(ini.Get("network", "port") == "8080", "Repeated sections must merge");
    Require(ini.Get("other", "host") == "other.example", "Sections must be independent");
    Require(
        ini.Get("network", "endpoint") == "https://example.org/?a=b;c=d#anchor",
        "Values must preserve punctuation after the separator");
    Require(
        ini.Get("Network", "host").value_or("localhost") == "localhost",
        "An absent section must use the supplied default");
    Require(!ini.Get("network", "absent"), "An absent key must return nullopt");
    Require(
        ini.Get("network", "empty").value_or("fallback").empty(),
        "An explicitly empty value must remain present");

    const auto mode = ini.Get("mode").value();
    const auto message =
        ExpectError<std::invalid_argument>([&] { ini.Load("mode = debug\n[missing bracket\n"); });
    Require(message.find("line 2") != std::string::npos, "Syntax errors must report the line");
    Require(mode == "release" && ini.Get("mode") == mode, "Failed loads must preserve views");

    ini.Load({});
    Require(!ini.Get("mode"), "An empty reload must clear the configuration");
}

/**
 * @brief Exercise index growth, byte offsets and ownership after a copy or move.
 */
void TestIndex() {
    XOS::Ini    ini;
    std::string source;
    for (int section = 0; section < 32; ++section) {
        source += "[section" + std::to_string(section) + "]\n";
        for (int key = 0; key < 32; ++key) {
            source += "key" + std::to_string(key) + '=' + std::to_string(section * 32 + key) + '\n';
        }
    }
    source += "[section0]\nkey0=overwritten\n";
    ini.Load(source);
    source.clear();

    XOS::Ini copy(ini);
    ini.Load("key=small");
    XOS::Ini assigned;
    assigned = ini;
    ini.Load("key=changed");
    Require(assigned.Get("key") == "small", "Copied inline-sized text must remain independent");
    Require(copy.Get("section0", "key0") == "overwritten", "Duplicates must resolve after growth");

    XOS::Ini moved(std::move(copy));
    Require(!copy.Get("section0", "key0"), "A moved-from configuration must be empty");
    for (int section = 0; section < 32; ++section) {
        const auto name = "section" + std::to_string(section);
        for (int key = 0; key < 32; ++key) {
            const auto expected =
                section == 0 && key == 0 ? "overwritten" : std::to_string(section * 32 + key);
            Require(
                moved.Get(name, "key" + std::to_string(key)) == expected,
                "Every entry must remain queryable after growth and move");
        }
        Require(!moved.Get(name, "missing"), "A probe for a missing key must stop");
    }

    using namespace std::string_view_literals;
    const auto error = ExpectError<std::invalid_argument>(
        [&] { assigned.Load("ok=true\n# embedded\0 byte\n"sv); });
    Require(error.find("line 2") != std::string::npos, "Null bytes must report their source line");
    Require(assigned.Get("key") == "small", "An invalid buffer must preserve the old snapshot");
}

/**
 * @brief Exercise file rereads, block boundaries and failed replacement.
 */
void TestFile() {
    const FixtureDirectory directory;
    const auto             path = directory.path_ / std::filesystem::path(u8"settings-配置.ini");
    const std::string      longValue(32 * 1024, 'x');
    WriteFile(path, "[app]\nvalue=" + longValue + "\nold=yes\n");

    XOS::Ini ini;
    ini.LoadFile(path);
    Require(ini.Get("app", "value") == longValue, "File reads must span multiple blocks");

    WriteFile(path, "[app]\nvalue=new");
    ini.LoadFile(path);
    Require(ini.Get("app", "value") == "new", "File reload must read the current contents");
    Require(!ini.Get("app", "old"), "A successful reload must discard removed keys");

    WriteFile(path, "[app]\nvalue=broken\n=missing key\n");
    ExpectError<std::invalid_argument>([&] { ini.LoadFile(path); });
    ExpectError<std::filesystem::filesystem_error>(
        [&] { ini.LoadFile(directory.path_ / "missing.ini"); });
    ExpectError<std::filesystem::filesystem_error>([&] { ini.LoadFile(directory.path_); });
    Require(ini.Get("app", "value") == "new", "Failed file loads must preserve the configuration");

    WriteFile(path, {});
    ini.LoadFile(path);
    Require(!ini.Get("app", "value"), "An empty file must clear the configuration");
}

}  // namespace

/**
 * @brief Run all INI checks and report the first failure.
 * @return Zero on success or one on failure.
 */
int main() {
    try {
        TestMemory();
        TestIndex();
        TestFile();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
