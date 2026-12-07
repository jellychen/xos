/**
 * @file xml-element.cc
 * @brief Parses layout and theme XML into an ordered element tree.
 */

#include "xml-element.h"

#include <expat.h>

#include <algorithm>
#include <climits>
#include <exception>
#include <memory>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Owns state for one synchronous Expat parser operation.
 */
struct ParseState {
    /**
     * @brief Parser used to stop on unsupported constructs.
     */
    XML_Parser parser_ = nullptr;

    /**
     * @brief Root being built by the callbacks.
     */
    XmlElement root_;

    /**
     * @brief Stack of currently open elements, all stable while their descendants are open.
     */
    std::vector<XmlElement*> open_;

    /**
     * @brief Diagnostic chosen by a callback which halted XML parsing.
     */
    const char* failure_ = nullptr;

    /**
     * @brief C++ exception saved until control returns from Expat.
     */
    std::exception_ptr exception_;
};

/**
 * @brief Record the element and push it as the active node.
 * @param data Borrowed parse state.
 * @param name Element name.
 * @param attributes Null-terminated name/value pairs.
 */
void XMLCALL OnStart(void* data, const XML_Char* name, const XML_Char** attributes) {
    auto& state = *static_cast<ParseState*>(data);
    if (state.open_.size() >= 128) {
        state.failure_ = "XML nesting exceeds 128 elements";
        XML_StopParser(state.parser_, XML_FALSE);
        return;
    }
    try {
        XmlElement element;
        element.name_ = name;
        element.line_ = XML_GetCurrentLineNumber(state.parser_);
        for (auto current = attributes; *current; current += 2) {
            element.attributes_.emplace(current[0], current[1]);
        }
        if (state.open_.empty()) {
            state.root_ = std::move(element);
            state.open_.push_back(&state.root_);
        } else {
            auto& children = state.open_.back()->children_;
            children.push_back(std::move(element));
            state.open_.push_back(&children.back());
        }
    } catch (...) {
        state.exception_ = std::current_exception();
        XML_StopParser(state.parser_, XML_FALSE);
    }
}

/**
 * @brief Pop an Expat-validated closing element.
 * @param data Borrowed parse state.
 * @param name Name confirmed by Expat.
 */
void XMLCALL OnEnd(void* data, const XML_Char* name) {
    static_cast<void>(name);
    static_cast<ParseState*>(data)->open_.pop_back();
}

/**
 * @brief Reject text nodes so component properties are expressed as attributes.
 * @param data Borrowed parse state.
 * @param text Borrowed text chunk.
 * @param length Length in XML characters.
 */
void XMLCALL OnText(void* data, const XML_Char* text, int length) {
    if (!std::all_of(text, text + length, [](char value) {
            return value == ' ' || value == '\t' || value == '\r' || value == '\n';
        })) {
        auto& state    = *static_cast<ParseState*>(data);
        state.failure_ = "text content must be set using an attribute";
        XML_StopParser(state.parser_, XML_FALSE);
    }
}

/**
 * @brief Reject DTDs before the parser processes entity declarations.
 * @param data Borrowed parse state.
 * @param name Document type name.
 * @param system External system identifier.
 * @param publicId External public identifier.
 * @param hasInternalSubset Whether this DTD has declarations.
 */
void XMLCALL OnDoctype(
    void*           data,
    const XML_Char* name,
    const XML_Char* system,
    const XML_Char* publicId,
    int             hasInternalSubset) {
    static_cast<void>(name);
    static_cast<void>(system);
    static_cast<void>(publicId);
    static_cast<void>(hasInternalSubset);
    auto& state    = *static_cast<ParseState*>(data);
    state.failure_ = "DOCTYPE is unavailable in UI XML";
    XML_StopParser(state.parser_, XML_FALSE);
}

}

/**
 * @brief Construct the element tree and translate parser failures into a source diagnostic.
 * @param xml Borrowed UTF-8 XML document.
 * @param root Output root, overwritten only on success.
 * @param error Output diagnostic, cleared on success.
 * @return True for a fully parsed layout or theme document.
 */
bool ParseXml(std::string_view xml, XmlElement& root, std::string& error) {
    if (xml.empty() || xml.size() > INT_MAX) {
        error = "XML source is empty or too large";
        return false;
    }
    const std::unique_ptr<std::remove_pointer_t<XML_Parser>, decltype(&XML_ParserFree)> parser(
        XML_ParserCreate("UTF-8"), XML_ParserFree);
    if (!parser) {
        error = "could not create XML parser";
        return false;
    }
    ParseState state;
    state.parser_ = parser.get();
    XML_SetUserData(parser.get(), &state);
    XML_SetElementHandler(parser.get(), OnStart, OnEnd);
    XML_SetCharacterDataHandler(parser.get(), OnText);
    XML_SetStartDoctypeDeclHandler(parser.get(), OnDoctype);
    if (XML_Parse(parser.get(), xml.data(), static_cast<int>(xml.size()), XML_TRUE) !=
        XML_STATUS_OK) {
        if (state.exception_) {
            std::rethrow_exception(state.exception_);
        }
        const char* message =
            state.failure_ ? state.failure_ : XML_ErrorString(XML_GetErrorCode(parser.get()));
        error = "line " + std::to_string(XML_GetCurrentLineNumber(parser.get())) + ": " +
                (message ? message : "invalid XML");
        return false;
    }
    root = std::move(state.root_);
    error.clear();
    return true;
}

}
