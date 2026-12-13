/**
 * @file ir-tokens.h
 * @brief Concrete token types from the lexical terminal table.
 */

#ifndef TSCC_AST_IR_TOKENS_H
#define TSCC_AST_IR_TOKENS_H

#include "ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Retains input that did not match a lexical rule.
 */
using Unknown = SyntaxNode<Kind::UNKNOWN>;

/**
 * @brief Terminates the syntax tree and owns trailing file trivia.
 */
using EndOfFile = SyntaxNode<Kind::END_OF_FILE>;

/**
 * @brief Retains the SingleLineCommentTrivia source range for accurate source reconstruction.
 */
using SingleLineCommentTrivia = SyntaxNode<Kind::SINGLE_LINE_COMMENT_TRIVIA>;

/**
 * @brief Retains the MultiLineCommentTrivia source range for accurate source reconstruction.
 */
using MultiLineCommentTrivia = SyntaxNode<Kind::MULTI_LINE_COMMENT_TRIVIA>;

/**
 * @brief Retains the NewLineTrivia source range for accurate source reconstruction.
 */
using NewLineTrivia = SyntaxNode<Kind::NEW_LINE_TRIVIA>;

/**
 * @brief Retains the WhitespaceTrivia source range for accurate source reconstruction.
 */
using WhitespaceTrivia = SyntaxNode<Kind::WHITESPACE_TRIVIA>;

/**
 * @brief Retains the ConflictMarkerTrivia source range for accurate source reconstruction.
 */
using ConflictMarkerTrivia = SyntaxNode<Kind::CONFLICT_MARKER_TRIVIA>;

/**
 * @brief Retains the NonTextFileMarkerTrivia source range for accurate source reconstruction.
 */
using NonTextFileMarkerTrivia = SyntaxNode<Kind::NON_TEXT_FILE_MARKER_TRIVIA>;

/**
 * @brief Preserves a numeric spelling for number evaluation and folding.
 */
using NumericLiteral = SyntaxNode<Kind::NUMERIC_LITERAL>;

/**
 * @brief Represents an arbitrary precision integer with the bigint suffix.
 */
using BigIntLiteral = SyntaxNode<Kind::BIG_INT_LITERAL>;

/**
 * @brief Stores a quoted string including its original escapes.
 */
using StringLiteral = SyntaxNode<Kind::STRING_LITERAL>;

/**
 * @brief Preserves literal element content between JSX tags or expressions.
 */
using JsxText = SyntaxNode<Kind::JSX_TEXT>;

/**
 * @brief Retains the JsxTextAllWhiteSpaces source range for accurate source reconstruction.
 */
using JsxTextAllWhiteSpaces = SyntaxNode<Kind::JSX_TEXT_ALL_WHITE_SPACES>;

/**
 * @brief Stores the pattern and flags used to construct a RegExp.
 */
using RegularExpressionLiteral = SyntaxNode<Kind::REGULAR_EXPRESSION_LITERAL>;

/**
 * @brief Represents a template with no interpolated values.
 */
using NoSubstitutionTemplateLiteral = SyntaxNode<Kind::NO_SUBSTITUTION_TEMPLATE_LITERAL>;

/**
 * @brief Starts a template and opens its first substitution.
 */
using TemplateHead = SyntaxNode<Kind::TEMPLATE_HEAD>;

/**
 * @brief Ends one substitution and introduces the next.
 */
using TemplateMiddle = SyntaxNode<Kind::TEMPLATE_MIDDLE>;

/**
 * @brief Ends the last substitution and closes the template.
 */
using TemplateTail = SyntaxNode<Kind::TEMPLATE_TAIL>;

/**
 * @brief Preserves the spelling '{' as a distinct OpenBraceToken token.
 */
using OpenBraceToken = SyntaxNode<Kind::OPEN_BRACE_TOKEN>;

/**
 * @brief Preserves the spelling '}' as a distinct CloseBraceToken token.
 */
