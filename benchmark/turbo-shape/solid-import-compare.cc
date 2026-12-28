/**
 * @file solid-import-compare.cc
 * @brief Replays SolidCraft STEP checks and tests cross-language cache exchange.
 */

#include "solid/io/geometry.h"
#include "solid/io/import-check-run.h"
#include "solid/io/import-deflate.h"
#include "solid/io/import-store.h"
#include "solid/runtime/runtime.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {

using namespace XOS::TS::Solid;
namespace Fs = std::filesystem;

/**
 * @brief Checks an invariant in optimized builds.
 * @param ok Condition to enforce.
 * @param message Diagnostic on failure.
 */
void Require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Constructs the same identity strings as the pinned Rust driver.
 * @param i Fixture index.
 * @return UTF-8 identity with JSON control characters where applicable.
 */
std::string Identity(std::size_t i) {
    switch (i % 4) {
    case 0:  return {};
    case 1:  return "build/1";
    case 2:  return "产品\"\\\t\b\n\r\f";
    default: return std::string(1, static_cast<char>(i / 4 % 32));
    }
}

/**
 * @brief Exercises exact source bytes, rigor, selection, healing and SHA-256 padding.
 */
void Keys() {
    for (std::size_t i = 0; i < 10000; ++i) {
        /*
         * Exercise both absent and maximal selections without passing through a
         * floating-point JSON number.
         */
        const ImportStore          store({}, Identity(i));
        std::optional<std::size_t> body;
        if (i % 3 == 1) {
            body = i / 3;
        } else if (i % 3 == 2) {
            body = std::numeric_limits<std::size_t>::max();
        }
        const auto previous = Runtime::SetThreadRigor(i % 7 < 3 ? Rigor::FAST : Rigor::CERTIFIED);
        std::cout << store.Key(std::string(i % 1027, 'X'), body, i % 5 < 2) << '\n';
        (void)Runtime::SetThreadRigor(previous);
    }
}

/**
 * @brief Makes one valid body with an ordered set of failed definitions.
 * @param failures Number of empty body handles.
 * @return Input for task state comparisons.
 */
Geometry Fixture(std::size_t failures) {
    static const Body box = Box({2., 3., 4.});
    Geometry          geometry;
    geometry.status_ = ReadStatus::SUCCESS;
    geometry.bodies_.resize(failures);
    geometry.bodies_.push_back(box);
    return geometry;
}

/**
 * @brief Prints matching lifecycle fields for the original running_for_tests driver.
 */
void Checks() {
    const ImportCheckRun empty;
    std::cout << empty.IsRunning() << ' ' << empty.Issues()->size() << ' ' << empty.Wait()->size()
              << '\n';
    for (std::size_t i = 0; i < 4096; ++i) {
        auto [run, task] = ImportCheckRun::Prepare(Fixture(i % 7));
        auto shared      = run;
        if (i % 5 == 0) {
            shared.Cancel();
        }
        std::cout << (run == shared) << ' ' << run.IsRunning() << ' ' << !shared.Issues() << ' ';
        task();
        if (i % 5 == 1) {
            run.Cancel();
        }
        const auto findings = shared.Issues();
        const auto settled  = run.Wait();
        std::cout << run.IsRunning() << ' ' << shared.Stopped() << ' ' << findings->size() << ' '
                  << (settled ? static_cast<int>(settled->size()) : -1) << ' '
                  << (settled == findings) << '\n';
    }
}

/**
 * @brief Generates binary data covering empty, overlapping, periodic and incompressible input.
 * @param i Case index.
 * @return Raw uncompressed bytes.
 */
std::string Payload(std::size_t i) {
    const auto    size = i < 8
                             ? std::array<std::size_t, 8>{0, 1, 2, 3, 65535, 65536, 131071, 1048576}[i]
                             : (i * 601) % 4093;
    std::string   bytes(size, '\0');
    std::uint32_t state = static_cast<std::uint32_t>(i + 1);
    for (std::size_t j = 0; j < size; ++j) {
        state            = state * 1664525u + 1013904223u;
        const auto value = i % 4 == 0   ? 0u
                           : i % 4 == 1 ? j % 251
                           : i % 4 == 2 ? (state >> 28)
                                        : (state >> 24);
        bytes[j]         = static_cast<char>(value);
    }
    return bytes;
}

/**
 * @brief Keeps or consumes one side of a two-way Rust and C++ exchange.
 * @param directory Temporary entry directory shared by both processes.
 * @param write True for the producer.
 */
