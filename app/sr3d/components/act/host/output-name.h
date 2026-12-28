/**
 * @file output-name.h
 * @brief Retain version numbers when proposing a name to the save dialog.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_HOST_OUTPUT_NAME_H
#define APP_SR3D_COMPONENTS_ACT_HOST_OUTPUT_NAME_H

#include <filesystem>
#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief Suggest a leaf name for the editable field, keeping dots used for version numbers.
 * @param title Active tab or scene node, never a destination path.
 * @return UTF-8 base name without a known source suffix.
 */
[[nodiscard]] inline std::string OutputStem(std::string title) {
    for (char& ch : title) {
        if (ch == '/' || ch == '\\' || ch == ':') {
            ch = '-';
        }
    }
    const auto dot = title.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        auto suffix = title.substr(dot);
        for (char& ch : suffix) {
            if (ch >= 'A' && ch <= 'Z') {
                ch += 'a' - 'A';
            }
        }
        if (suffix == ".sr3d" || suffix == ".3mf" || suffix == ".stl" || suffix == ".obj" ||
            suffix == ".ply" || suffix == ".off" || suffix == ".glb" || suffix == ".gltf" ||
            suffix == ".png") {
            title.resize(dot);
        }
    }
    return title.empty() || title == "." || title == ".." ? "Sr3D" : title;
}

/**
 * @brief Replace recognized file formats only. Never rewrite a path confirmed by the picker.
 * @param name User-supplied base name before the picker opens.
 * @param extension Output format without a dot.
 * @return Filename proposed for explicit confirmation.
 */
[[nodiscard]] inline std::filesystem::path OutputName(
    std::filesystem::path name,
    const std::string&    extension) {
    auto previous = name.extension().u8string();
    for (auto& c : previous) {
        if (c >= u8'A' && c <= u8'Z') {
            c += u8'a' - u8'A';
        }
    }
    if (previous == u8".3mf" || previous == u8".stl" || previous == u8".obj" ||
        previous == u8".png" || previous == u8".") {
        name.replace_extension();
    }
    name += "." + extension;
    return name;
}

}
#endif