using CloseBraceToken = SyntaxNode<Kind::CLOSE_BRACE_TOKEN>;

/**
 * @brief Preserves the spelling '(' as a distinct OpenParenToken token.
 */
using OpenParenToken = SyntaxNode<Kind::OPEN_PAREN_TOKEN>;

/**
 * @brief Preserves the spelling ')' as a distinct CloseParenToken token.
 */
using CloseParenToken = SyntaxNode<Kind::CLOSE_PAREN_TOKEN>;

/**
 * @brief Preserves the spelling '[' as a distinct OpenBracketToken token.
 */
using OpenBracketToken = SyntaxNode<Kind::OPEN_BRACKET_TOKEN>;

/**
 * @brief Preserves the spelling ']' as a distinct CloseBracketToken token.
 */
using CloseBracketToken = SyntaxNode<Kind::CLOSE_BRACKET_TOKEN>;

/**
 * @brief Preserves the spelling '.' as a distinct DotToken token.
 */
using DotToken = SyntaxNode<Kind::DOT_TOKEN>;

/**
 * @brief Preserves the spelling '...' as a distinct DotDotDotToken token.
 */
using DotDotDotToken = SyntaxNode<Kind::DOT_DOT_DOT_TOKEN>;

/**
 * @brief Preserves the spelling ';' as a distinct SemicolonToken token.
 */
using SemicolonToken = SyntaxNode<Kind::SEMICOLON_TOKEN>;

/**
 * @brief Preserves the spelling ',' as a distinct CommaToken token.
 */
using CommaToken = SyntaxNode<Kind::COMMA_TOKEN>;

/**
 * @brief Preserves the spelling '?.' as a distinct QuestionDotToken token.
 */
using QuestionDotToken = SyntaxNode<Kind::QUESTION_DOT_TOKEN>;

/**
 * @brief Preserves the spelling '<' as a distinct LessThanToken token.
 */
using LessThanToken = SyntaxNode<Kind::LESS_THAN_TOKEN>;

/**
 * @brief Preserves the spelling '</' as a distinct LessThanSlashToken token.
 */
using LessThanSlashToken = SyntaxNode<Kind::LESS_THAN_SLASH_TOKEN>;

/**
 * @brief Preserves the spelling '>' as a distinct GreaterThanToken token.
 */
using GreaterThanToken = SyntaxNode<Kind::GREATER_THAN_TOKEN>;

/**
 * @brief Preserves the spelling '<=' as a distinct LessThanEqualsToken token.
 */
using LessThanEqualsToken = SyntaxNode<Kind::LESS_THAN_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '>=' as a distinct GreaterThanEqualsToken token.
 */
using GreaterThanEqualsToken = SyntaxNode<Kind::GREATER_THAN_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '==' as a distinct EqualsEqualsToken token.
 */
using EqualsEqualsToken = SyntaxNode<Kind::EQUALS_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '!=' as a distinct ExclamationEqualsToken token.
 */
using ExclamationEqualsToken = SyntaxNode<Kind::EXCLAMATION_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '===' as a distinct EqualsEqualsEqualsToken token.
 */
using EqualsEqualsEqualsToken = SyntaxNode<Kind::EQUALS_EQUALS_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '!==' as a distinct ExclamationEqualsEqualsToken token.
 */
using ExclamationEqualsEqualsToken = SyntaxNode<Kind::EXCLAMATION_EQUALS_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '=>' as a distinct EqualsGreaterThanToken token.
 */
using EqualsGreaterThanToken = SyntaxNode<Kind::EQUALS_GREATER_THAN_TOKEN>;

/**
 * @brief Preserves the spelling '+' as a distinct PlusToken token.
 */
using PlusToken = SyntaxNode<Kind::PLUS_TOKEN>;

/**
 * @brief Preserves the spelling '-' as a distinct MinusToken token.
 */
using MinusToken = SyntaxNode<Kind::MINUS_TOKEN>;