void Exchange(const Fs::path& directory, bool write) {
    const ImportStore store(directory, "step-test");
    Require(store.Identity() == "step-test", "identity");
    for (std::size_t i = 0; i < 128; ++i) {
        auto key = store.Key("entry " + std::to_string(i));
        if (i == 0) {
            key.assign(64, 'A');
        }
        const auto bytes = Payload(i);
        if (write) {
            Require(store.Write(key, bytes), "write");
        } else {
            Require(store.Read(key) == bytes, "read");
        }
    }
    const std::string invalid(64, 'g');
    Require(!store.Write(invalid, "bad") && !store.Read(invalid), "invalid key");
    std::cout << store.Identity() << " 128\n";
}

/**
 * @brief Emits length-delimited input and output pairs for a second DEFLATE reader.
 */
void Streams() {
    for (std::size_t i = 0; i < 4096; ++i) {
        const auto bytes  = Payload(i);
        const auto packed = Detail::DeflateImport(bytes);
        std::cout << bytes.size() << ' ' << packed.size() << '\n' << bytes << packed;
    }
}

/**
 * @brief Tests the local B-rep integration, stop propagation and shared waits.
 */
void CheckGeometry() {
    auto geometry             = Fixture(2);
    geometry.assembly_.parts_ = {
        { "first",    {0},                                                   {}},
        {"second", {1, 2},                                                   {}},
        {  "root",     {}, {{0, glm::dmat4(1.), "a"}, {0, glm::dmat4(1.), "b"}}}
    };
    auto [run, task] = ImportCheckRun::Prepare(geometry);
    geometry         = {};

    /*
     * The source has already been cleared. All waiters must still receive the
     * same immutable vector, including occurrence counts from the snapshot.
     */
    std::array<ImportCheckRun::Result, 8> answers;
    std::vector<std::thread>              readers;
    for (auto& result : answers) {
        readers.emplace_back([run, &result] { result = run.Wait(); });
    }
    task();
    for (auto& reader : readers) {
        reader.join();
    }
    const auto issues = run.Wait();
    for (const auto& answer : answers) {
        Require(answer == issues, "shared result");
    }
    Require(
        issues && issues->size() == 2 && issues->at(0).part_ == "first" &&
            issues->at(1).part_ == "second" &&
            issues->at(0).kind_ == ImportIssueKind::NEEDS_REPAIR && issues->at(0).times_ == 2 &&
            issues->at(1).times_ == 1,
        "body order");
    Require(
        ImportCheckRun::Start(geometry).Wait()->at(0).kind_ == ImportIssueKind::FILE,
        "invalid document");
    geometry                  = Fixture(0);
    geometry.assembly_.parts_ = {
        {"bad", {9}, {}}
    };
    Require(
        ImportCheckRun::Start(geometry).Wait()->at(0).kind_ == ImportIssueKind::FILE,
        "bad assembly");
    geometry.status_ = ReadStatus::CANCELLED;
    Require(!ImportCheckRun::Start(geometry).Wait(), "cancelled import");
    auto [abandoned, unused] = ImportCheckRun::Prepare(Fixture(1));
    unused                   = {};
    Require(abandoned.Stopped() && !abandoned.Wait(), "broken queue");
    const CancelToken token;
    const WorkScope   scope(token);
    auto [inherited, queued] = ImportCheckRun::Prepare(Fixture(3));
    token.Cancel();
    queued();
    Require(!inherited.Wait() && inherited.Issues()->empty(), "parent cancellation");
}

/**
 * @brief Replaces the same key from different handles without allowing partial reads.
 * @param directory An isolated cache dedicated to this race.
 */
void ConcurrentStore(const Fs::path& directory) {
    const ImportStore store(directory, "concurrency");
    const auto        key = store.Key("concurrent");
    const std::array  payloads{Payload(10), Payload(11), Payload(12), Payload(13)};
    Require(store.Write(key, payloads.front()), "initial publication");

    /*
     * Each writer owns a separate cache handle. Distinct compressed lengths expose
     * size and open races during atomic replacement.
     */
    std::array<std::future<void>, 4> writers;
    for (std::size_t i = 0; i < writers.size(); ++i) {
        writers[i] = std::async(std::launch::async, [&, store, i] {
            for (unsigned j = 0; j < 64; ++j) {
                Require(store.Write(key, payloads[i]), "concurrent publication");
                const auto hit = store.Read(key);
                Require(hit && std::ranges::find(payloads, *hit) != payloads.end(), "torn read");
            }
        });
    }
    for (auto& writer : writers) {
        writer.get();
    }
    Require(
        std::distance(Fs::directory_iterator(directory), Fs::directory_iterator()) == 1,
        "temporary entry");
}

