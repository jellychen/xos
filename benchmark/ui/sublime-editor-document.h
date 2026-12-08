/**
 * @file sublime-editor-document.h
 * @brief Shares deterministic, editable source fixtures between the editor sample and benchmarks.
 */

#ifndef NXR_BENCHMARK_UI_SUBLIME_EDITOR_DOCUMENT_H
#define NXR_BENCHMARK_UI_SUBLIME_EDITOR_DOCUMENT_H

#include <cstddef>
#include <string>

namespace XOS::UI::Benchmark {

/**
 * @brief Make valid JSON with more than 500,000 ASCII characters.
 * @return Owned UTF-8 source, split into short lines that resemble a real settings file.
 */
[[nodiscard]] inline std::string BuildSublimeEditorDocument() {
    std::string text =
        "{\n"
        "  \"project\": \"pet-desktop\",\n"
        "  \"renderer\": {\n"
        "    \"backend\": \"automatic\",\n"
        "    \"frameRate\": 60,\n"
        "    \"tileCache\": true,\n"
        "    \"scale\": 2\n"
        "  },\n"
        "  \"workspace\": {\n"
        "    \"tabSize\": 4,\n"
        "    \"wrap\": true,\n"
        "    \"reopenLastDocument\": false\n"
        "  },\n"
        "  \"entries\": [\n";
    text.reserve(560000);
    for (int index = 0; index < 6200; ++index) {
        if (index != 0) {
            text += ",\n";
        }
        text += "    {\"id\": " + std::to_string(index) + ", \"path\": \"workspace/document-" +
                std::to_string(index) + ".json\", \"enabled\": true, \"theme\": \"night\"}";
    }
    text += "\n  ]\n}\n";
    return text;
}

/**
 * @brief Generate readable C++ followed by a large constexpr data table.
 * @param entryCount Number of records in the generated table.
 * @return Owned UTF-8 source containing the requested number of entries.
 */
[[nodiscard]] inline std::string BuildCppEditorDocument(int entryCount = 8400) {
    std::string text = R"source(/**
 * @file renderer-settings.cc
 * @brief Defaults for the desktop renderer and tile cache.
 */

#include <array>
#include <cstddef>
#include <string_view>

#if defined(__APPLE__)
#define PET_DESKTOP_BACKEND "metal"
#elif defined(_WIN32)
#define PET_DESKTOP_BACKEND "d3d"
#else
#define PET_DESKTOP_BACKEND "opengl"
#endif

namespace Pet {

struct WindowSettings {
    std::string_view backend;
    int scale;
    int frameRate;
    bool tileCache;
};

constexpr auto MakeSettings(int scale) -> WindowSettings {
    if (scale < 1) {
        scale = 1;
    }
    return {PET_DESKTOP_BACKEND, scale, 60, true};
}

constexpr auto kDefaultSettings = MakeSettings(2);

struct CacheEntry {
    std::size_t id;
    std::string_view asset;
    std::string_view variant;
    std::size_t limit;
    bool retained;
};

constexpr CacheEntry kEntries[] = {
)source";
    text.reserve(static_cast<std::size_t>(entryCount) * 74);
    for (int index = 0; index < entryCount; ++index) {
        const auto id = std::to_string(index);
        text += "    {" + id + ", \"workspace/cache/renderer-" + id +
                ".skp\", \"monokai\", 16384, true},\n";
    }
    text += "};\n\n}\n";
    return text;
}
}

#endif
