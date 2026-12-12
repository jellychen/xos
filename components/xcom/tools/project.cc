/**
 * @file project.cc
 * @brief Creates a buildable XCOM project in a new directory.
 */

#include "project.h"

#include "interface-spec.h"
#include "tool-files.h"
#include "common/functional/scope-exit.h"

#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace XOS::Xcom::Tools {

namespace {

/**
 * @brief Relative SDK directory that contains the importer and project template.
 */
constexpr std::string_view kShare = "share/xcom";

/**
 * @brief Check for the installed SDK files needed by the starter.
 * @param root Candidate package prefix.
 * @return True when the importer and public include directory are present.
 */
[[nodiscard]] bool IsSdk(const std::filesystem::path& root) {
    std::error_code error;
    return std::filesystem::is_regular_file(root / kShare / "sdk-import.lua", error) &&
           std::filesystem::is_regular_file(root / "include/components/xcom/xcom.h", error);
}

/**
 * @brief Locate the package containing the running generator or its symlink target.
 * @param executable Candidate executable path.
 * @return Package prefix or an empty path when this binary is outside an installed SDK.
 */
[[nodiscard]] std::filesystem::path InstalledSdk(const std::filesystem::path& executable) {
    std::error_code error;
    const auto      file = std::filesystem::canonical(executable, error);
    if (!error) {
        const auto prefix = file.parent_path().parent_path();
        if (IsSdk(prefix)) {
            return prefix;
        }
    }
    return {};
}

/**
 * @brief Select an explicit, environment-configured or colocated SDK.
 * @param sdk Optional user-supplied package prefix.
 * @param executable Invocation path of xcom_idl.
 * @return Absolute prefix with headers and an importer.
 */
[[nodiscard]] std::filesystem::path FindSdk(
    const std::filesystem::path& sdk,
    const std::filesystem::path& executable) {
    const auto* environment = std::getenv("XCOM_SDK");
    const auto  configured =
        !sdk.empty() ? sdk : std::filesystem::path(environment ? environment : "");
    if (!configured.empty()) {
        if (!IsSdk(configured)) {
            throw std::runtime_error("invalid XCOM SDK directory " + PathText(configured));
        }
        return std::filesystem::canonical(configured);
    }
    if (auto prefix = InstalledSdk(executable); !prefix.empty()) {
        return prefix;
    }
    // A PATH invocation may pass just the basename as argv[0].
    const auto* path = std::getenv("PATH");
    if (!executable.has_parent_path() && path) {
#if defined(_WIN32) && !defined(__CYGWIN__)
        constexpr char kSeparator = ';';
#else
        constexpr char kSeparator = ':';
#endif
        std::string_view search(path);
        for (;;) {
            const auto split = search.find(kSeparator);
            if (auto prefix =
                    InstalledSdk(std::filesystem::path(search.substr(0, split)) / executable);
                !prefix.empty()) {
                return prefix;
            }
            if (split == std::string_view::npos) {
                break;
            }
            search.remove_prefix(split + 1);
        }
    }
    throw std::runtime_error("cannot find the XCOM SDK. Pass --sdk <directory> or set XCOM_SDK.");
}

/**
 * @brief Quote a UTF-8 path as a Lua string literal.
 * @param value Path to embed in the new project's settings.
 * @return A Lua expression preserving every byte of the path.
 */
[[nodiscard]] std::string LuaLiteral(std::string_view value) {
    std::string literal = "\"";
    for (const auto character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 32 || byte == 127) {
            literal += '\\';
            literal += static_cast<char>('0' + byte / 100);
            literal += static_cast<char>('0' + (byte / 10) % 10);
            literal += static_cast<char>('0' + byte % 10);
        } else {
            if (character == '"' || character == '\\') {
                literal += '\\';
            }
            literal += character;
        }
    }
    return literal + '"';
}

/**
 * @brief Protect a generated SDK path from CMake variable and escape processing.
 * @param root Canonical SDK path.
 * @return Bracket argument with a delimiter that cannot occur inside this path.
 */
[[nodiscard]] std::string CMakeLiteral(const std::filesystem::path& root) {
    const auto        path = root.generic_u8string();
    const std::string value(reinterpret_cast<const char*>(path.data()), path.size());
    std::string       separator = "=";
    while (value.find("]" + separator) != std::string::npos) {
        separator += '=';
    }
    return "[" + separator + "[" + value + "]" + separator + "]";
}

/**
 * @brief Fill all occurrences of one marker in a packaged project template.
 * @param text Template contents to update.
 * @param marker Nonempty placeholder to replace.
 * @param value Already escaped replacement.
 * @return Filled source file.
 */
[[nodiscard]] std::string
FillTemplate(std::string text, std::string_view marker, std::string_view value) {
    auto offset = text.find(marker);
    if (offset == std::string::npos) {
        throw std::runtime_error("invalid starter template placeholder " + std::string(marker));
    }
    do {
        text.replace(offset, marker.size(), value);
        offset = text.find(marker, offset + value.size());
    } while (offset != std::string::npos);
    return text;
}

/**
 * @brief Generate independent interface and class IDs and write the shared ABI names.
 * @param directory Private staging directory.
 * @param moduleId UUID of the new plugin module.
 * @param scope C++ namespace unique to the new starter.
 * @param suffix UUID prefix used by the header guard.
 */