/**
 * @brief Preserves the spelling '*' as a distinct AsteriskToken token.
 */
using AsteriskToken = SyntaxNode<Kind::ASTERISK_TOKEN>;

/**
 * @brief Preserves the spelling '**' as a distinct AsteriskAsteriskToken token.
 */
using AsteriskAsteriskToken = SyntaxNode<Kind::ASTERISK_ASTERISK_TOKEN>;

/**
 * @brief Preserves the spelling '/' as a distinct SlashToken token.
 */
using SlashToken = SyntaxNode<Kind::SLASH_TOKEN>;

/**
 * @brief Preserves the spelling '%' as a distinct PercentToken token.
 */
using PercentToken = SyntaxNode<Kind::PERCENT_TOKEN>;

/**
 * @brief Preserves the spelling '++' as a distinct PlusPlusToken token.
 */
using PlusPlusToken = SyntaxNode<Kind::PLUS_PLUS_TOKEN>;

/**
 * @brief Preserves the spelling '--' as a distinct MinusMinusToken token.
 */
using MinusMinusToken = SyntaxNode<Kind::MINUS_MINUS_TOKEN>;

/**
 * @brief Preserves the spelling '<<' as a distinct LessThanLessThanToken token.
 */
using LessThanLessThanToken = SyntaxNode<Kind::LESS_THAN_LESS_THAN_TOKEN>;

/**
 * @brief Preserves the spelling '>>' as a distinct GreaterThanGreaterThanToken token.
 */
using GreaterThanGreaterThanToken = SyntaxNode<Kind::GREATER_THAN_GREATER_THAN_TOKEN>;

/**
 * @brief Preserves the spelling '>>>' as a distinct GreaterThanGreaterThanGreaterThanToken
 * token.
 */
using GreaterThanGreaterThanGreaterThanToken =
    SyntaxNode<Kind::GREATER_THAN_GREATER_THAN_GREATER_THAN_TOKEN>;

/**
 * @brief Preserves the spelling '&' as a distinct AmpersandToken token.
 */
using AmpersandToken = SyntaxNode<Kind::AMPERSAND_TOKEN>;

/**
 * @brief Preserves the spelling '|' as a distinct BarToken token.
 */
using BarToken = SyntaxNode<Kind::BAR_TOKEN>;

/**
 * @brief Preserves the spelling '^' as a distinct CaretToken token.
 */
using CaretToken = SyntaxNode<Kind::CARET_TOKEN>;

/**
 * @brief Preserves the spelling '!' as a distinct ExclamationToken token.
 */
using ExclamationToken = SyntaxNode<Kind::EXCLAMATION_TOKEN>;

/**
 * @brief Preserves the spelling '~' as a distinct TildeToken token.
 */
using TildeToken = SyntaxNode<Kind::TILDE_TOKEN>;

/**
 * @brief Preserves the spelling '&&' as a distinct AmpersandAmpersandToken token.
 */
using AmpersandAmpersandToken = SyntaxNode<Kind::AMPERSAND_AMPERSAND_TOKEN>;

/**
 * @brief Preserves the spelling '||' as a distinct BarBarToken token.
 */
using BarBarToken = SyntaxNode<Kind::BAR_BAR_TOKEN>;

/**
 * @brief Preserves the spelling '?' as a distinct QuestionToken token.
 */
using QuestionToken = SyntaxNode<Kind::QUESTION_TOKEN>;

/**
 * @brief Preserves the spelling ':' as a distinct ColonToken token.
 */
using ColonToken = SyntaxNode<Kind::COLON_TOKEN>;

/**
 * @brief Preserves the spelling '@' as a distinct AtToken token.
 */
using AtToken = SyntaxNode<Kind::AT_TOKEN>;

/**
 * @brief Preserves the spelling '??' as a distinct QuestionQuestionToken token.
 */
using QuestionQuestionToken = SyntaxNode<Kind::QUESTION_QUESTION_TOKEN>;

