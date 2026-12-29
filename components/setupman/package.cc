/**
 * @file package.cc
 * @brief Resolves project settings and builds each package in isolation.
 */

#include "package.h"

#include "icon.h"
#include "windows/labels.h"

#if defined(_WIN32)
#include "windows/icon.h"
#endif

#include <algorithm>
#include <fstream>
#include <regex>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Read a nonempty UTF-8 configuration value.
 * @param settings Borrowed project.
 * @param section Required section name.
 * @param key Required setting name.
 * @return Owned setting text.
 * @throws std::runtime_error For missing or empty values.
 */
std::string Read(const Ini& settings, std::string_view section, std::string_view key) {
    /*
     * Borrow the value only while the parsed project is live.
     */
    const auto value = settings.Get(section, key);
    Require(value && !value->empty(), "Missing [" + std::string(section) + "] " + std::string(key));
    return std::string(*value);
}

/**
 * @brief Collect a regular file tree without following links out of the source.
 * @param package Build receiving the sorted payload.
 * @param source Canonical payload root.
 * @param prefix Destination directory with a trailing slash.
 * @param windows Enable Windows filename constraints.
 * @throws std::exception For invalid members, filesystem errors or a missing entry point.
 */
void Collect(Package& package, const fs::path& source, const std::string& prefix, bool windows) {
    /*
     * Match the actual enumerated spelling even on a case-insensitive build host.
     */
    bool found = false;
    for (const auto& file : fs::recursive_directory_iterator(source)) {
        /*
         * Keep the original spelling and reject path redirects before recursion.
         */
        const auto relative = Utf8(file.path().lexically_relative(source));
        CheckRelative(relative, windows);
        Require(!file.is_symlink(), "Unsupported symbolic link: " + relative);
#if defined(_WIN32)
        Require(
            !(GetFileAttributesW(file.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT),
            "Unsupported reparse point: " + relative);
#endif
        if (file.is_directory()) {
            package.files_.push_back({prefix + relative + "/", {}, true});
            continue;
        }
        Require(file.is_regular_file(), "Unsupported payload member: " + relative);

        /*
         * Preserve helper executables from Unix hosts. A cross-build always marks
         * the named application executable even if the host lacks mode bits.
         */
        const bool entry = relative == package.entry_;
        found |= entry;
        const auto mode = file.status().permissions();
        package.files_.push_back(
            {prefix + relative,
             file.path(),
             entry || (mode & fs::perms::owner_exec) != fs::perms::none});
    }
    Require(found, "Entry not found: " + package.entry_);
    std::sort(package.files_.begin(), package.files_.end(), [](const Entry& lhs, const Entry& rhs) {
        return lhs.name_ < rhs.name_;
    });
}

/**
 * @brief Read a Windows shortcut default without silently accepting spelling errors.
 * @param settings Project options.
 * @param key Shortcut setting in the Windows section.
 * @return Boolean serialized for the wizard.
 * @throws std::runtime_error When an explicitly provided value is not boolean.
 */
std::string Shortcut(const Ini& settings, std::string_view key) {
    if (!settings.Get("windows", key)) {
        return "true";
    }

    /*
     * A missing key uses the default above. A malformed value must stop the build.
     */
    const auto value = settings.Get<bool>("windows", key);
    Require(value.has_value(), "Invalid shortcut setting: " + std::string(key));
    return *value ? "true" : "false";
}

/**
 * @brief Append only runtime settings and application files to a fresh wizard copy.
 * @param package Windows build state.
 * @param settings Project options.
 * @param wizard Prebuilt Windows GUI executable.
 * @throws std::exception For invalid metadata, unavailable resources or archive errors.
 */
void BuildWindows(Package& package, const Ini& settings, const fs::path& wizard) {
    Require(fs::is_regular_file(wizard), "Missing setupman-wizard.exe. Set [windows] wizard");
    Require(Path(package.entry_).extension() == ".exe", "Windows entry must end in .exe");

    /*
     * Resource updates must precede the ZIP, which is appended beyond the PE sections.
     */
    fs::copy_file(wizard, package.artifact_);
    if (!package.icon_.empty()) {
#if defined(_WIN32)
        SetIcon(package.artifact_, package.icon_);
        package.files_.push_back({"setupman.ico", package.icon_});
#else
        Require(false, "Build on Windows to embed a custom .ico");
#endif
    }

    /*
     * Avoid shipping local source paths, output locations or unrelated platform settings.
     */
    const auto directory = settings.Get<std::string>("windows", "directory")
                               .value_or("%LOCALAPPDATA%\\Programs\\" + package.name_);
    const auto metadata = package.stage_ / "setupman.ini";
    const auto theme    = settings.Get<std::string>("windows", "theme").value_or("light");
    Require(theme == "light" || theme == "dark", "Expected [windows] theme=light or dark");
    auto text = "theme=" + theme + "\nname=" + package.name_ + "\nversion=" + package.version_ +
                "\nentry=" + package.entry_ + "\ndirectory=" + directory +
                "\ndesktop=" + Shortcut(settings, "desktop") +
                "\nstart_menu=" + Shortcut(settings, "start_menu") + "\n";

    /*
     * Ship both translations. Only the installing user knows the preferred language.
     */
    for (const auto* section : {"windows.zh", "windows.en"}) {
        text += "[" + std::string(section) + "]\n";
        for (const auto& label : kLabels) {
            if (const auto value = settings.Get(section, label.key_)) {
                Require(!value->empty(), "Empty wizard text: " + std::string(label.key_));
                text += std::string(label.key_) + "=" + std::string(*value) + "\n";
            }
        }
    }
    Require(text.size() <= 65536, "Installer metadata exceeds 64 KiB");
    WriteText(metadata, text);
    package.files_.insert(package.files_.begin(), {"setupman.ini", metadata});
    WriteZip(package.artifact_, package.files_);
}

}

