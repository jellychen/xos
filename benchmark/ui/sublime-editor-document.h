/**
 * @file sublime-editor-document.h
 * @brief Shares a deterministic, editable JSON fixture between the editor sample and benchmarks.
 */

#ifndef NXR_BENCHMARK_UI_SUBLIME_EDITOR_DOCUMENT_H
#define NXR_BENCHMARK_UI_SUBLIME_EDITOR_DOCUMENT_H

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

}

#endif