/**
 * @brief Preserves the spelling '`' as a distinct BacktickToken token.
 */
using BacktickToken = SyntaxNode<Kind::BACKTICK_TOKEN>;

/**
 * @brief Preserves the spelling '#' as a distinct HashToken token.
 */
using HashToken = SyntaxNode<Kind::HASH_TOKEN>;

/**
 * @brief Preserves the spelling '=' as a distinct EqualsToken token.
 */
using EqualsToken = SyntaxNode<Kind::EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '+=' as a distinct PlusEqualsToken token.
 */
using PlusEqualsToken = SyntaxNode<Kind::PLUS_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '-=' as a distinct MinusEqualsToken token.
 */
using MinusEqualsToken = SyntaxNode<Kind::MINUS_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '*=' as a distinct AsteriskEqualsToken token.
 */
using AsteriskEqualsToken = SyntaxNode<Kind::ASTERISK_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '**=' as a distinct AsteriskAsteriskEqualsToken token.
 */
using AsteriskAsteriskEqualsToken = SyntaxNode<Kind::ASTERISK_ASTERISK_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '/=' as a distinct SlashEqualsToken token.
 */
using SlashEqualsToken = SyntaxNode<Kind::SLASH_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '%=' as a distinct PercentEqualsToken token.
 */
using PercentEqualsToken = SyntaxNode<Kind::PERCENT_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '<<=' as a distinct LessThanLessThanEqualsToken token.
 */
using LessThanLessThanEqualsToken = SyntaxNode<Kind::LESS_THAN_LESS_THAN_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '>>=' as a distinct GreaterThanGreaterThanEqualsToken token.
 */
using GreaterThanGreaterThanEqualsToken = SyntaxNode<Kind::GREATER_THAN_GREATER_THAN_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '>>>=' as a distinct
 * GreaterThanGreaterThanGreaterThanEqualsToken token.
 */
using GreaterThanGreaterThanGreaterThanEqualsToken =
    SyntaxNode<Kind::GREATER_THAN_GREATER_THAN_GREATER_THAN_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '&=' as a distinct AmpersandEqualsToken token.
 */
using AmpersandEqualsToken = SyntaxNode<Kind::AMPERSAND_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '|=' as a distinct BarEqualsToken token.
 */
using BarEqualsToken = SyntaxNode<Kind::BAR_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '||=' as a distinct BarBarEqualsToken token.
 */
using BarBarEqualsToken = SyntaxNode<Kind::BAR_BAR_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '&&=' as a distinct AmpersandAmpersandEqualsToken token.
 */
using AmpersandAmpersandEqualsToken = SyntaxNode<Kind::AMPERSAND_AMPERSAND_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '??=' as a distinct QuestionQuestionEqualsToken token.
 */
using QuestionQuestionEqualsToken = SyntaxNode<Kind::QUESTION_QUESTION_EQUALS_TOKEN>;

/**
 * @brief Preserves the spelling '^=' as a distinct CaretEqualsToken token.
 */
using CaretEqualsToken = SyntaxNode<Kind::CARET_EQUALS_TOKEN>;

/**
 * @brief Names a binding or refers to a value, type or property.
 */
using Identifier = SyntaxNode<Kind::IDENTIFIER>;

/**
 * @brief Names a private member scoped to its declaring class.
 */
using PrivateIdentifier = SyntaxNode<Kind::PRIVATE_IDENTIFIER>;

/**
 * @brief Retains the JSDocCommentTextToken source range for accurate source reconstruction.
 */
using JSDocCommentTextToken = SyntaxNode<Kind::JSDOC_COMMENT_TEXT_TOKEN>;

/**
 * @brief Preserves the spelling 'break' as a distinct BreakKeyword token.
 */
using BreakKeyword = SyntaxNode<Kind::BREAK_KEYWORD>;

/**
 * @brief Preserves the spelling 'case' as a distinct CaseKeyword token.
 */
using CaseKeyword = SyntaxNode<Kind::CASE_KEYWORD>;

