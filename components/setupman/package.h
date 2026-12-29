/**
 * @file package.h
 * @brief Declares the validated inputs and platform backends for one build.
 */

#ifndef XOS_SETUPMAN_PACKAGE_H
#define XOS_SETUPMAN_PACKAGE_H

#include "entry.h"

#include "../ini/ini.h"

#include <vector>

namespace XOS::SetupMan::Detail {

/**
 * @brief Gather application metadata and ordered members for one target.
 * @details The build owns the staging directory and keeps it alive through publication.
 */
struct Package {
    /**
     * @brief Application display name, stable identifier and numeric release.
     */
    std::string name_;
    std::string id_;
    std::string version_;

    /**
     * @brief Platform-specific relative executable and optional native icon.
     */
    std::string entry_;
    fs::path    icon_;

    /**
     * @brief Output format and Debian architecture, if applicable.
     */
    std::string format_;
    std::string architecture_;

    /**
     * @brief Contact displayed by Debian package managers.
     */
    std::string maintainer_;

    /**
     * @brief Reserved directory and temporary output file within it.
     */
    fs::path stage_;
    fs::path artifact_;

    /**
     * @brief Ordered payload with destination prefixes applied.
     */
    std::vector<Entry> files_;
};

/**
 * @brief Build and publish a platform package from one project section.
 * @param settings Parsed configuration borrowed during the build.
 * @param base Directory containing the project file.
 * @param target Platform section to build.
 * @param wizard Default Windows template beside the command-line tool.
 * @return Absolute output path after publication.
 * @throws std::exception On invalid configuration or packaging failure.
 */
[[nodiscard]] fs::path
Build(const Ini& settings, const fs::path& base, std::string_view target, const fs::path& wizard);

/**
 * @brief Stage a generated metadata file.
 * @param file Temporary file to replace.
 * @param text UTF-8 contents.
 * @throws std::exception If writing or closing fails.
 */
void WriteText(const fs::path& file, std::string_view text);

/**
 * @brief Write a compressed archive, optionally following an existing executable.
 * @param file New archive or staged wizard.
 * @param files Ordered archive members borrowed until completion.
 * @throws std::exception If a file cannot be read or the ZIP cannot be finalized.
 */
void WriteZip(const fs::path& file, const std::vector<Entry>& files);

/**
 * @brief Add bundle metadata and package a macOS application.
 * @param package Build state with staged paths and the original executable tree.
 * @throws std::exception If the bundle or native package cannot be created.
 */
void BuildMac(Package& package);

/**
 * @brief Assemble a Debian binary package with a desktop launcher.
 * @param package Build state with validated archive entries.
 * @throws std::exception On compression, format or I/O failure.
 */
void BuildDebian(Package& package);

}

#endif
