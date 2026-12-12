/**
 * @file inspect.cc
 * @brief Loads and validates an XCOM module and prints its registered classes.
 */

#include "../loader.h"
#include "../status.h"
#include "common/json/codec.h"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <utility>

namespace XOS::Xcom::Tools {
namespace {

/**
 * @brief Print the existing human-readable module descriptor.
 * @param id Module UUID.
 * @param classes Class metadata in registration order.
 */
void PrintText(const Id& id, const std::vector<ClassInfo>& classes) {
    std::printf("Module %s (ABI %u)\n", FormatId(id).data(), XCOM_ABI_VERSION);
    for (const auto& entry : classes) {
        std::printf("  %s\n", FormatId(entry.id_).data());
        for (const auto& contract : entry.contracts_) {
            std::printf("    %s\n", contract.c_str());
        }
    }
}

/**
 * @brief Emit the descriptor as JSON for inventory tools and build checks.
 * @param id Module UUID.
 * @param classes Class metadata in registration order.
 * @return Zero on success or one if the descriptor cannot be reported as UTF-8 JSON.
 */
int PrintJson(const Id& id, const std::vector<ClassInfo>& classes) {
    using Common::Value;
    Value::Array entries;
    entries.reserve(classes.size());
    for (const auto& entry : classes) {
        Value::Array contracts;
        contracts.reserve(entry.contracts_.size());
        for (const auto& name : entry.contracts_) {
            contracts.emplace_back(name);
        }
        Value::Object item;
        item.entries_.emplace("cid", Value(FormatId(entry.id_).data()));
        item.entries_.emplace("contracts", Value(std::move(contracts)));
        entries.emplace_back(std::move(item));
    }
    Value::Object module;
    module.entries_.emplace("abi_version", Value(static_cast<std::int64_t>(XCOM_ABI_VERSION)));
    module.entries_.emplace("module_id", Value(FormatId(id).data()));
    module.entries_.emplace("classes", Value(std::move(entries)));
    const auto serialized = Common::WriteJson(Value(std::move(module)));
    if (!serialized) {
        const auto error = serialized.GetError();
        std::fprintf(
            stderr,
            "XCOM JSON output failed: %.*s\n",
            static_cast<int>(error.size()),
            error.data());
        return 1;
    }
    std::puts(serialized.GetValue().c_str());
    return 0;
}

/**
 * @brief Load and describe an XCOM module in the chosen format.
 * @param path Native file path to inspect.
 * @param json Whether to emit machine-readable JSON.
 * @return Zero after inspection or one on a loader or reporting error.
 */
int Inspect(const std::filesystem::path& path, bool json) {
    Loader      loader;
    std::string diagnostic;
    const auto  loaded = loader.Load(path, &diagnostic);
    if (loaded != XCOM_OK) {
        std::fprintf(
            stderr, "XCOM load failed (%s, %d)", StatusName(loaded), static_cast<int>(loaded));
        if (!diagnostic.empty()) {
            std::fprintf(stderr, ": %s", diagnostic.c_str());
        }
        std::fputc('\n', stderr);
        return 1;
    }

    std::vector<ClassInfo> classes;
    const auto             enumerated = loader.GetClasses(classes);
    if (enumerated != XCOM_OK) {
        std::fprintf(
            stderr,
            "XCOM enumeration failed (%s, %d)\n",
            StatusName(enumerated),
            static_cast<int>(enumerated));
        return 1;
    }
    const auto id = loader.GetModuleId();
    if (json) {
        return PrintJson(id, classes);
    }
    PrintText(id, classes);
    return 0;
}

/**
 * @brief Parse the native arguments and report any inspection error.
 * @tparam Char Native command-line character type.
 * @param argc Number of command-line arguments.
 * @param argv Program name and inspection arguments.
 * @return Process exit status.
 */
template <class Char>
int Run(int argc, Char** argv) {
    try {
        const bool help = argc == 2 && std::filesystem::path(argv[1]) == "--help";
        const bool json = argc == 3 && std::filesystem::path(argv[1]) == "--json";
        if (help || (!json && (argc != 2 || std::filesystem::path(argv[1]) == "--json"))) {
            std::fprintf(
                stderr,
                "Usage: xcom_inspect [--json] <native-library>\n"
                "Loads the image and calls its XCOM entry point.\n");
            return help ? 0 : 2;
        }
        return Inspect(argv[json ? 2 : 1], json);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "xcom_inspect: %s\n", error.what());
        return 1;
    }
}

}  // namespace
}  // namespace XOS::Xcom::Tools

#if defined(_WIN32) && !defined(__CYGWIN__)
/**
 * @brief Inspect a native module path using Windows Unicode arguments.
 * @param argc Number of arguments.
 * @param argv UTF-16 argument strings.
 * @return Command exit status.
 */
int wmain(int argc, wchar_t** argv) {
    return XOS::Xcom::Tools::Run(argc, argv);
}
#else
/**
 * @brief Inspect a native module path using POSIX arguments.
 * @param argc Number of arguments.
 * @param argv Native argument strings.
 * @return Command exit status.
 */
int main(int argc, char** argv) {
    return XOS::Xcom::Tools::Run(argc, argv);
}
#endif