/**
 * @brief Preserves the spelling 'catch' as a distinct CatchKeyword token.
 */
using CatchKeyword = SyntaxNode<Kind::CATCH_KEYWORD>;

/**
 * @brief Preserves the spelling 'class' as a distinct ClassKeyword token.
 */
using ClassKeyword = SyntaxNode<Kind::CLASS_KEYWORD>;

/**
 * @brief Preserves the spelling 'const' as a distinct ConstKeyword token.
 */
using ConstKeyword = SyntaxNode<Kind::CONST_KEYWORD>;

/**
 * @brief Preserves the spelling 'continue' as a distinct ContinueKeyword token.
 */
using ContinueKeyword = SyntaxNode<Kind::CONTINUE_KEYWORD>;

/**
 * @brief Preserves the spelling 'debugger' as a distinct DebuggerKeyword token.
 */
using DebuggerKeyword = SyntaxNode<Kind::DEBUGGER_KEYWORD>;

/**
 * @brief Preserves the spelling 'default' as a distinct DefaultKeyword token.
 */
using DefaultKeyword = SyntaxNode<Kind::DEFAULT_KEYWORD>;

/**
 * @brief Preserves the spelling 'delete' as a distinct DeleteKeyword token.
 */
using DeleteKeyword = SyntaxNode<Kind::DELETE_KEYWORD>;

/**
 * @brief Preserves the spelling 'do' as a distinct DoKeyword token.
 */
using DoKeyword = SyntaxNode<Kind::DO_KEYWORD>;

/**
 * @brief Preserves the spelling 'else' as a distinct ElseKeyword token.
 */
using ElseKeyword = SyntaxNode<Kind::ELSE_KEYWORD>;

/**
 * @brief Preserves the spelling 'enum' as a distinct EnumKeyword token.
 */
using EnumKeyword = SyntaxNode<Kind::ENUM_KEYWORD>;

/**
 * @brief Preserves the spelling 'export' as a distinct ExportKeyword token.
 */
using ExportKeyword = SyntaxNode<Kind::EXPORT_KEYWORD>;

/**
 * @brief Preserves the spelling 'extends' as a distinct ExtendsKeyword token.
 */
using ExtendsKeyword = SyntaxNode<Kind::EXTENDS_KEYWORD>;

/**
 * @brief Preserves the spelling 'false' as a distinct FalseKeyword token.
 */
using FalseKeyword = SyntaxNode<Kind::FALSE_KEYWORD>;

/**
 * @brief Preserves the spelling 'finally' as a distinct FinallyKeyword token.
 */
using FinallyKeyword = SyntaxNode<Kind::FINALLY_KEYWORD>;

/**
 * @brief Preserves the spelling 'for' as a distinct ForKeyword token.
 */
using ForKeyword = SyntaxNode<Kind::FOR_KEYWORD>;

/**
 * @brief Preserves the spelling 'function' as a distinct FunctionKeyword token.
 */
using FunctionKeyword = SyntaxNode<Kind::FUNCTION_KEYWORD>;

/**
 * @brief Preserves the spelling 'if' as a distinct IfKeyword token.
 */
using IfKeyword = SyntaxNode<Kind::IF_KEYWORD>;

/**
 * @brief Preserves the spelling 'import' as a distinct ImportKeyword token.
 */
using ImportKeyword = SyntaxNode<Kind::IMPORT_KEYWORD>;

/**
 * @brief Preserves the spelling 'in' as a distinct InKeyword token.
 */
using InKeyword = SyntaxNode<Kind::IN_KEYWORD>;

/**
 * @brief Preserves the spelling 'instanceof' as a distinct InstanceOfKeyword token.
 */
using InstanceOfKeyword = SyntaxNode<Kind::INSTANCE_OF_KEYWORD>;

/**
 * @brief Preserves the spelling 'new' as a distinct NewKeyword token.
 */
using NewKeyword = SyntaxNode<Kind::NEW_KEYWORD>;

