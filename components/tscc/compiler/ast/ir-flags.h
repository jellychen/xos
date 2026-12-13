/**
 * @file ir-flags.h
 * @brief TypeScript 7.0.2 node flags used by the parser.
 */

#ifndef TSCC_AST_IR_FLAGS_H
#define TSCC_AST_IR_FLAGS_H

namespace XOS::TSCC::Flags {

/**
 * @brief TypeScript Let flag.
 */
inline constexpr unsigned kLet = 1u;

/**
 * @brief TypeScript Const flag.
 */
inline constexpr unsigned kConst = 2u;

/**
 * @brief TypeScript Using flag.
 */
inline constexpr unsigned kUsing = 4u;

/**
 * @brief TypeScript AwaitUsing flag.
 */
inline constexpr unsigned kAwaitUsing = 6u;

/**
 * @brief An implicit modifier or a node parsed from documentation.
 */
inline constexpr unsigned kReparsed = 8u;

/**
 * @brief A type or name inside a documentation comment.
 */
inline constexpr unsigned kJsDoc = 4194304u;

/**
 * @brief A documentation comment may include a deprecated tag.
 */
inline constexpr unsigned kPossiblyDeprecated = 67108864u;

/**
 * @brief TypeScript OptionalChain flag.
 */
inline constexpr unsigned kOptionalChain = 32u;

/**
 * @brief TypeScript ExportContext flag.
 */
inline constexpr unsigned kExportContext = 64u;

/**
 * @brief TypeScript ContainsThis flag.
 */
inline constexpr unsigned kContainsThis = 128u;

/**
 * @brief TypeScript HasImplicitReturn flag.
 */
inline constexpr unsigned kHasImplicitReturn = 256u;

/**
 * @brief TypeScript HasExplicitReturn flag.
 */
inline constexpr unsigned kHasExplicitReturn = 512u;

/**
 * @brief TypeScript DisallowIn flag.
 */
inline constexpr unsigned kDisallowIn = 1024u;

/**
 * @brief TypeScript YieldContext flag.
 */
inline constexpr unsigned kYieldContext = 2048u;

/**
 * @brief TypeScript DecoratorContext flag.
 */
inline constexpr unsigned kDecoratorContext = 4096u;

/**
 * @brief TypeScript AwaitContext flag.
 */
inline constexpr unsigned kAwaitContext = 8192u;

/**
 * @brief TypeScript DisallowConditionalTypesContext flag.
 */
inline constexpr unsigned kDisallowConditionalTypesContext = 16384u;

/**
 * @brief TypeScript NodeError flag.
 */
inline constexpr unsigned kNodeError = 32768u;

/**
 * @brief Source originates in a JavaScript or JSX file.
 */
inline constexpr unsigned kJavaScriptFile = 65536u;

/**
 * @brief TypeScript SubtreeError flag.
 */
inline constexpr unsigned kSubtreeError = 131072u;

/**
 * @brief Terminal name in a qualified JSDoc typedef.
 */
inline constexpr unsigned kIdentifierIsInJsDocNamespace = 262144u;

/**
 * @brief TypeScript HasAsyncFunctions flag.
 */
inline constexpr unsigned kHasAsyncFunctions = 262144u;

/**
 * @brief TypeScript PossiblyContainsDynamicImport flag.
 */
inline constexpr unsigned kPossiblyContainsDynamicImport = 524288u;

/**
 * @brief The source contains a reference to import.meta.
 */
inline constexpr unsigned kPossiblyContainsImportMeta = 1048576u;

/**
 * @brief The declaration has a leading documentation comment.
 */
inline constexpr unsigned kHasJsDoc = 2097152u;

/**
 * @brief TypeScript Ambient flag.
 */
inline constexpr unsigned kAmbient = 8388608u;

/**
 * @brief Statement inside the body of a with statement.
 */
inline constexpr unsigned kInWithStatement = 16777216u;

/**
 * @brief TypeScript Unreachable flag.
 */
inline constexpr unsigned kUnreachable = 134217728u;

/**
 * @brief A reparsed literal has a different spelling in the original comment.
 */
inline constexpr unsigned kReparserTransformedLiteral = 1u << 28;

}

#endif
