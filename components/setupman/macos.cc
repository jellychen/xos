/**
 * @file macos.cc
 * @brief Builds portable application bundles and native Apple distribution containers.
 */

#include "package.h"

#if defined(__APPLE__)
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;
#endif

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Escape XML character data inside a property list.
 * @param text UTF-8 display name or executable.
 * @return Text safe inside an XML string element.
 */
std::string Escape(std::string_view text) {
    /*
     * Leave UTF-8 sequences untouched except for the XML delimiter bytes.
     */
    std::string result;
    for (char byte : text) {
        switch (byte) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        default:  result += byte; break;
        }
    }
    return result;
}

#if defined(__APPLE__)
/**
 * @brief Invoke a system packaging utility directly with literal arguments.
 * @param command Absolute tool path followed by individual arguments.
 * @throws std::runtime_error On launch, wait or tool failure.
 */
void RunTool(const std::vector<std::string>& command) {
    /*
     * POSIX takes mutable pointers but does not modify the argument strings.
     */
    std::vector<char*> arguments;
    for (const auto& argument : command) {
        arguments.push_back(const_cast<char*>(argument.c_str()));
    }
    arguments.push_back(nullptr);

    /*
     * Wait for this process only so other build tools can run concurrently.
     */
    pid_t child = 0;
    Require(
        posix_spawn(&child, arguments.front(), nullptr, nullptr, arguments.data(), environ) == 0,
        "Cannot start " + command.front());

    int   status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    Require(
        waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
        command.front() + " failed");
}
#endif

}

/**
 * @brief Place the executable, resources and property list in the standard app layout.
 * @param package Target metadata and ordered payload.
 * @throws std::exception If the format is unavailable or a tool or file operation fails.
 */
void BuildMac(Package& package) {
    /*
     * Bundle metadata refers to the original executable name and optional icon.
     */
    const auto  contents = package.name_ + ".app/Contents/";
    const auto  plist    = package.stage_ / "Info.plist";
    std::string icon;
    if (!package.icon_.empty()) {
        package.files_.push_back({contents + "Resources/AppIcon.icns", package.icon_});
        icon = "<key>CFBundleIconFile</key><string>AppIcon.icns</string>\n";
    }
    WriteText(
        plist,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><dict>\n"
        "<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>\n"
        "<key>CFBundlePackageType</key><string>APPL</string>\n"
        "<key>CFBundleName</key><string>" +
            Escape(package.name_) +
            "</string>\n"
            "<key>CFBundleIdentifier</key><string>" +
            package.id_ +
            "</string>\n"
            "<key>CFBundleVersion</key><string>" +
            package.version_ +
            "</string>\n"
            "<key>CFBundleShortVersionString</key><string>" +
            package.version_ +
            "</string>\n"
            "<key>CFBundleExecutable</key><string>" +
            Escape(package.entry_) + "</string>\n" + icon + "</dict></plist>\n");
    package.files_.push_back({contents + "Info.plist", plist});
    if (package.format_ == "zip") {
        WriteZip(package.artifact_, package.files_);
        return;
    }

#if defined(__APPLE__)
    /*
     * Keep the image root separate from temporary metadata and the output file.
     */
    const auto root = package.stage_ / "image";
    const auto zip  = package.stage_ / "bundle.zip";
    WriteZip(zip, package.files_);
    RunTool({"/usr/bin/ditto", "-x", "-k", zip.string(), root.string()});
    if (package.format_ == "dmg") {
        fs::create_directory_symlink("/Applications", root / "Applications");
        RunTool(
            {"/usr/bin/hdiutil",
             "create",
             "-format",
             "UDZO",
             "-volname",
             package.name_,
             "-srcfolder",
             root.string(),
             package.artifact_.string()});
    } else {
        RunTool(
            {"/usr/bin/pkgbuild",
             "--root",
             root.string(),
             "--install-location",
             "/Applications",
             "--identifier",
             package.id_,
             "--version",
             package.version_,
             package.artifact_.string()});
    }
#else
    Require(false, "DMG and PKG require macOS. Set [macos] format=zip on this host");
#endif
}

}