/**
 * @brief Preserves the spelling 'null' as a distinct NullKeyword token.
 */
using NullKeyword = SyntaxNode<Kind::NULL_KEYWORD>;

/**
 * @brief Preserves the spelling 'return' as a distinct ReturnKeyword token.
 */
using ReturnKeyword = SyntaxNode<Kind::RETURN_KEYWORD>;

/**
 * @brief Preserves the spelling 'super' as a distinct SuperKeyword token.
 */
using SuperKeyword = SyntaxNode<Kind::SUPER_KEYWORD>;

/**
 * @brief Preserves the spelling 'switch' as a distinct SwitchKeyword token.
 */
using SwitchKeyword = SyntaxNode<Kind::SWITCH_KEYWORD>;

/**
 * @brief Preserves the spelling 'this' as a distinct ThisKeyword token.
 */
using ThisKeyword = SyntaxNode<Kind::THIS_KEYWORD>;

/**
 * @brief Preserves the spelling 'throw' as a distinct ThrowKeyword token.
 */
using ThrowKeyword = SyntaxNode<Kind::THROW_KEYWORD>;

/**
 * @brief Preserves the spelling 'true' as a distinct TrueKeyword token.
 */
using TrueKeyword = SyntaxNode<Kind::TRUE_KEYWORD>;

/**
 * @brief Preserves the spelling 'try' as a distinct TryKeyword token.
 */
using TryKeyword = SyntaxNode<Kind::TRY_KEYWORD>;

/**
 * @brief Preserves the spelling 'typeof' as a distinct TypeOfKeyword token.
 */
using TypeOfKeyword = SyntaxNode<Kind::TYPE_OF_KEYWORD>;

/**
 * @brief Preserves the spelling 'var' as a distinct VarKeyword token.
 */
using VarKeyword = SyntaxNode<Kind::VAR_KEYWORD>;

/**
 * @brief Preserves the spelling 'void' as a distinct VoidKeyword token.
 */
using VoidKeyword = SyntaxNode<Kind::VOID_KEYWORD>;

/**
 * @brief Preserves the spelling 'while' as a distinct WhileKeyword token.
 */
using WhileKeyword = SyntaxNode<Kind::WHILE_KEYWORD>;

/**
 * @brief Preserves the spelling 'with' as a distinct WithKeyword token.
 */
using WithKeyword = SyntaxNode<Kind::WITH_KEYWORD>;

/**
 * @brief Preserves the spelling 'implements' as a distinct ImplementsKeyword token.
 */
using ImplementsKeyword = SyntaxNode<Kind::IMPLEMENTS_KEYWORD>;

/**
 * @brief Preserves the spelling 'interface' as a distinct InterfaceKeyword token.
 */
using InterfaceKeyword = SyntaxNode<Kind::INTERFACE_KEYWORD>;

/**
 * @brief Preserves the spelling 'let' as a distinct LetKeyword token.
 */
using LetKeyword = SyntaxNode<Kind::LET_KEYWORD>;

/**
 * @brief Preserves the spelling 'package' as a distinct PackageKeyword token.
 */
using PackageKeyword = SyntaxNode<Kind::PACKAGE_KEYWORD>;

/**
 * @brief Preserves the spelling 'private' as a distinct PrivateKeyword token.
 */
using PrivateKeyword = SyntaxNode<Kind::PRIVATE_KEYWORD>;

/**
 * @brief Preserves the spelling 'protected' as a distinct ProtectedKeyword token.
 */
using ProtectedKeyword = SyntaxNode<Kind::PROTECTED_KEYWORD>;

/**
 * @brief Preserves the spelling 'public' as a distinct PublicKeyword token.
 */
using PublicKeyword = SyntaxNode<Kind::PUBLIC_KEYWORD>;

/**
 * @brief Preserves the spelling 'static' as a distinct StaticKeyword token.
 */
using StaticKeyword = SyntaxNode<Kind::STATIC_KEYWORD>;