/**
 * @brief Checks path rejection, invalid streams, LRU eviction and complete replacement.
 * @param directory New disposable directory owned exclusively by this test.
 */
void Smoke(const Fs::path& directory) {
    Require(Fs::create_directory(directory), "need fresh test directory");
    const ImportStore store(directory, "ts-step-document-v1");
    const auto        key  = store.Key("body");
    const auto        path = directory / (key + ".step-import");
    std::string       bytes;
    Require(SaveGeometry(Box({2., 3., 4.}), GeometryFormat::STEP, bytes), "serialize");
    Require(store.Write(key, bytes), "publish STEP");
    const auto hit = store.Read(key);
    Require(hit && *hit == bytes, "STEP bytes");
    const auto geometry = LoadGeometry(*hit, GeometryFormat::STEP);
    Require(
        geometry && geometry.bodies_.size() == 1 && ImportCheckRun::Start(geometry).Wait()->empty(),
        "reloaded STEP");
    for (const auto& bad : std::array<std::string, 6>{
             "",
             key.substr(1),
             key + "a",
             "../" + key.substr(3),
             key.substr(1) + '\0',
             std::string(64, 'z')}) {
        Require(!store.Read(bad) && !store.Write(bad, "bad"), "invalid key");
    }
    Require(
        !ImportStore(directory, "x", 1).Write(key, "too large") && store.Read(key) == bytes,
        "budget preserved");
    const ImportStore invalid(directory / ".." / "invalid", "invalid");
    Require(!invalid.Write(key, bytes) && !invalid.Read(key), "invalid path");
    const ImportStore embedded(directory / std::string("path\0bad", 8), "invalid");
    Require(!embedded.Write(key, bytes) && !embedded.Read(key), "embedded NUL");

    /*
     * An untrusted cache entry must not cause a read or replacement of its target.
     */
    const auto target = directory / "external";
    Fs::rename(path, target);
    Fs::create_symlink(Fs::absolute(target), path);
    Require(!store.Read(key) && !store.Write(key, "bad") && Fs::is_symlink(path), "symlink");
    Fs::remove(path);
    Fs::create_directory(path);
    Require(!store.Read(key) && !store.Write(key, "bad"), "directory");
    Fs::remove(path);
    std::ofstream(path, std::ios::binary) << "broken";
    Require(!store.Read(key), "corrupt");
    Require(store.Write(key, bytes), "replacement");
    Fs::resize_file(path, Fs::file_size(path) - 1);
    Require(!store.Read(key), "truncation");
    Require(store.Write(key, bytes), "restore");
    std::ofstream(path, std::ios::app | std::ios::binary) << 'X';
    Require(!store.Read(key), "trailing");
    const auto sub = directory / "lru";

    /*
     * One literal takes three packed bytes. The budget permits exactly two entries.
     * Age one explicitly to avoid filesystem clock resolution assumptions.
     */
    const ImportStore tiny(sub, "budget", 6);
    const auto        b = store.Key("b");
    const auto        c = store.Key("c");
    Require(tiny.Write(key, "A") && tiny.Write(b, "B"), "two entries");
    Fs::last_write_time(
        sub / (b + ".step-import"), Fs::file_time_type::clock::now() - std::chrono::hours(1));
    Require(
        tiny.Read(key) == "A" && tiny.Write(c, "C") && !tiny.Read(b) && tiny.Read(key) == "A" &&
            tiny.Read(c) == "C",
        "eviction");
    const ImportStore large(directory / "many", "count");
    for (std::size_t i = 0; i < 505; ++i) {
        Require(large.Write(large.Key(std::to_string(i)), "data"), "many entries");
    }
    Require(
        std::distance(Fs::directory_iterator(directory / "many"), Fs::directory_iterator()) == 500,
        "entry cap");
    ConcurrentStore(directory / "concurrent");
    CheckGeometry();
    std::cout << "ok\n";
}

}

/**
 * @brief Runs one deterministic part of the independent comparison.
 * @param argc Number of command-line arguments.
 * @param argv Command name and an optional temporary directory.
 * @return Zero after a complete run.
 */
int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            return 2;
        }
        const std::string_view command = argv[1];
        if (command == "keys") {
            Keys();
        } else if (command == "checks") {
            Checks();
        } else if (command == "streams") {
            Streams();
        } else if (argc == 3 && (command == "read" || command == "write")) {
            Exchange(argv[2], command == "write");
        } else if (argc == 3 && command == "smoke") {
            Smoke(argv[2]);
        } else {
            return 2;
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
