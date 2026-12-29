/**
 * @file main.cc
 * @brief Provides project initialization and multi-platform command-line builds.
 */

#include "package.h"
#include "quick.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

#if defined(_WIN32)
#include "windows/maker.h"

#include <windows.h>
#endif

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Starter configuration with per-platform payloads relative to the project.
 */
constexpr std::string_view kProject = R"ini(windows=release/windows/Orbit.exe
; macos=release/macos/Orbit
; linux=release/linux/orbit
; icon=icons/orbit.png
version=1.0.0
output=dist
; files=directory
; theme=dark
)ini";

/**
 * @brief Resolve the default Windows installer template.
 * @return Sibling template on Windows, or an empty path for explicit cross-builds.
 * @throws std::exception If the running file cannot be located.
 */
fs::path FindWizard() {
#if defined(_WIN32)
    /*
     * The command may have been resolved through PATH.
     */
    std::wstring file(32768, L'\0');
    const auto   length = GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size()));
    Require(length > 0 && length < file.size(), "Cannot locate setupman.exe");
    file.resize(length);
    const auto folder  = fs::path(file).parent_path();
    const auto bundled = folder / "runtime" / "setupman-wizard.exe";
    return fs::exists(bundled) ? bundled : folder / "setupman-wizard.exe";
#else
    return {};
#endif
}

/**
 * @brief Show the two common generation paths before the optional switches.
 */
void Help() {
    std::cout << R"help(SetupMan
  setupman build --windows Orbit.exe --icon orbit.png
  setupman build --macos ./Orbit --linux ./orbit --version 1.2.0
  setupman build [setupman.ini] [all|windows|macos|linux]
  setupman init [setupman.ini]

  --windows FILE  --macos FILE  --linux FILE    Select one or more executables
  --with-files                                  Include each executable's directory
  --name NAME  --version VERSION  --id ID       Override application metadata
  --icon PNG  --output DIR                      Shared icon and output (default dist)
  --theme light|dark  --directory PATH          Windows installer defaults
  --no-desktop  --no-start-menu                 Clear shortcut defaults
  --format zip|dmg|pkg  --architecture amd64    macOS format and Debian architecture

Without executable flags, build reads setupman.ini. Options override the project.
Paths in a project are relative to its directory. CLI paths use the current directory.
)help";
#if defined(_WIN32)
    std::cout
        << "  setupman gui                                  Open the optional project editor\n";
#endif
}

/**
 * @brief Read project text only when an explicit program list was not supplied.
 * @param project INI file in compact or section-based format.
 * @return UTF-8 project contents.
 * @throws std::exception For missing or unreadable input.
 */
std::string ReadProject(const fs::path& project) {
    /*
     * Read the original text to support per-invocation overrides without rewriting it.
     */
    std::ifstream input(project, std::ios::binary);
    Require(
        input.good(),
        "Cannot open " + Utf8(project) +
            ". Use setupman init or pass --windows, --macos or --linux.");
    std::ostringstream text;
    text << input.rdbuf();
    Require(!input.bad(), "Cannot read " + Utf8(project));
    return text.str();
}

/**
 * @brief Apply command-line overrides to normalized sections using last-key precedence.
 * @param settings Resulting full project.
 * @param project File path or empty for explicit executable flags.
 * @param options Validated option names with literal UTF-8 values.
 * @throws std::exception For malformed options or unreadable settings.
 */
void Configure(
    Ini&                                      settings,
    const fs::path&                           project,
    const std::map<std::string, std::string>& options) {
    /*
     * Program flags form a self-contained compact project, independent of any
     * unrelated setupman.ini in the working directory.
     */
    std::string text;
    if (!project.empty()) {
        text = ReadProject(project);
    } else {
        for (const auto& [key, value] : options) {
            text += key + "=" + value + "\n";
        }
    }
    Require(settings.Load(text) == Ini::LoadStatus::LOADED, "Invalid project");

    /*
     * Compact and section-based projects store overrides at different levels.
     */
    const bool compact = settings.Get("windows") || settings.Get("macos") || settings.Get("linux");
    if (!project.empty() && !options.empty()) {
        /*
         * Compact overrides belong before the first named section. Full projects
         * append explicit sections, preserving the file's settings on disk.
         */
        std::string overrides;
        for (const auto& [key, value] : options) {
            /*
             * The input parser has already rejected embedded line separators.
             */
            const auto line = key + "=" + value + "\n";
            if (compact) {
                overrides += line;
            } else if (key == "files" || key == "icon") {
                for (const auto* target : {"windows", "macos", "linux"}) {
                    overrides += "[" + std::string(target) + "]\n" + line;
                }
            } else {
                const auto* section = key == "architecture" || key == "maintainer" ? "linux"
                                      : key == "format"                            ? "macos"
                                      : key == "directory" || key == "desktop" ||
                                              key == "start_menu" || key == "theme" ||
                                              key == "wizard"
                                          ? "windows"
                                          : "app";
                overrides += "[" + std::string(section) + "]\n" + line;
            }
        }
        if (compact) {
            size_t start = 0;
            while (start < text.size()) {
                const auto token = text.find_first_not_of(" \t\r\n", start);
                if (token == text.npos || text[token] == '[') {
                    break;
                }
                const auto next = text.find('\n', token);
                start           = next == text.npos ? text.size() : next + 1;
            }
            text.insert(start, "\n" + overrides);
        } else {
            text += "\n" + overrides;
        }
        Require(settings.Load(text) == Ini::LoadStatus::LOADED, "Invalid project overrides");
    }
    ExpandProject(settings, project.empty() ? fs::current_path() : project.parent_path());
}