/**
 * @brief Preserves the spelling 'yield' as a distinct YieldKeyword token.
 */
using YieldKeyword = SyntaxNode<Kind::YIELD_KEYWORD>;

/**
 * @brief Preserves the spelling 'abstract' as a distinct AbstractKeyword token.
 */
using AbstractKeyword = SyntaxNode<Kind::ABSTRACT_KEYWORD>;

/**
 * @brief Preserves the spelling 'accessor' as a distinct AccessorKeyword token.
 */
using AccessorKeyword = SyntaxNode<Kind::ACCESSOR_KEYWORD>;

/**
 * @brief Preserves the spelling 'as' as a distinct AsKeyword token.
 */
using AsKeyword = SyntaxNode<Kind::AS_KEYWORD>;

/**
 * @brief Preserves the spelling 'asserts' as a distinct AssertsKeyword token.
 */
using AssertsKeyword = SyntaxNode<Kind::ASSERTS_KEYWORD>;

/**
 * @brief Preserves the spelling 'assert' as a distinct AssertKeyword token.
 */
using AssertKeyword = SyntaxNode<Kind::ASSERT_KEYWORD>;

/**
 * @brief Preserves the spelling 'any' as a distinct AnyKeyword token.
 */
using AnyKeyword = SyntaxNode<Kind::ANY_KEYWORD>;

/**
 * @brief Preserves the spelling 'async' as a distinct AsyncKeyword token.
 */
using AsyncKeyword = SyntaxNode<Kind::ASYNC_KEYWORD>;

/**
 * @brief Preserves the spelling 'await' as a distinct AwaitKeyword token.
 */
using AwaitKeyword = SyntaxNode<Kind::AWAIT_KEYWORD>;

/**
 * @brief Preserves the spelling 'boolean' as a distinct BooleanKeyword token.
 */
using BooleanKeyword = SyntaxNode<Kind::BOOLEAN_KEYWORD>;

/**
 * @brief Preserves the spelling 'constructor' as a distinct ConstructorKeyword token.
 */
using ConstructorKeyword = SyntaxNode<Kind::CONSTRUCTOR_KEYWORD>;

/**
 * @brief Preserves the spelling 'declare' as a distinct DeclareKeyword token.
 */
using DeclareKeyword = SyntaxNode<Kind::DECLARE_KEYWORD>;

/**
 * @brief Preserves the spelling 'get' as a distinct GetKeyword token.
 */
using GetKeyword = SyntaxNode<Kind::GET_KEYWORD>;

/**
 * @brief Retains the ImmediateKeyword source range for accurate source reconstruction.
 */
using ImmediateKeyword = SyntaxNode<Kind::IMMEDIATE_KEYWORD>;

/**
 * @brief Preserves the spelling 'infer' as a distinct InferKeyword token.
 */
using InferKeyword = SyntaxNode<Kind::INFER_KEYWORD>;

/**
 * @brief Preserves the spelling 'intrinsic' as a distinct IntrinsicKeyword token.
 */
using IntrinsicKeyword = SyntaxNode<Kind::INTRINSIC_KEYWORD>;

/**
 * @brief Preserves the spelling 'is' as a distinct IsKeyword token.
 */
using IsKeyword = SyntaxNode<Kind::IS_KEYWORD>;

/**
 * @brief Preserves the spelling 'keyof' as a distinct KeyOfKeyword token.
 */
using KeyOfKeyword = SyntaxNode<Kind::KEY_OF_KEYWORD>;

/**
 * @brief Preserves the spelling 'module' as a distinct ModuleKeyword token.
 */
using ModuleKeyword = SyntaxNode<Kind::MODULE_KEYWORD>;

/**
 * @brief Preserves the spelling 'namespace' as a distinct NamespaceKeyword token.
 */
using NamespaceKeyword = SyntaxNode<Kind::NAMESPACE_KEYWORD>;

/**
 * @brief Preserves the spelling 'never' as a distinct NeverKeyword token.
 */
