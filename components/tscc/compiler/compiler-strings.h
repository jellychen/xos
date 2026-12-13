/**
 * @file compiler-strings.h
 * @brief Shared diagnostics and file suffixes used by the native frontend.
 */

#ifndef TSCC_COMPILER_STRINGS_H
#define TSCC_COMPILER_STRINGS_H

#include <string_view>

namespace XOS::TSCC::Strings {

/**
 * @brief Attributes of a triple-slash reference directive.
 */
inline constexpr std::string_view kTripleSlash   = "///";
inline constexpr std::string_view kReference     = "<reference";
inline constexpr std::string_view kRefWhitespace = " \t";
inline constexpr std::string_view kRefLines      = "\r\n";
inline constexpr std::string_view kRefPath       = "path";
inline constexpr std::string_view kRefLib        = "lib";
inline constexpr std::string_view kRefTypes      = "types";
inline constexpr std::string_view kRefDefault    = "no-default-lib";
inline constexpr std::string_view kRefResolution = "resolution-mode";
inline constexpr std::string_view kRefImport     = "import";
inline constexpr std::string_view kRefRequire    = "require";

/**
 * @brief Documentation annotation retained for the binder.
 */
inline constexpr std::string_view kTagTerminators   = " \t\r\n}*";
inline constexpr std::string_view kDocObject        = "Object";
inline constexpr std::string_view kDocObjectKeyword = "object";
inline constexpr std::string_view kDocArraySuffix   = "[]";
inline constexpr std::string_view kDocStart         = "/**";
inline constexpr std::string_view kDocEnd           = "*/";
inline constexpr std::string_view kDocWhitespace    = " \r\n\t*";
inline constexpr std::string_view kDocParam         = "param";
inline constexpr std::string_view kDocArg           = "arg";
inline constexpr std::string_view kDocOverload      = "overload";
inline constexpr std::string_view kDocExtends       = "extends";
inline constexpr std::string_view kDocAugments      = "augments";
inline constexpr std::string_view kDocImplements    = "implements";
inline constexpr std::string_view kDocImport        = "import";
inline constexpr std::string_view kDocSatisfies     = "satisfies";
inline constexpr std::string_view kDocType          = "type";
inline constexpr std::string_view kDocReturn        = "return";
inline constexpr std::string_view kDocReturns       = "returns";
inline constexpr std::string_view kDocTypedef       = "typedef";
inline constexpr std::string_view kDocProperty      = "property";
inline constexpr std::string_view kDocProp          = "prop";
inline constexpr std::string_view kDocCallback      = "callback";
inline constexpr std::string_view kDocThis          = "this";
inline constexpr std::string_view kDocTemplate      = "template";
inline constexpr std::string_view kDeprecatedTag    = "@deprecated";

/**
 * @brief Tree invariants and invalid kind diagnostics.
 */
inline constexpr char kInvalidKind[]   = "Invalid syntax kind";
inline constexpr char kInvalidChild[]  = "Child already attached or owned by another arena";
inline constexpr char kCycle[]         = "Syntax tree cycle";
inline constexpr char kPublishedNode[] = "Only detached nodes in this arena can be resolved";

/**
 * @brief Failures at the boundaries between compilation stages.
 */
inline constexpr char kMissingPass[]   = "Missing optimization pass";
inline constexpr char kMissingRoot[]   = "Optimization returned an empty tree";
inline constexpr char kPreprocessing[] = "Preprocessing failed";
inline constexpr char kMarker[]        = "Invalid macro marker";

/**
 * @brief File suffixes that select JSX and declaration-file grammar contexts.
 */
inline constexpr std::string_view kJavaScriptFiles[] = {".js", ".jsx", ".mjs", ".cjs"};
inline constexpr std::string_view kJsxFiles[]        = {".tsx", ".jsx", ".js", ".mjs", ".cjs"};
inline constexpr std::string_view kTypeScriptSuffix  = ".ts";
inline constexpr std::string_view kPathSeparators    = "./\\";
inline constexpr std::string_view kDeclarationMarker = ".d.";
inline constexpr std::string_view kDeclarations[]    = {".d.ts", ".d.mts", ".d.cts"};

}

#endif
