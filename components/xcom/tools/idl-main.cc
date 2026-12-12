/**
 * @file idl-main.cc
 * @brief Exposes native commands for XCOM UUIDs and interface generation.
 */

#include "interface-spec.h"
#include "project.h"
#include "tool-files.h"

#include <iostream>
#include <optional>
#include <stdexcept>

namespace XOS::Xcom::Tools {
namespace {

/**
 * @brief Print commands supported by the standalone compiler.
 * @param out Destination stream for the help text.
 */
void ShowUsage(std::ostream& out) {
    out << "Usage:\n"
           "  xcom_idl uuid\n"
           "  xcom_idl iid <interface.xcom>\n"
           "  xcom_idl init <new-directory> [--sdk <directory>]\n"
           "  xcom_idl generate <interface.xcom | directory> [--out-dir <directory>] [--check]\n"
           "\nGenerate writes both headers beside each input. Directories are nonrecursive.\n";
}

/**
 * @brief Dispatch a command using native command-line path strings.
 * @tparam Char Native command-line character type.
 * @param argc Number of arguments.
 * @param argv Native arguments including the program name.
 * @return Zero on success, 1 on operation failure, or 2 on invalid command usage.
 */
template <class Char>
int Run(int argc, Char** argv) {
    if (argc == 1 || (argc == 2 && std::filesystem::path(argv[1]) == "--help")) {
        ShowUsage(std::cout);
        return 0;
    }

    try {
        const std::filesystem::path command(argv[1]);
        if (command == "uuid" && argc == 2) {
            std::cout << NewUuid() << '\n';
            return 0;
        }
        if (command == "iid" && argc == 3) {
            std::cout << FormatId(ReadSpec(argv[2]).id_).data() << '\n';
            return 0;
        }
        if (command == "init" &&
            (argc == 3 || (argc == 5 && std::filesystem::path(argv[3]) == "--sdk"))) {
            const std::filesystem::path destination(argv[2]);
            const auto sdk = argc == 5 ? std::filesystem::path(argv[4]) : std::filesystem::path{};
            InitProject(destination, sdk, argv[0]);
            std::cout << "Created " << PathText(destination) << "\n"
                      << "Run xmake run -P . host from the new project directory.\n";
            return 0;
        }
        if (command == "generate" && argc >= 3) {
            const std::filesystem::path          source(argv[2]);
            std::optional<std::filesystem::path> destination;
            bool                                 check = false;
            for (int index = 3; index < argc; ++index) {
                const std::filesystem::path flag(argv[index]);
                if (flag == "--check" && !check) {
                    check = true;
                } else if (flag == "--out-dir" && !destination && index + 1 < argc) {
                    destination.emplace(argv[++index]);
                } else {
                    std::cerr << "xcom_idl: unexpected or incomplete option " << PathText(flag)
                              << '\n';
                    ShowUsage(std::cerr);
                    return 2;
                }
            }
            auto directory = destination.value_or(
                std::filesystem::is_directory(source) ? source : source.parent_path());
            Generate(source, directory.empty() ? std::filesystem::path(".") : directory, check);
            return 0;
        }
    } catch (const std::exception& error) {
        std::cerr << "xcom_idl: " << error.what() << '\n';
        return 1;
    }

    ShowUsage(std::cerr);
    return 2;
}

}  // namespace
}  // namespace XOS::Xcom::Tools

#if defined(_WIN32) && !defined(__CYGWIN__)
/**
 * @brief Start the tool with Windows Unicode command-line arguments.
 * @param argc Number of arguments.
 * @param argv Native UTF-16 argument strings.
 * @return Command exit status.
 */
int wmain(int argc, wchar_t** argv) {
    return XOS::Xcom::Tools::Run(argc, argv);
}
#else
/**
 * @brief Start the tool with native POSIX command-line arguments.
 * @param argc Number of arguments.
 * @param argv Native argument byte strings.
 * @return Command exit status.
 */
int main(int argc, char** argv) {
    return XOS::Xcom::Tools::Run(argc, argv);
}
#endif