using NeverKeyword = SyntaxNode<Kind::NEVER_KEYWORD>;

/**
 * @brief Preserves the spelling 'out' as a distinct OutKeyword token.
 */
using OutKeyword = SyntaxNode<Kind::OUT_KEYWORD>;

/**
 * @brief Preserves the spelling 'readonly' as a distinct ReadonlyKeyword token.
 */
using ReadonlyKeyword = SyntaxNode<Kind::READONLY_KEYWORD>;

/**
 * @brief Preserves the spelling 'require' as a distinct RequireKeyword token.
 */
using RequireKeyword = SyntaxNode<Kind::REQUIRE_KEYWORD>;

/**
 * @brief Preserves the spelling 'number' as a distinct NumberKeyword token.
 */
using NumberKeyword = SyntaxNode<Kind::NUMBER_KEYWORD>;

/**
 * @brief Preserves the spelling 'object' as a distinct ObjectKeyword token.
 */
using ObjectKeyword = SyntaxNode<Kind::OBJECT_KEYWORD>;

/**
 * @brief Preserves the spelling 'satisfies' as a distinct SatisfiesKeyword token.
 */
using SatisfiesKeyword = SyntaxNode<Kind::SATISFIES_KEYWORD>;

/**
 * @brief Preserves the spelling 'set' as a distinct SetKeyword token.
 */
using SetKeyword = SyntaxNode<Kind::SET_KEYWORD>;

/**
 * @brief Preserves the spelling 'string' as a distinct StringKeyword token.
 */
using StringKeyword = SyntaxNode<Kind::STRING_KEYWORD>;

/**
 * @brief Preserves the spelling 'symbol' as a distinct SymbolKeyword token.
 */
using SymbolKeyword = SyntaxNode<Kind::SYMBOL_KEYWORD>;

/**
 * @brief Preserves the spelling 'type' as a distinct TypeKeyword token.
 */
using TypeKeyword = SyntaxNode<Kind::TYPE_KEYWORD>;

/**
 * @brief Preserves the spelling 'undefined' as a distinct UndefinedKeyword token.
 */
using UndefinedKeyword = SyntaxNode<Kind::UNDEFINED_KEYWORD>;

/**
 * @brief Preserves the spelling 'unique' as a distinct UniqueKeyword token.
 */
using UniqueKeyword = SyntaxNode<Kind::UNIQUE_KEYWORD>;

/**
 * @brief Preserves the spelling 'unknown' as a distinct UnknownKeyword token.
 */
using UnknownKeyword = SyntaxNode<Kind::UNKNOWN_KEYWORD>;

/**
 * @brief Preserves the spelling 'using' as a distinct UsingKeyword token.
 */
using UsingKeyword = SyntaxNode<Kind::USING_KEYWORD>;

/**
 * @brief Preserves the spelling 'from' as a distinct FromKeyword token.
 */
using FromKeyword = SyntaxNode<Kind::FROM_KEYWORD>;

/**
 * @brief Preserves the spelling 'global' as a distinct GlobalKeyword token.
 */
using GlobalKeyword = SyntaxNode<Kind::GLOBAL_KEYWORD>;

/**
 * @brief Preserves the spelling 'bigint' as a distinct BigIntKeyword token.
 */
using BigIntKeyword = SyntaxNode<Kind::BIG_INT_KEYWORD>;

/**
 * @brief Preserves the spelling 'override' as a distinct OverrideKeyword token.
 */
using OverrideKeyword = SyntaxNode<Kind::OVERRIDE_KEYWORD>;

/**
 * @brief Preserves the spelling 'of' as a distinct OfKeyword token.
 */
using OfKeyword = SyntaxNode<Kind::OF_KEYWORD>;

/**
 * @brief Preserves the spelling 'defer' as a distinct DeferKeyword token.
 */
using DeferKeyword = SyntaxNode<Kind::DEFER_KEYWORD>;

}

#endif
