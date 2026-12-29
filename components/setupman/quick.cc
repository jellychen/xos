/**
 * @file quick.cc
 * @brief Expands compact project files into platform-specific build settings.
 */

#include "quick.h"

#include "windows/labels.h"

#include <cctype>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Construct a portable reverse-domain id without losing non-ASCII names.
 * @param name Display name in UTF-8.
 * @return Application identifier for bundle and package metadata.
 */
std::string Identifier(std::string_view name) {
    /*
     * Hex-escape non-ASCII bytes and punctuation so localized names stay distinct.
     */
    constexpr std::string_view kHex = "0123456789abcdef";
    std::string                id   = "local.";
    for (unsigned char c : name) {
        if (c < 128 && std::isalnum(c)) {
            id += static_cast<char>(std::tolower(c));
        } else {
            id += '-';
            id += kHex[c >> 4];
            id += kHex[c & 15];
        }
    }
    return id;
}

/**
 * @brief Copy the selected compact keys without serializing unrelated user data.
 * @param text Destination project buffer.
 * @param project Borrowed compact settings.
 * @param section Source section, empty for global keys.
 * @param key Setting to forward when present.
 */
void Forward(
    std::string&     text,
    const Ini&       project,
    std::string_view section,
    std::string_view key) {
    if (const auto value = project.Get(section, key)) {
        text += std::string(key) + "=" + std::string(*value) + "\n";
    }
}

}

/**
 * @brief Supply default name, identifier, version and per-target entry paths.
 * @param project Compact or full settings to use for the build.
 * @param base Directory containing the compact project.
 * @throws std::exception When a path or setting is malformed.
 */
void ExpandProject(Ini& project, const fs::path& base) {
    /*
     * Full projects keep their own source roots, nested entries and per-platform icons.
     */
    std::string text;
    for (const auto* target : {"windows", "macos", "linux"}) {
        const auto value = project.Get(target);
        if (!value || value->empty()) {
            continue;
        }
        const auto file = fs::absolute(base / Path(*value)).lexically_normal();
        if (text.empty()) {
            /*
             * The first configured executable names the application by default.
             */
            const auto name    = project.Get<std::string>("name").value_or(Utf8(file.stem()));
            const auto id      = project.Get<std::string>("id").value_or(Identifier(name));
            const auto version = project.Get<std::string>("version").value_or("1.0.0");
            text = "[app]\nname=" + name + "\nid=" + id + "\nversion=" + version + "\n";
            Forward(text, project, {}, "icon");
            Forward(text, project, {}, "output");
        }

        /*
         * A single executable must not implicitly include unrelated neighbouring files.
         */
        text += "[" + std::string(target) + "]\nsource=" + Utf8(file.parent_path()) +
                "\nentry=" + Utf8(file.filename()) +
                "\nfiles=" + project.Get<std::string>("files").value_or("entry") + "\n";
        if (std::string_view(target) == "windows") {
            for (const auto* key : {"theme", "desktop", "start_menu", "directory", "wizard"}) {
                Forward(text, project, {}, key);
            }
        } else if (std::string_view(target) == "linux") {
            text +=
                "architecture=" + project.Get<std::string>("architecture").value_or("amd64") + "\n";
            Forward(text, project, {}, "maintainer");
        } else {
            Forward(text, project, {}, "format");
        }
    }
    if (text.empty()) {
        return;
    }

    /*
     * Custom captions use the same section names in both formats.
     */
    for (const auto* section : {"windows.zh", "windows.en"}) {
        text += "[" + std::string(section) + "]\n";
        for (const auto& label : kLabels) {
            Forward(text, project, section, label.key_);
        }
    }
    Require(project.Load(text) == Ini::LoadStatus::LOADED, "Invalid project settings");
}

}