/**
 * @brief Write metadata with checked flush and close operations.
 * @param file Staging path.
 * @param text UTF-8 file data.
 * @throws std::ios_base::failure On output failure.
 */
void WriteText(const fs::path& file, std::string_view text) {
    std::ofstream output(file, std::ios::binary);
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output << text;
    output.close();
}

/**
 * @brief Validate common metadata and dispatch one target with a private workspace.
 * @param settings Parsed project.
 * @param base Project parent directory.
 * @param target Selected platform.
 * @param wizard Default Windows GUI executable.
 * @return Published package path.
 * @throws std::exception For invalid input or a failed platform build.
 */
fs::path
Build(const Ini& settings, const fs::path& base, std::string_view target, const fs::path& wizard) {
    /*
     * These values are reused as filenames, Debian fields and bundle identifiers.
     */
    Package package;
    package.name_    = Read(settings, "app", "name");
    package.id_      = Read(settings, "app", "id");
    package.version_ = Read(settings, "app", "version");
    package.entry_   = Read(settings, target, "entry");
    if (target == "windows") {
        std::replace(package.entry_.begin(), package.entry_.end(), '\\', '/');
    }
    CheckRelative(package.name_, true);
    Require(package.name_.find('/') == std::string::npos, "Name must be a single filename");
    Require(
        std::regex_match(package.id_, std::regex("[a-z0-9][a-z0-9.-]+")) &&
            package.id_.back() != '.' && package.id_.find("..") == std::string::npos,
        "Invalid lowercase app id");
    Require(
        std::regex_match(package.version_, std::regex("[0-9]+(\\.[0-9]+){0,2}")),
        "Expected numeric version, e.g. 1.0.0");
    CheckRelative(package.entry_, target == "windows");

    /*
     * Select the destination layout before touching the output directory.
     */
    std::string prefix;
    std::string suffix;
    if (target == "windows") {
        prefix = "app/";
        suffix = "-setup.exe";
    } else if (target == "macos") {
        Require(package.entry_.find('/') == std::string::npos, "Use a top-level macOS executable");
        package.format_ = settings.Get<std::string>(target, "format").value_or("zip");
        Require(
            package.format_ == "zip" || package.format_ == "dmg" || package.format_ == "pkg",
            "Expected macOS format zip, dmg or pkg");
        prefix = package.name_ + ".app/Contents/MacOS/";
        suffix = package.format_ == "zip" ? ".app.zip" : "." + package.format_;
    } else {
        package.architecture_ = Read(settings, target, "architecture");
        package.maintainer_ =
            settings.Get<std::string>(target, "maintainer").value_or(package.name_);
        Require(!package.maintainer_.empty(), "Missing [linux] maintainer");
        Require(
            std::regex_match(package.architecture_, std::regex("[a-z0-9][a-z0-9-]*")),
            "Invalid Debian architecture");
        prefix = "opt/" + package.id_ + "/";
        suffix = "-" + package.architecture_ + ".deb";
    }

    /*
     * A nested output would recursively include old installers on later builds.
     */
    const auto source = fs::canonical(base / Path(Read(settings, target, "source")));
    const auto output = fs::weakly_canonical(
        base / Path(settings.Get<std::string>("app", "output").value_or("dist")));
    const auto scope = settings.Get(target, "files").value_or("directory");
    Require(scope == "entry" || scope == "directory", "Expected files=entry or directory");
    if (scope == "entry") {
        /*
         * The graphical maker starts with only the selected file. Neighbouring
         * downloads and personal files must never enter a package implicitly.
         */
        const auto entry = source / Path(package.entry_);
        Require(
            fs::is_regular_file(entry) && !fs::is_symlink(entry) &&
                fs::canonical(entry).lexically_relative(source) == Path(package.entry_),
            "Invalid executable: " + package.entry_);
        package.files_.push_back({prefix + package.entry_, entry, true});
    } else {
        const auto relative = fs::relative(output, source);
        Require(
            relative.empty() || *relative.begin() == "..",
            "Output directory must be outside source");
        Collect(package, source, prefix, target == "windows");
    }

    /*
     * Publish by renaming a complete file on the destination volume.
     */
    Workspace workspace(output);
    package.stage_  = workspace.Root();
    const auto icon = settings.Get<std::string>(target, "icon")
                          .value_or(settings.Get<std::string>("app", "icon").value_or(""));
    if (!icon.empty()) {
        package.icon_ = PrepareIcon(base / Path(icon), package.stage_, target);
    }

    /*
     * Retain the previous release until its complete replacement is ready.
     */
    const auto result = output / Path(package.id_ + "-" + package.version_ + suffix);
    Require(
        !fs::exists(result) || !fs::equivalent(result, source / Path(package.entry_)),
        "Output would replace the executable");
    package.artifact_ = package.stage_ / result.filename();
    if (target == "windows") {
        const auto custom = settings.Get<std::string>(target, "wizard");
        BuildWindows(package, settings, custom ? base / Path(*custom) : wizard);
    } else if (target == "macos") {
        BuildMac(package);
    } else {
        BuildDebian(package);
    }
    fs::rename(package.artifact_, result);
    return result;
}

}