/**
 * @brief Parse native arguments and generate the selected packages.
 * @param arguments Native command including the executable name.
 * @return Zero if all targets were published.
 * @throws std::exception On an invalid command or a failed build.
 */
int Run(const std::vector<fs::path>& arguments) {
#if defined(_WIN32)
    /*
     * Show the editor for Explorer launches. An interactive shell defaults to help.
     */
    DWORD console[2]{};
    if ((arguments.size() == 1 && GetConsoleProcessList(console, 2) == 1) ||
        (arguments.size() == 2 && arguments[1] == "gui")) {
        return ShowMaker(FindWizard());
    }
#endif
    if (arguments.size() == 1 || arguments[1] == "--help" || arguments[1] == "-h") {
        Help();
        return 0;
    }
    if (arguments[1] == "init" && arguments.size() <= 3) {
        /*
         * Initialization never replaces an existing project.
         */
        const auto project =
            fs::absolute(arguments.size() == 3 ? arguments[2] : fs::path("setupman.ini"));
        Require(!fs::exists(project), "Project already exists");
        WriteText(project, kProject);
        std::cout << Utf8(project) << '\n';
        return 0;
    }

    /*
     * Permit one optional project filename and one platform filter in any order.
     * Reject misspelled switches before accessing the filesystem.
     */
    const bool direct = arguments[1].extension() == ".ini";
    Require(arguments[1] == "build" || direct, "Expected setupman build. See setupman --help");
    std::map<std::string, std::string> options;
    fs::path                           project;
    std::string                        selection;
    bool                               programs = false;
    for (size_t index = direct ? 1 : 2; index < arguments.size(); ++index) {
        auto key = Utf8(arguments[index]);
        if (key == "--help" || key == "-h") {
            Help();
            return 0;
        }
        if (key == "windows" || key == "macos" || key == "linux" || key == "all") {
            Require(selection.empty(), "Specify only one project filter");
            selection = key;
            continue;
        }
        if (!key.starts_with("--")) {
            Require(project.empty(), "Unexpected argument: " + key);
            project = fs::absolute(arguments[index]);
            continue;
        }

        key.erase(0, 2);
        std::string value;
        if (key == "with-files") {
            key   = "files";
            value = "directory";
        } else if (key == "no-desktop" || key == "no-start-menu") {
            key   = key == "no-desktop" ? "desktop" : "start_menu";
            value = "false";
        } else {
            /*
             * Only documented option names can contribute settings to the project.
             */
            constexpr std::string_view kKeys[] = {
                "windows",
                "macos",
                "linux",
                "version",
                "name",
                "id",
                "output",
                "icon",
                "theme",
                "directory",
                "format",
                "architecture",
                "maintainer",
                "wizard",
                "files"};
            Require(
                std::find(std::begin(kKeys), std::end(kKeys), key) != std::end(kKeys),
                "Unknown option --" + key);
            Require(
                ++index < arguments.size() && !Utf8(arguments[index]).starts_with("--"),
                "Missing value for --" + key);

            /*
             * Resolve host paths immediately. Keep install paths literal so their
             * environment variables expand only on the end user's machine.
             */
            const bool program = key == "windows" || key == "macos" || key == "linux";
            programs |= program;
            if (program || key == "icon" || key == "output" || key == "wizard") {
                value = Utf8(fs::absolute(arguments[index]));
            } else {
                const auto bytes = arguments[index].u8string();
                value.assign(bytes.begin(), bytes.end());
            }
            Require(
                !value.empty() && value.find_first_of("\r\n") == value.npos,
                "Invalid value for --" + key);
        }
        Require(options.emplace(key, value).second, "Repeated option --" + key);
    }

    /*
     * Keep package paths on stdout for automation. Diagnostics go to stderr.
     */
    Require(!programs || project.empty(), "Use either executable flags or a project file");
    if (!programs && project.empty()) {
        project = fs::absolute("setupman.ini");
    }
    Ini settings;
    Configure(settings, project, options);

    /*
     * Resolve all targets against one stable project root.
     */
    const auto base  = project.empty() ? fs::current_path() : project.parent_path();
    bool       built = false;
    for (const auto* target : {"windows", "macos", "linux"}) {
        if (selection == target ||
            ((selection.empty() || selection == "all") && settings.Get(target, "source"))) {
            std::cout << Utf8(Build(settings, base, target, FindWizard())) << '\n';
            built = true;
        }
    }
    Require(built, "No program configured. See setupman --help");
    return 0;
}

}

}

/**
 * @brief Preserve native path arguments and translate exceptions to diagnostics.
 * @param argc Argument count including the executable.
 * @param argv Native arguments borrowed for this process.
 * @return Zero for success or one for a failed command.
 */
#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        return XOS::SetupMan::Detail::Run({argv, argv + argc});
    } catch (const std::exception& error) {
        std::cerr << "setupman: " << error.what() << '\n';
        return 1;
    }
}
