#pragma once

#include "ui/builder/view-factory.h"
#include "ui/view/attr/layout-attributes.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace StudioFiles {
namespace fs = std::filesystem;

inline bool Write(const fs::path& file, std::string_view text) {
    std::ofstream stream(file, std::ios::binary);
    stream << text;
    stream.close();
    if (stream) return true;
    std::fprintf(stderr, "Cannot write %s\n", file.string().c_str());
    return false;
}

inline std::string Escape(std::string_view input) {
    std::string result;
    for (char c : input) {
        if (c == '&') result += "&amp;";
        else if (c == '<') result += "&lt;";
        else if (c == '>') result += "&gt;";
        else if (c == '"') result += "&quot;";
        else result += c;
    }
    return result;
}

// Offer completions from the compiled registry. Keep custom attributes and inline
// markup open. BuildLayout is the authority for types, actions and child rules.
inline bool WriteSchema(const fs::path& file) {
    using namespace XOS::UI;
    ViewFactory factory;
    std::ostringstream out;
    out << R"(<?xml version="1.0" encoding="UTF-8"?>
<xs:schema xmlns:xs="http://www.w3.org/2001/XMLSchema">
)";
    const auto attribute = [&](std::string_view name) {
        out << "<xs:attribute name=\"" << Escape(name) << "\" type=\"xs:string\">";
        const auto hint = Detail::AttributeHint(name);
        if (!hint.empty()) out << "<xs:annotation><xs:documentation>" << Escape(hint)
                               << "</xs:documentation></xs:annotation>";
        out << "</xs:attribute>\n";
    };
    const std::set<std::string> shared{
        "id", "style", "width", "height", "min-width", "max-width", "min-height", "max-height",
        "flex-grow", "flex-shrink", "flex-basis", "flex-wrap", "align-items", "align-self",
        "justify-content", "flex-direction", "gap", "row-gap", "column-gap", "padding", "margin",
        "background", "corner-radius", "border-color", "border-width", "opacity", "transform",
        "animate", "transition", "enabled", "visible", "window-backdrop", "accessibility-label",
        "on-pointer-down", "on-capture-pointer-down", "on-bubble-click", "bind-controller"};
    out << "<xs:attributeGroup name=\"Common\">\n";
    for (const auto& key : shared) attribute(key);
    out << "</xs:attributeGroup>\n";
    for (const auto& name : factory.GetRegisteredTags()) {
        const auto def = factory.FindDefinition(name);
        std::set<std::string> keys;
        for (const auto* group : {&def->after_children_, &def->after_configuration_, &def->file_attributes_})
            keys.insert(group->begin(), group->end());
        const bool input = name == "Input" || name == "EditText" || name == "TextField" || name == "Password";
        const bool choice = name == "CheckBox" || name == "RadioButton" || name == "Switch";
        const bool button = name == "Button" || name == "ImageButton";
        if (input || choice || button || name == "Label" || name == "Text" || name == "TextView")
            keys.insert({"text", "text-color", "font-size"});
        if (input) keys.insert({"placeholder", "input-type", "multiline", "on-text-changed", "on-submit"});
        if (choice) keys.insert({"checked", "on-checked-changed"});
        if (button) keys.insert({"on-click", "icon-src", "svg-icon-src", "icon-size", "button-color"});
        if (name == "ImageView" || name == "SvgView" || name == "WebView") keys.insert("src");
        out << "<xs:element name=\"" << Escape(name) << "\"><xs:complexType mixed=\"true\">\n"
            << "<xs:sequence><xs:any minOccurs=\"0\" maxOccurs=\"unbounded\" processContents=\"lax\"/></xs:sequence>\n"
            << "<xs:attributeGroup ref=\"Common\"/>\n";
        for (const auto& key : keys) if (!shared.contains(key)) attribute(key);
        out << "<xs:anyAttribute processContents=\"lax\"/></xs:complexType></xs:element>\n";
    }
    out << "</xs:schema>\n";
    return Write(file, out.str());
}

inline bool NewApp(const fs::path& folder) {
    std::error_code ec;
    if (!fs::create_directories(folder, ec)) {
        std::fputs("Choose a new application directory. Existing directories are preserved.\n", stderr);
        return false;
    }
    return Write(folder / "CMakeLists.txt", R"(cmake_minimum_required(VERSION 3.22)
project(DesktopExample LANGUAGES CXX)
find_package(XOSUI CONFIG REQUIRED)
add_executable(example main.cc)
target_link_libraries(example PRIVATE XOS::UI)
xos_ui_deploy_runtime(example)
add_custom_command(TARGET example POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/layout.xml" "$<TARGET_FILE_DIR:example>/layout.xml" VERBATIM)
enable_testing()
add_test(NAME layout COMMAND example --check)
)") && Write(folder / "main.cc", R"(#include <ui/ui.h>
#include <ui/view/controller/basic/label.h>
#include <cstdio>

int main(int argc, char** argv) {
    namespace UI = XOS::UI::Builder;
    UI::Window app("Desktop example", 440, 260);
    app.File(std::filesystem::absolute(argv[0]).parent_path() / "layout.xml");
    app.Action("increment", [count = 0](XOS::UI::ViewEvent& event) mutable {
        if (auto output = UI::Find<XOS::UI::Label>(event, "count"))
            output->SetText(std::to_string(++count));
    });
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
        std::string error;
        if (app.Build(error)) return 0;
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    return app.Show();
}
)") && Write(folder / "layout.xml", R"(<Column padding="28" gap="16" background="#F7F8FA">
  <Text text="Counter" font-size="18" height="28"/>
  <Text id="count" text="0" font-size="32" height="48"/>
  <Button text="Increment" height="36" corner-radius="8" on-click="increment" transition="desktop"/>
</Column>
)") && WriteSchema(folder / "layout.xsd");
}
}
