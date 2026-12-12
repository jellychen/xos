/**
 * @file rof-pack.cc
 * @brief Creates, lists and extracts ROF archives from the command line.
 */

#include "rof.h"
#ifndef XOS_ROF_UNSUPPORTED
#include "path.h"
#endif

#include <exception>
#include <iostream>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;
using XOS::Rof::Compression;

/**
 * @brief Print the available commands and their arguments.
 * @param output Stream receiving the usage text.
 */
void PrintUsage(std::ostream& output) {
    output << "Usage:\n"
              "  rof-pack [pack] <directory> [<output.rof>] [--compress|--no-compress]\n"
              "  rof-pack list <archive.rof> [<archive-directory>]\n"
              "  rof-pack dump <archive.rof> [<new-directory>]\n";
}

#ifdef XOS_ROF_UNSUPPORTED
/**
 * @brief Keep help available without resolving any native path on unsupported systems.
 * @tparam Char Native command-line character type.
 * @param argc Argument count including the program name.
 * @param argv Native command-line arguments.
 * @return Zero for help, two for missing arguments or one for an unsupported operation.
 */
template <class Char>
int Run(int argc, Char** argv) {
    if (argc < 2) {
        PrintUsage(std::cerr);
        return 2;
    }

    /*
     * Some WASI runtimes expose path storage but omit filesystem comparisons.
     */
    const std::basic_string_view<Char> command(argv[1]);
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (command == L"--help" || command == L"-h") {
#else
    if (command == "--help" || command == "-h") {
#endif
        PrintUsage(std::cout);
        return 0;
    }
    std::cerr << "rof-pack: unsupported\n";
    return 1;
}
#else
/**
 * @brief Report an I/O or archive failure to the caller.
 * @param error Error reported by the library or native filesystem.
 * @return Process exit status for an operation failure.
 */
int ReportError(std::error_code error) {
    if (error == std::errc::operation_not_supported) {
        std::cerr << "rof-pack: unsupported\n";
        return 1;
    }
    std::cerr << "rof-pack: " << error.message() << '\n';
    return 1;
}

/**
 * @brief Print a path as UTF-8 without embedding control characters.
 * @param path Native or archive-relative path to print.
 */
void PrintPath(const fs::path& path) {
    const auto                 utf8 = path.generic_u8string();
    constexpr std::string_view kHex = "0123456789abcdef";
    for (const auto byte : XOS::Rof::Detail::Utf8Bytes(utf8)) {
        const auto value = static_cast<unsigned char>(byte);
        if (byte == '\\' || value < 32 || value == 127) {
            std::cout << "\\x" << kHex[value >> 4] << kHex[value & 15];
        } else {
            std::cout.put(byte);
        }
    }
}

/**
 * @brief Run a pack command with optional compression and destination arguments.
 * @param arguments Native command-line arguments after the command.
 * @return Zero on success, one for an operation error or two for invalid arguments.
 */
int RunPack(std::span<const fs::path> arguments) {
    std::vector<fs::path>      paths;
    std::optional<Compression> compression;
    bool                       parseOptions = true;
    for (const auto& argument : arguments) {
        if (parseOptions && argument == "--") {
            parseOptions = false;
            continue;
        }
        if (parseOptions && (argument == "--help" || argument == "-h")) {
            PrintUsage(std::cout);
            return 0;
        }
        if (parseOptions && (argument == "--compress" || argument == "--no-compress")) {
            if (compression) {
                return 2;
            }
            compression = argument == "--compress" ? Compression::ZLIB : Compression::NONE;
        } else if (parseOptions && !argument.empty() && argument.native().front() == '-') {
            return 2;
        } else {
            paths.push_back(argument);
        }
    }
    if (paths.empty() || paths.size() > 2) {
        return 2;
    }

    // A canonical source gives the same default with relative paths or a trailing slash.
    fs::path output;
    if (paths.size() == 2) {
        output = paths[1];
    } else {
        std::error_code error;
        output = fs::canonical(paths.front(), error);
        if (error) {
            return ReportError(error);
        }
        if (output.filename().empty()) {
            std::cerr << "rof-pack: use an explicit destination when packing a filesystem root\n";
            return 1;
        }
        output += ".rof";
    }
    const auto packed =
        XOS::Rof::PackDirectory(paths.front(), output, compression.value_or(Compression::ZLIB));
    if (!packed) {
        return ReportError(packed.GetError());
    }
    PrintPath(output);
    std::cout << '\n';
    return 0;
}

/**
 * @brief Extract an archive to a specified or derived new directory.
 * @param arguments Archive path followed by an optional destination.
 * @return Zero on success, one for an operation error or two for invalid arguments.
 */
int RunDump(std::span<const fs::path> arguments) {
    if (arguments.empty() || arguments.size() > 2) {
        return 2;
    }
    auto output = arguments.size() == 2 ? arguments[1] : arguments.front();
    if (arguments.size() == 1) {
        // Strip the conventional suffix. Other archive filenames receive a distinct suffix.
        if (output.extension() == ".rof") {
            output.replace_extension();
        } else {
            output += ".dump";
        }
    }
    const auto dumped = XOS::Rof::DumpArchive(arguments.front(), output);
    if (!dumped) {
        return ReportError(dumped.GetError());
    }
    PrintPath(output);
    std::cout << '\n';
    return 0;
}

/**
 * @brief Print all archive descendants, including directories and per-file storage kinds.
 * @param arguments Native archive path followed by an optional archive-relative directory.
 * @return Zero on success, one for an operation error or two for invalid arguments.
 */
int RunList(std::span<const fs::path> arguments) {
    if (arguments.empty() || arguments.size() > 2) {
        return 2;
    }
    const auto archive = XOS::Rof::Archive::Open(arguments.front());
    if (!archive) {
        return ReportError(archive.GetError());
    }
    const auto directory = arguments.size() == 2 ? arguments[1] : fs::path{};
    const auto listed =
        archive.GetValue().Walk(directory, [](const XOS::Rof::DirectoryEntry& entry) {
            if (entry.info_.is_directory_) {
                std::cout << "dir\t-\t-\t";
            } else {
                std::cout << "file\t" << entry.info_.size_ << '\t'
                          << (entry.info_.is_compressed_ ? "zlib" : "raw") << '\t';
            }
            PrintPath(entry.path_);
            std::cout << '\n';
            return static_cast<bool>(std::cout);
        });
    if (!listed) {
        return ReportError(listed.GetError());
    }
    std::cout.flush();
    return std::cout ? 0 : ReportError(std::make_error_code(std::errc::io_error));
}

/**
 * @brief Dispatch a command while preserving the platform's native argument encoding.
 * @tparam Char Native command-line character type.
 * @param argc Argument count including the executable name.
 * @param argv Native argument strings.
 * @return Process exit status.
 */
template <class Char>
int Run(int argc, Char** argv) {
    std::vector<fs::path> arguments;
    for (int i = 1; i < argc; ++i) {
        arguments.emplace_back(argv[i]);
    }
    auto commandArguments = std::span<const fs::path>(arguments);
    // Reserved subcommands can still be used as pack inputs with an explicit path or 'pack'.
    const auto command = arguments.empty() ? fs::path{} : arguments.front();
    if (command == "pack" || command == "dump" || command == "list") {
        commandArguments = commandArguments.subspan(1);
    }
    if (command == "--help" || command == "-h" ||
        (!commandArguments.empty() &&
         (commandArguments.front() == "--help" || commandArguments.front() == "-h"))) {
        PrintUsage(std::cout);
        return 0;
    }
    int status;
    if (command == "dump") {
        status = RunDump(commandArguments);
    } else if (command == "list") {
        status = RunList(commandArguments);
    } else {
        status = RunPack(commandArguments);
    }
    if (status == 2) {
        PrintUsage(std::cerr);
    }
    return status;
}

#endif

}  // namespace

/**
 * @brief Run the archive tool using the platform's native command-line encoding.
 * @param argc Argument count.
 * @param argv Native argument strings.
 * @return Process exit status.
 */
#if defined(_WIN32) && !defined(__CYGWIN__)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
#ifdef XOS_ROF_UNSUPPORTED
    return Run(argc, argv);
#else
    try {
        return Run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "rof-pack: " << error.what() << '\n';
        return 1;
    }
#endif
}