void WriteComponentFiles(
    const std::filesystem::path& directory,
    const std::string&           moduleId,
    const std::string&           scope,
    const std::string&           suffix) {
    const auto     interfaceId = NewUuid();
    const auto     classId     = NewUuid();
    const auto     contract    = "@xcom.starter/" + moduleId + "/counter;1";
    const auto     guard       = "XCOM_STARTER_" + suffix + "_COMPONENT_IDS_H";
    constexpr auto kIdl        = R"json({
  "namespace": "@XCOM_NAMESPACE@",
  "name": "Counter",
  "iid": "@XCOM_IID@",
  "methods": [
    {
      "name": "Add",
      "returns": "u32",
      "params": [{"name": "amount", "type": "u32"}]
    }
  ]
}
)json";
    WriteText(
        directory / "counter.xcom",
        FillTemplate(FillTemplate(kIdl, "@XCOM_IID@", interfaceId), "@XCOM_NAMESPACE@", scope));
    WriteText(
        directory / "component-ids.h",
        "/**\n * @file component-ids.h\n * @brief Identifies the starter plugin and class.\n */\n"
        "\n#ifndef " +
            guard + "\n#define " + guard +
            "\n"
            "\n#include \"components/xcom/id.h\"\n\nnamespace " +
            scope +
            " {\n"
            "\n/**\n * @brief UUID of this plugin module.\n */\n"
            "inline constexpr auto kModuleId = XOS::Xcom::MakeId(\"" +
            moduleId +
            "\");\n"
            "\n/**\n * @brief Class UUID of the counter.\n */\n"
            "inline constexpr auto kCounterClassId = XOS::Xcom::MakeId(\"" +
            classId +
            "\");\n"
            "\n/**\n * @brief Contract alias used by the host to activate the class.\n */\n"
            "inline constexpr char kCounterContract[] =\n    \"" +
            contract +
            "\";\n"
            "\n}  // namespace " +
            scope + "\n\n#endif  // " + guard + "\n");
    Generate(directory / "counter.xcom", directory, false);
}

}  // namespace

/**
 * @brief Populate a staging directory and publish a complete new starter project.
 * @param destination New project directory to create.
 * @param sdk Optional explicit installed SDK path.
 * @param executable Invocation path used for SDK discovery.
 */
void InitProject(
    const std::filesystem::path& destination,
    const std::filesystem::path& sdk,
    const std::filesystem::path& executable) {
    if (destination.empty()) {
        throw std::runtime_error("the project directory cannot be empty");
    }
    auto project = std::filesystem::absolute(destination).lexically_normal();
    if (!project.has_filename()) {
        project = project.parent_path();
    }
    if (std::filesystem::exists(std::filesystem::symlink_status(project))) {
        throw std::runtime_error("project directory already exists: " + PathText(project));
    }

    const auto root    = FindSdk(sdk, executable);
    const auto starter = root / kShare / "starter";
    std::filesystem::create_directories(project.parent_path());
    const auto staging = project.parent_path() / (".xcom-init-" + NewUuid());
    if (!std::filesystem::create_directory(staging)) {
        throw std::runtime_error("cannot reserve a staging directory at " + PathText(staging));
    }
    const Common::ScopeExit cleanup([&staging]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(staging, ignored);
    });
    // Keep unrelated starter projects' generated names and contract aliases distinct.
    const auto moduleId    = NewUuid();
    const auto suffix      = moduleId.substr(0, 8) + moduleId.substr(9, 4);
    const auto scope       = "XcomStarter" + suffix;
    auto       guardSuffix = suffix;
    for (auto& character : guardSuffix) {
        if (character >= 'a' && character <= 'f') {
            character = static_cast<char>(character - ('a' - 'A'));
        }
    }
    constexpr const char* kFiles[]{"host.cc", "plugin.cc"};
    for (const auto* file : kFiles) {
        WriteText(staging / file, FillTemplate(ReadText(starter / file), "XcomStarter", scope));
    }
    WriteText(
        staging / "counter-impl.h",
        FillTemplate(
            FillTemplate(ReadText(starter / "counter-impl.h"), "XcomStarter", scope),
            "XCOM_STARTER_COUNTER_IMPL_H",
            "XCOM_STARTER_" + guardSuffix + "_COUNTER_IMPL_H"));
    std::filesystem::copy_file(starter / "plugin.def", staging / "plugin.def");
    auto cmake = ReadText(starter / "CMakeLists.txt");
    auto xmake = ReadText(starter / "xmake.lua.in");
    for (auto* text : {&cmake, &xmake}) {
        if (text->find("XcomStarterEntry") != std::string::npos) {
            *text = FillTemplate(std::move(*text), "XcomStarterEntry", scope + "Entry");
        }
    }
    /*
     * Older SDK templates already rely on the consumer's CMAKE_PREFIX_PATH.
     */
    if (cmake.find("@XCOM_SDK@") != std::string::npos) {
        cmake = FillTemplate(std::move(cmake), "@XCOM_SDK@", CMakeLiteral(root));
    }
    WriteText(staging / "CMakeLists.txt", cmake);
    WriteText(
        staging / "xmake.lua",
        FillTemplate(std::move(xmake), "@XCOM_SDK@", LuaLiteral(PathText(root))));
    WriteComponentFiles(staging, moduleId, scope, guardSuffix);

    if (std::filesystem::exists(std::filesystem::symlink_status(project))) {
        throw std::runtime_error("project directory already exists: " + PathText(project));
    }
    std::filesystem::rename(staging, project);
}

}  // namespace XOS::Xcom::Tools
