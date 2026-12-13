/**
 * @file ir-factory.cc
 * @brief Construct the C++ syntax class selected by each TypeScript kind.
 */

#include "ir-factory.h"
#include "../compiler-strings.h"
#include "ir-syntax.h"

#include <memory>
#include <stdexcept>

namespace XOS::TSCC::Detail {

namespace {

/**
 * @brief Construct a concrete node in a uniform arena slot.
 * @tparam T Syntax type selected by the grammar.
 * @param storage Aligned, unused node storage.
 * @param pool Child list allocator.
 * @return Newly constructed syntax node.
 */
template <class T>
Node* Construct(void* storage, std::pmr::memory_resource* pool) {
    static_assert(sizeof(T) == sizeof(Node) && alignof(T) == alignof(Node));
    return std::construct_at(static_cast<T*>(storage), pool);
}

}

/**
 * @brief Dispatch the grammar kind to its concrete C++ class.
 * @param kind Immutable syntax kind.
 * @param storage Unoccupied node slot.
 * @param pool Allocation domain for child links.
 * @return Constructed node in the supplied slot.
 * @throws std::out_of_range If the discriminant is invalid.
 */
Node* ConstructNode(Kind kind, void* storage, std::pmr::memory_resource* pool) {
    switch (kind) {
    case Kind::UNKNOWN:     return Construct<IR::Unknown>(storage, pool);
    case Kind::END_OF_FILE: return Construct<IR::EndOfFile>(storage, pool);
    case Kind::SINGLE_LINE_COMMENT_TRIVIA:
        return Construct<IR::SingleLineCommentTrivia>(storage, pool);
    case Kind::MULTI_LINE_COMMENT_TRIVIA:
        return Construct<IR::MultiLineCommentTrivia>(storage, pool);
    case Kind::NEW_LINE_TRIVIA:        return Construct<IR::NewLineTrivia>(storage, pool);
    case Kind::WHITESPACE_TRIVIA:      return Construct<IR::WhitespaceTrivia>(storage, pool);
    case Kind::CONFLICT_MARKER_TRIVIA: return Construct<IR::ConflictMarkerTrivia>(storage, pool);
    case Kind::NON_TEXT_FILE_MARKER_TRIVIA:
        return Construct<IR::NonTextFileMarkerTrivia>(storage, pool);
    case Kind::NUMERIC_LITERAL: return Construct<IR::NumericLiteral>(storage, pool);
    case Kind::BIG_INT_LITERAL: return Construct<IR::BigIntLiteral>(storage, pool);
    case Kind::STRING_LITERAL:  return Construct<IR::StringLiteral>(storage, pool);
    case Kind::JSX_TEXT:        return Construct<IR::JsxText>(storage, pool);
    case Kind::JSX_TEXT_ALL_WHITE_SPACES:
        return Construct<IR::JsxTextAllWhiteSpaces>(storage, pool);
    case Kind::REGULAR_EXPRESSION_LITERAL:
        return Construct<IR::RegularExpressionLiteral>(storage, pool);
    case Kind::NO_SUBSTITUTION_TEMPLATE_LITERAL:
        return Construct<IR::NoSubstitutionTemplateLiteral>(storage, pool);
    case Kind::TEMPLATE_HEAD:          return Construct<IR::TemplateHead>(storage, pool);
    case Kind::TEMPLATE_MIDDLE:        return Construct<IR::TemplateMiddle>(storage, pool);
    case Kind::TEMPLATE_TAIL:          return Construct<IR::TemplateTail>(storage, pool);
    case Kind::OPEN_BRACE_TOKEN:       return Construct<IR::OpenBraceToken>(storage, pool);
    case Kind::CLOSE_BRACE_TOKEN:      return Construct<IR::CloseBraceToken>(storage, pool);
    case Kind::OPEN_PAREN_TOKEN:       return Construct<IR::OpenParenToken>(storage, pool);
    case Kind::CLOSE_PAREN_TOKEN:      return Construct<IR::CloseParenToken>(storage, pool);
    case Kind::OPEN_BRACKET_TOKEN:     return Construct<IR::OpenBracketToken>(storage, pool);
    case Kind::CLOSE_BRACKET_TOKEN:    return Construct<IR::CloseBracketToken>(storage, pool);
    case Kind::DOT_TOKEN:              return Construct<IR::DotToken>(storage, pool);
    case Kind::DOT_DOT_DOT_TOKEN:      return Construct<IR::DotDotDotToken>(storage, pool);
    case Kind::SEMICOLON_TOKEN:        return Construct<IR::SemicolonToken>(storage, pool);
    case Kind::COMMA_TOKEN:            return Construct<IR::CommaToken>(storage, pool);
    case Kind::QUESTION_DOT_TOKEN:     return Construct<IR::QuestionDotToken>(storage, pool);
    case Kind::LESS_THAN_TOKEN:        return Construct<IR::LessThanToken>(storage, pool);
    case Kind::LESS_THAN_SLASH_TOKEN:  return Construct<IR::LessThanSlashToken>(storage, pool);
    case Kind::GREATER_THAN_TOKEN:     return Construct<IR::GreaterThanToken>(storage, pool);
    case Kind::LESS_THAN_EQUALS_TOKEN: return Construct<IR::LessThanEqualsToken>(storage, pool);
    case Kind::GREATER_THAN_EQUALS_TOKEN:
        return Construct<IR::GreaterThanEqualsToken>(storage, pool);
    case Kind::EQUALS_EQUALS_TOKEN: return Construct<IR::EqualsEqualsToken>(storage, pool);
    case Kind::EXCLAMATION_EQUALS_TOKEN:
        return Construct<IR::ExclamationEqualsToken>(storage, pool);
    case Kind::EQUALS_EQUALS_EQUALS_TOKEN:
        return Construct<IR::EqualsEqualsEqualsToken>(storage, pool);
    case Kind::EXCLAMATION_EQUALS_EQUALS_TOKEN:
        return Construct<IR::ExclamationEqualsEqualsToken>(storage, pool);
    case Kind::EQUALS_GREATER_THAN_TOKEN:
        return Construct<IR::EqualsGreaterThanToken>(storage, pool);
    case Kind::PLUS_TOKEN:              return Construct<IR::PlusToken>(storage, pool);
    case Kind::MINUS_TOKEN:             return Construct<IR::MinusToken>(storage, pool);
    case Kind::ASTERISK_TOKEN:          return Construct<IR::AsteriskToken>(storage, pool);
    case Kind::ASTERISK_ASTERISK_TOKEN: return Construct<IR::AsteriskAsteriskToken>(storage, pool);
    case Kind::SLASH_TOKEN:             return Construct<IR::SlashToken>(storage, pool);
    case Kind::PERCENT_TOKEN:           return Construct<IR::PercentToken>(storage, pool);
    case Kind::PLUS_PLUS_TOKEN:         return Construct<IR::PlusPlusToken>(storage, pool);
    case Kind::MINUS_MINUS_TOKEN:       return Construct<IR::MinusMinusToken>(storage, pool);
    case Kind::LESS_THAN_LESS_THAN_TOKEN:
        return Construct<IR::LessThanLessThanToken>(storage, pool);
    case Kind::GREATER_THAN_GREATER_THAN_TOKEN:
        return Construct<IR::GreaterThanGreaterThanToken>(storage, pool);
    case Kind::GREATER_THAN_GREATER_THAN_GREATER_THAN_TOKEN:
        return Construct<IR::GreaterThanGreaterThanGreaterThanToken>(storage, pool);
    case Kind::AMPERSAND_TOKEN:   return Construct<IR::AmpersandToken>(storage, pool);
    case Kind::BAR_TOKEN:         return Construct<IR::BarToken>(storage, pool);
    case Kind::CARET_TOKEN:       return Construct<IR::CaretToken>(storage, pool);
    case Kind::EXCLAMATION_TOKEN: return Construct<IR::ExclamationToken>(storage, pool);
    case Kind::TILDE_TOKEN:       return Construct<IR::TildeToken>(storage, pool);
    case Kind::AMPERSAND_AMPERSAND_TOKEN:
        return Construct<IR::AmpersandAmpersandToken>(storage, pool);
    case Kind::BAR_BAR_TOKEN:           return Construct<IR::BarBarToken>(storage, pool);
    case Kind::QUESTION_TOKEN:          return Construct<IR::QuestionToken>(storage, pool);
    case Kind::COLON_TOKEN:             return Construct<IR::ColonToken>(storage, pool);
    case Kind::AT_TOKEN:                return Construct<IR::AtToken>(storage, pool);
    case Kind::QUESTION_QUESTION_TOKEN: return Construct<IR::QuestionQuestionToken>(storage, pool);
    case Kind::BACKTICK_TOKEN:          return Construct<IR::BacktickToken>(storage, pool);
    case Kind::HASH_TOKEN:              return Construct<IR::HashToken>(storage, pool);
    case Kind::EQUALS_TOKEN:            return Construct<IR::EqualsToken>(storage, pool);
    case Kind::PLUS_EQUALS_TOKEN:       return Construct<IR::PlusEqualsToken>(storage, pool);
    case Kind::MINUS_EQUALS_TOKEN:      return Construct<IR::MinusEqualsToken>(storage, pool);
    case Kind::ASTERISK_EQUALS_TOKEN:   return Construct<IR::AsteriskEqualsToken>(storage, pool);
    case Kind::ASTERISK_ASTERISK_EQUALS_TOKEN:
        return Construct<IR::AsteriskAsteriskEqualsToken>(storage, pool);
    case Kind::SLASH_EQUALS_TOKEN:   return Construct<IR::SlashEqualsToken>(storage, pool);
    case Kind::PERCENT_EQUALS_TOKEN: return Construct<IR::PercentEqualsToken>(storage, pool);
    case Kind::LESS_THAN_LESS_THAN_EQUALS_TOKEN:
        return Construct<IR::LessThanLessThanEqualsToken>(storage, pool);
    case Kind::GREATER_THAN_GREATER_THAN_EQUALS_TOKEN:
        return Construct<IR::GreaterThanGreaterThanEqualsToken>(storage, pool);
    case Kind::GREATER_THAN_GREATER_THAN_GREATER_THAN_EQUALS_TOKEN:
        return Construct<IR::GreaterThanGreaterThanGreaterThanEqualsToken>(storage, pool);
    case Kind::AMPERSAND_EQUALS_TOKEN: return Construct<IR::AmpersandEqualsToken>(storage, pool);
    case Kind::BAR_EQUALS_TOKEN:       return Construct<IR::BarEqualsToken>(storage, pool);
    case Kind::BAR_BAR_EQUALS_TOKEN:   return Construct<IR::BarBarEqualsToken>(storage, pool);
    case Kind::AMPERSAND_AMPERSAND_EQUALS_TOKEN:
        return Construct<IR::AmpersandAmpersandEqualsToken>(storage, pool);
    case Kind::QUESTION_QUESTION_EQUALS_TOKEN:
        return Construct<IR::QuestionQuestionEqualsToken>(storage, pool);
    case Kind::CARET_EQUALS_TOKEN:       return Construct<IR::CaretEqualsToken>(storage, pool);
    case Kind::IDENTIFIER:               return Construct<IR::Identifier>(storage, pool);
    case Kind::PRIVATE_IDENTIFIER:       return Construct<IR::PrivateIdentifier>(storage, pool);
    case Kind::JSDOC_COMMENT_TEXT_TOKEN: return Construct<IR::JSDocCommentTextToken>(storage, pool);
    case Kind::BREAK_KEYWORD:            return Construct<IR::BreakKeyword>(storage, pool);
    case Kind::CASE_KEYWORD:             return Construct<IR::CaseKeyword>(storage, pool);
    case Kind::CATCH_KEYWORD:            return Construct<IR::CatchKeyword>(storage, pool);
    case Kind::CLASS_KEYWORD:            return Construct<IR::ClassKeyword>(storage, pool);
    case Kind::CONST_KEYWORD:            return Construct<IR::ConstKeyword>(storage, pool);
    case Kind::CONTINUE_KEYWORD:         return Construct<IR::ContinueKeyword>(storage, pool);
    case Kind::DEBUGGER_KEYWORD:         return Construct<IR::DebuggerKeyword>(storage, pool);
    case Kind::DEFAULT_KEYWORD:          return Construct<IR::DefaultKeyword>(storage, pool);
    case Kind::DELETE_KEYWORD:           return Construct<IR::DeleteKeyword>(storage, pool);
    case Kind::DO_KEYWORD:               return Construct<IR::DoKeyword>(storage, pool);
    case Kind::ELSE_KEYWORD:             return Construct<IR::ElseKeyword>(storage, pool);
    case Kind::ENUM_KEYWORD:             return Construct<IR::EnumKeyword>(storage, pool);
    case Kind::EXPORT_KEYWORD:           return Construct<IR::ExportKeyword>(storage, pool);
    case Kind::EXTENDS_KEYWORD:          return Construct<IR::ExtendsKeyword>(storage, pool);
    case Kind::FALSE_KEYWORD:            return Construct<IR::FalseKeyword>(storage, pool);
    case Kind::FINALLY_KEYWORD:          return Construct<IR::FinallyKeyword>(storage, pool);
    case Kind::FOR_KEYWORD:              return Construct<IR::ForKeyword>(storage, pool);
    case Kind::FUNCTION_KEYWORD:         return Construct<IR::FunctionKeyword>(storage, pool);
    case Kind::IF_KEYWORD:               return Construct<IR::IfKeyword>(storage, pool);
    case Kind::IMPORT_KEYWORD:           return Construct<IR::ImportKeyword>(storage, pool);
    case Kind::IN_KEYWORD:               return Construct<IR::InKeyword>(storage, pool);
    case Kind::INSTANCE_OF_KEYWORD:      return Construct<IR::InstanceOfKeyword>(storage, pool);
    case Kind::NEW_KEYWORD:              return Construct<IR::NewKeyword>(storage, pool);
    case Kind::NULL_KEYWORD:             return Construct<IR::NullKeyword>(storage, pool);
    case Kind::RETURN_KEYWORD:           return Construct<IR::ReturnKeyword>(storage, pool);
    case Kind::SUPER_KEYWORD:            return Construct<IR::SuperKeyword>(storage, pool);
    case Kind::SWITCH_KEYWORD:           return Construct<IR::SwitchKeyword>(storage, pool);
    case Kind::THIS_KEYWORD:             return Construct<IR::ThisKeyword>(storage, pool);
    case Kind::THROW_KEYWORD:            return Construct<IR::ThrowKeyword>(storage, pool);
    case Kind::TRUE_KEYWORD:             return Construct<IR::TrueKeyword>(storage, pool);
    case Kind::TRY_KEYWORD:              return Construct<IR::TryKeyword>(storage, pool);
    case Kind::TYPE_OF_KEYWORD:          return Construct<IR::TypeOfKeyword>(storage, pool);
    case Kind::VAR_KEYWORD:              return Construct<IR::VarKeyword>(storage, pool);
    case Kind::VOID_KEYWORD:             return Construct<IR::VoidKeyword>(storage, pool);
    case Kind::WHILE_KEYWORD:            return Construct<IR::WhileKeyword>(storage, pool);
    case Kind::WITH_KEYWORD:             return Construct<IR::WithKeyword>(storage, pool);
    case Kind::IMPLEMENTS_KEYWORD:       return Construct<IR::ImplementsKeyword>(storage, pool);
    case Kind::INTERFACE_KEYWORD:        return Construct<IR::InterfaceKeyword>(storage, pool);
    case Kind::LET_KEYWORD:              return Construct<IR::LetKeyword>(storage, pool);
    case Kind::PACKAGE_KEYWORD:          return Construct<IR::PackageKeyword>(storage, pool);
    case Kind::PRIVATE_KEYWORD:          return Construct<IR::PrivateKeyword>(storage, pool);
    case Kind::PROTECTED_KEYWORD:        return Construct<IR::ProtectedKeyword>(storage, pool);
    case Kind::PUBLIC_KEYWORD:           return Construct<IR::PublicKeyword>(storage, pool);
    case Kind::STATIC_KEYWORD:           return Construct<IR::StaticKeyword>(storage, pool);
    case Kind::YIELD_KEYWORD:            return Construct<IR::YieldKeyword>(storage, pool);
    case Kind::ABSTRACT_KEYWORD:         return Construct<IR::AbstractKeyword>(storage, pool);
    case Kind::ACCESSOR_KEYWORD:         return Construct<IR::AccessorKeyword>(storage, pool);
    case Kind::AS_KEYWORD:               return Construct<IR::AsKeyword>(storage, pool);
    case Kind::ASSERTS_KEYWORD:          return Construct<IR::AssertsKeyword>(storage, pool);
    case Kind::ASSERT_KEYWORD:           return Construct<IR::AssertKeyword>(storage, pool);
    case Kind::ANY_KEYWORD:              return Construct<IR::AnyKeyword>(storage, pool);
    case Kind::ASYNC_KEYWORD:            return Construct<IR::AsyncKeyword>(storage, pool);
    case Kind::AWAIT_KEYWORD:            return Construct<IR::AwaitKeyword>(storage, pool);
    case Kind::BOOLEAN_KEYWORD:          return Construct<IR::BooleanKeyword>(storage, pool);
    case Kind::CONSTRUCTOR_KEYWORD:      return Construct<IR::ConstructorKeyword>(storage, pool);
    case Kind::DECLARE_KEYWORD:          return Construct<IR::DeclareKeyword>(storage, pool);
    case Kind::GET_KEYWORD:              return Construct<IR::GetKeyword>(storage, pool);
    case Kind::IMMEDIATE_KEYWORD:        return Construct<IR::ImmediateKeyword>(storage, pool);
    case Kind::INFER_KEYWORD:            return Construct<IR::InferKeyword>(storage, pool);
    case Kind::INTRINSIC_KEYWORD:        return Construct<IR::IntrinsicKeyword>(storage, pool);
    case Kind::IS_KEYWORD:               return Construct<IR::IsKeyword>(storage, pool);
    case Kind::KEY_OF_KEYWORD:           return Construct<IR::KeyOfKeyword>(storage, pool);
    case Kind::MODULE_KEYWORD:           return Construct<IR::ModuleKeyword>(storage, pool);
    case Kind::NAMESPACE_KEYWORD:        return Construct<IR::NamespaceKeyword>(storage, pool);
    case Kind::NEVER_KEYWORD:            return Construct<IR::NeverKeyword>(storage, pool);
    case Kind::OUT_KEYWORD:              return Construct<IR::OutKeyword>(storage, pool);
    case Kind::READONLY_KEYWORD:         return Construct<IR::ReadonlyKeyword>(storage, pool);
    case Kind::REQUIRE_KEYWORD:          return Construct<IR::RequireKeyword>(storage, pool);
    case Kind::NUMBER_KEYWORD:           return Construct<IR::NumberKeyword>(storage, pool);
    case Kind::OBJECT_KEYWORD:           return Construct<IR::ObjectKeyword>(storage, pool);
    case Kind::SATISFIES_KEYWORD:        return Construct<IR::SatisfiesKeyword>(storage, pool);
    case Kind::SET_KEYWORD:              return Construct<IR::SetKeyword>(storage, pool);
    case Kind::STRING_KEYWORD:           return Construct<IR::StringKeyword>(storage, pool);
    case Kind::SYMBOL_KEYWORD:           return Construct<IR::SymbolKeyword>(storage, pool);
    case Kind::TYPE_KEYWORD:             return Construct<IR::TypeKeyword>(storage, pool);
    case Kind::UNDEFINED_KEYWORD:        return Construct<IR::UndefinedKeyword>(storage, pool);
    case Kind::UNIQUE_KEYWORD:           return Construct<IR::UniqueKeyword>(storage, pool);
    case Kind::UNKNOWN_KEYWORD:          return Construct<IR::UnknownKeyword>(storage, pool);
    case Kind::USING_KEYWORD:            return Construct<IR::UsingKeyword>(storage, pool);
    case Kind::FROM_KEYWORD:             return Construct<IR::FromKeyword>(storage, pool);
    case Kind::GLOBAL_KEYWORD:           return Construct<IR::GlobalKeyword>(storage, pool);
    case Kind::BIG_INT_KEYWORD:          return Construct<IR::BigIntKeyword>(storage, pool);
    case Kind::OVERRIDE_KEYWORD:         return Construct<IR::OverrideKeyword>(storage, pool);
    case Kind::OF_KEYWORD:               return Construct<IR::OfKeyword>(storage, pool);
    case Kind::DEFER_KEYWORD:            return Construct<IR::DeferKeyword>(storage, pool);
    case Kind::QUALIFIED_NAME:           return Construct<IR::QualifiedName>(storage, pool);
    case Kind::COMPUTED_PROPERTY_NAME:   return Construct<IR::ComputedPropertyName>(storage, pool);
    case Kind::TYPE_PARAMETER:           return Construct<IR::TypeParameter>(storage, pool);
    case Kind::PARAMETER:                return Construct<IR::Parameter>(storage, pool);
    case Kind::DECORATOR:                return Construct<IR::Decorator>(storage, pool);
    case Kind::PROPERTY_SIGNATURE:       return Construct<IR::PropertySignature>(storage, pool);
    case Kind::PROPERTY_DECLARATION:     return Construct<IR::PropertyDeclaration>(storage, pool);
    case Kind::METHOD_SIGNATURE:         return Construct<IR::MethodSignature>(storage, pool);
    case Kind::METHOD_DECLARATION:       return Construct<IR::MethodDeclaration>(storage, pool);
    case Kind::CLASS_STATIC_BLOCK_DECLARATION:
        return Construct<IR::ClassStaticBlockDeclaration>(storage, pool);
    case Kind::CONSTRUCTOR:           return Construct<IR::Constructor>(storage, pool);
    case Kind::GET_ACCESSOR:          return Construct<IR::GetAccessor>(storage, pool);
    case Kind::SET_ACCESSOR:          return Construct<IR::SetAccessor>(storage, pool);
    case Kind::CALL_SIGNATURE:        return Construct<IR::CallSignature>(storage, pool);
    case Kind::CONSTRUCT_SIGNATURE:   return Construct<IR::ConstructSignature>(storage, pool);
    case Kind::INDEX_SIGNATURE:       return Construct<IR::IndexSignature>(storage, pool);
    case Kind::TYPE_PREDICATE:        return Construct<IR::TypePredicate>(storage, pool);
    case Kind::TYPE_REFERENCE:        return Construct<IR::TypeReference>(storage, pool);
    case Kind::FUNCTION_TYPE:         return Construct<IR::FunctionType>(storage, pool);
    case Kind::CONSTRUCTOR_TYPE:      return Construct<IR::ConstructorType>(storage, pool);
    case Kind::TYPE_QUERY:            return Construct<IR::TypeQuery>(storage, pool);
    case Kind::TYPE_LITERAL:          return Construct<IR::TypeLiteral>(storage, pool);
    case Kind::ARRAY_TYPE:            return Construct<IR::ArrayType>(storage, pool);
    case Kind::TUPLE_TYPE:            return Construct<IR::TupleType>(storage, pool);
    case Kind::OPTIONAL_TYPE:         return Construct<IR::OptionalType>(storage, pool);
    case Kind::REST_TYPE:             return Construct<IR::RestType>(storage, pool);
    case Kind::UNION_TYPE:            return Construct<IR::UnionType>(storage, pool);
    case Kind::INTERSECTION_TYPE:     return Construct<IR::IntersectionType>(storage, pool);
    case Kind::CONDITIONAL_TYPE:      return Construct<IR::ConditionalType>(storage, pool);
    case Kind::INFER_TYPE:            return Construct<IR::InferType>(storage, pool);
    case Kind::PARENTHESIZED_TYPE:    return Construct<IR::ParenthesizedType>(storage, pool);
    case Kind::THIS_TYPE:             return Construct<IR::ThisType>(storage, pool);
    case Kind::TYPE_OPERATOR:         return Construct<IR::TypeOperator>(storage, pool);
    case Kind::INDEXED_ACCESS_TYPE:   return Construct<IR::IndexedAccessType>(storage, pool);
    case Kind::MAPPED_TYPE:           return Construct<IR::MappedType>(storage, pool);
    case Kind::LITERAL_TYPE:          return Construct<IR::LiteralType>(storage, pool);
    case Kind::NAMED_TUPLE_MEMBER:    return Construct<IR::NamedTupleMember>(storage, pool);
    case Kind::TEMPLATE_LITERAL_TYPE: return Construct<IR::TemplateLiteralType>(storage, pool);
    case Kind::TEMPLATE_LITERAL_TYPE_SPAN:
        return Construct<IR::TemplateLiteralTypeSpan>(storage, pool);
    case Kind::IMPORT_TYPE:            return Construct<IR::ImportType>(storage, pool);
    case Kind::OBJECT_BINDING_PATTERN: return Construct<IR::ObjectBindingPattern>(storage, pool);
    case Kind::ARRAY_BINDING_PATTERN:  return Construct<IR::ArrayBindingPattern>(storage, pool);
    case Kind::BINDING_ELEMENT:        return Construct<IR::BindingElement>(storage, pool);
    case Kind::ARRAY_LITERAL_EXPRESSION:
        return Construct<IR::ArrayLiteralExpression>(storage, pool);
    case Kind::OBJECT_LITERAL_EXPRESSION:
        return Construct<IR::ObjectLiteralExpression>(storage, pool);
    case Kind::PROPERTY_ACCESS_EXPRESSION:
        return Construct<IR::PropertyAccessExpression>(storage, pool);
    case Kind::ELEMENT_ACCESS_EXPRESSION:
        return Construct<IR::ElementAccessExpression>(storage, pool);
    case Kind::CALL_EXPRESSION: return Construct<IR::CallExpression>(storage, pool);
    case Kind::NEW_EXPRESSION:  return Construct<IR::NewExpression>(storage, pool);
    case Kind::TAGGED_TEMPLATE_EXPRESSION:
        return Construct<IR::TaggedTemplateExpression>(storage, pool);
    case Kind::TYPE_ASSERTION_EXPRESSION:
        return Construct<IR::TypeAssertionExpression>(storage, pool);
    case Kind::PARENTHESIZED_EXPRESSION:
        return Construct<IR::ParenthesizedExpression>(storage, pool);
    case Kind::FUNCTION_EXPRESSION:     return Construct<IR::FunctionExpression>(storage, pool);
    case Kind::ARROW_FUNCTION:          return Construct<IR::ArrowFunction>(storage, pool);
    case Kind::DELETE_EXPRESSION:       return Construct<IR::DeleteExpression>(storage, pool);
    case Kind::TYPE_OF_EXPRESSION:      return Construct<IR::TypeOfExpression>(storage, pool);
    case Kind::VOID_EXPRESSION:         return Construct<IR::VoidExpression>(storage, pool);
    case Kind::AWAIT_EXPRESSION:        return Construct<IR::AwaitExpression>(storage, pool);
    case Kind::PREFIX_UNARY_EXPRESSION: return Construct<IR::PrefixUnaryExpression>(storage, pool);
    case Kind::POSTFIX_UNARY_EXPRESSION:
        return Construct<IR::PostfixUnaryExpression>(storage, pool);
    case Kind::BINARY_EXPRESSION:      return Construct<IR::BinaryExpression>(storage, pool);
    case Kind::CONDITIONAL_EXPRESSION: return Construct<IR::ConditionalExpression>(storage, pool);
    case Kind::TEMPLATE_EXPRESSION:    return Construct<IR::TemplateExpression>(storage, pool);
    case Kind::YIELD_EXPRESSION:       return Construct<IR::YieldExpression>(storage, pool);
    case Kind::SPREAD_ELEMENT:         return Construct<IR::SpreadElement>(storage, pool);
    case Kind::CLASS_EXPRESSION:       return Construct<IR::ClassExpression>(storage, pool);
    case Kind::OMITTED_EXPRESSION:     return Construct<IR::OmittedExpression>(storage, pool);
    case Kind::EXPRESSION_WITH_TYPE_ARGUMENTS:
        return Construct<IR::ExpressionWithTypeArguments>(storage, pool);
    case Kind::AS_EXPRESSION:           return Construct<IR::AsExpression>(storage, pool);
    case Kind::NON_NULL_EXPRESSION:     return Construct<IR::NonNullExpression>(storage, pool);
    case Kind::META_PROPERTY:           return Construct<IR::MetaProperty>(storage, pool);
    case Kind::SYNTHETIC_EXPRESSION:    return Construct<IR::SyntheticExpression>(storage, pool);
    case Kind::SATISFIES_EXPRESSION:    return Construct<IR::SatisfiesExpression>(storage, pool);
    case Kind::TEMPLATE_SPAN:           return Construct<IR::TemplateSpan>(storage, pool);
    case Kind::SEMICOLON_CLASS_ELEMENT: return Construct<IR::SemicolonClassElement>(storage, pool);
    case Kind::BLOCK:                   return Construct<IR::Block>(storage, pool);
    case Kind::EMPTY_STATEMENT:         return Construct<IR::EmptyStatement>(storage, pool);
    case Kind::VARIABLE_STATEMENT:      return Construct<IR::VariableStatement>(storage, pool);
    case Kind::EXPRESSION_STATEMENT:    return Construct<IR::ExpressionStatement>(storage, pool);
    case Kind::IF_STATEMENT:            return Construct<IR::IfStatement>(storage, pool);
    case Kind::DO_STATEMENT:            return Construct<IR::DoStatement>(storage, pool);
    case Kind::WHILE_STATEMENT:         return Construct<IR::WhileStatement>(storage, pool);
    case Kind::FOR_STATEMENT:           return Construct<IR::ForStatement>(storage, pool);
    case Kind::FOR_IN_STATEMENT:        return Construct<IR::ForInStatement>(storage, pool);
    case Kind::FOR_OF_STATEMENT:        return Construct<IR::ForOfStatement>(storage, pool);
    case Kind::CONTINUE_STATEMENT:      return Construct<IR::ContinueStatement>(storage, pool);
    case Kind::BREAK_STATEMENT:         return Construct<IR::BreakStatement>(storage, pool);
    case Kind::RETURN_STATEMENT:        return Construct<IR::ReturnStatement>(storage, pool);
    case Kind::WITH_STATEMENT:          return Construct<IR::WithStatement>(storage, pool);
    case Kind::SWITCH_STATEMENT:        return Construct<IR::SwitchStatement>(storage, pool);
    case Kind::LABELED_STATEMENT:       return Construct<IR::LabeledStatement>(storage, pool);
    case Kind::THROW_STATEMENT:         return Construct<IR::ThrowStatement>(storage, pool);
    case Kind::TRY_STATEMENT:           return Construct<IR::TryStatement>(storage, pool);
    case Kind::DEBUGGER_STATEMENT:      return Construct<IR::DebuggerStatement>(storage, pool);
    case Kind::VARIABLE_DECLARATION:    return Construct<IR::VariableDeclaration>(storage, pool);
    case Kind::VARIABLE_DECLARATION_LIST:
        return Construct<IR::VariableDeclarationList>(storage, pool);
    case Kind::FUNCTION_DECLARATION:   return Construct<IR::FunctionDeclaration>(storage, pool);
    case Kind::CLASS_DECLARATION:      return Construct<IR::ClassDeclaration>(storage, pool);
    case Kind::INTERFACE_DECLARATION:  return Construct<IR::InterfaceDeclaration>(storage, pool);
    case Kind::TYPE_ALIAS_DECLARATION: return Construct<IR::TypeAliasDeclaration>(storage, pool);
    case Kind::ENUM_DECLARATION:       return Construct<IR::EnumDeclaration>(storage, pool);
    case Kind::MODULE_DECLARATION:     return Construct<IR::ModuleDeclaration>(storage, pool);
    case Kind::MODULE_BLOCK:           return Construct<IR::ModuleBlock>(storage, pool);
    case Kind::CASE_BLOCK:             return Construct<IR::CaseBlock>(storage, pool);
    case Kind::NAMESPACE_EXPORT_DECLARATION:
        return Construct<IR::NamespaceExportDeclaration>(storage, pool);
    case Kind::IMPORT_EQUALS_DECLARATION:
        return Construct<IR::ImportEqualsDeclaration>(storage, pool);
    case Kind::IMPORT_DECLARATION:  return Construct<IR::ImportDeclaration>(storage, pool);
    case Kind::IMPORT_CLAUSE:       return Construct<IR::ImportClause>(storage, pool);
    case Kind::NAMESPACE_IMPORT:    return Construct<IR::NamespaceImport>(storage, pool);
    case Kind::NAMED_IMPORTS:       return Construct<IR::NamedImports>(storage, pool);
    case Kind::IMPORT_SPECIFIER:    return Construct<IR::ImportSpecifier>(storage, pool);
    case Kind::EXPORT_ASSIGNMENT:   return Construct<IR::ExportAssignment>(storage, pool);
    case Kind::EXPORT_DECLARATION:  return Construct<IR::ExportDeclaration>(storage, pool);
    case Kind::NAMED_EXPORTS:       return Construct<IR::NamedExports>(storage, pool);
    case Kind::NAMESPACE_EXPORT:    return Construct<IR::NamespaceExport>(storage, pool);
    case Kind::EXPORT_SPECIFIER:    return Construct<IR::ExportSpecifier>(storage, pool);
    case Kind::MISSING_DECLARATION: return Construct<IR::MissingDeclaration>(storage, pool);
    case Kind::EXTERNAL_MODULE_REFERENCE:
        return Construct<IR::ExternalModuleReference>(storage, pool);
    case Kind::JSX_ELEMENT:              return Construct<IR::JsxElement>(storage, pool);
    case Kind::JSX_SELF_CLOSING_ELEMENT: return Construct<IR::JsxSelfClosingElement>(storage, pool);
    case Kind::JSX_OPENING_ELEMENT:      return Construct<IR::JsxOpeningElement>(storage, pool);
    case Kind::JSX_CLOSING_ELEMENT:      return Construct<IR::JsxClosingElement>(storage, pool);
    case Kind::JSX_FRAGMENT:             return Construct<IR::JsxFragment>(storage, pool);
    case Kind::JSX_OPENING_FRAGMENT:     return Construct<IR::JsxOpeningFragment>(storage, pool);
    case Kind::JSX_CLOSING_FRAGMENT:     return Construct<IR::JsxClosingFragment>(storage, pool);
    case Kind::JSX_ATTRIBUTE:            return Construct<IR::JsxAttribute>(storage, pool);
    case Kind::JSX_ATTRIBUTES:           return Construct<IR::JsxAttributes>(storage, pool);
    case Kind::JSX_SPREAD_ATTRIBUTE:     return Construct<IR::JsxSpreadAttribute>(storage, pool);
    case Kind::JSX_EXPRESSION:           return Construct<IR::JsxExpression>(storage, pool);
    case Kind::JSX_NAMESPACED_NAME:      return Construct<IR::JsxNamespacedName>(storage, pool);
    case Kind::CASE_CLAUSE:              return Construct<IR::CaseClause>(storage, pool);
    case Kind::DEFAULT_CLAUSE:           return Construct<IR::DefaultClause>(storage, pool);
    case Kind::HERITAGE_CLAUSE:          return Construct<IR::HeritageClause>(storage, pool);
    case Kind::CATCH_CLAUSE:             return Construct<IR::CatchClause>(storage, pool);
    case Kind::IMPORT_ATTRIBUTES:        return Construct<IR::ImportAttributes>(storage, pool);
    case Kind::IMPORT_ATTRIBUTE:         return Construct<IR::ImportAttribute>(storage, pool);
    case Kind::PROPERTY_ASSIGNMENT:      return Construct<IR::PropertyAssignment>(storage, pool);
    case Kind::SHORTHAND_PROPERTY_ASSIGNMENT:
        return Construct<IR::ShorthandPropertyAssignment>(storage, pool);
    case Kind::SPREAD_ASSIGNMENT:       return Construct<IR::SpreadAssignment>(storage, pool);
    case Kind::ENUM_MEMBER:             return Construct<IR::EnumMember>(storage, pool);
    case Kind::SOURCE_FILE:             return Construct<IR::SourceFile>(storage, pool);
    case Kind::JSDOC_TYPE_EXPRESSION:   return Construct<IR::JSDocTypeExpression>(storage, pool);
    case Kind::JSDOC_NAME_REFERENCE:    return Construct<IR::JSDocNameReference>(storage, pool);
    case Kind::JSDOC_ALL_TYPE:          return Construct<IR::JSDocAllType>(storage, pool);
    case Kind::JSDOC_NULLABLE_TYPE:     return Construct<IR::JSDocNullableType>(storage, pool);
    case Kind::JSDOC_NON_NULLABLE_TYPE: return Construct<IR::JSDocNonNullableType>(storage, pool);
    case Kind::JSDOC_OPTIONAL_TYPE:     return Construct<IR::JSDocOptionalType>(storage, pool);
    case Kind::JSDOC_VARIADIC_TYPE:     return Construct<IR::JSDocVariadicType>(storage, pool);
    case Kind::JSDOC:                   return Construct<IR::JSDoc>(storage, pool);
    case Kind::JSDOC_TEXT:              return Construct<IR::JSDocText>(storage, pool);
    case Kind::JSDOC_TYPE_LITERAL:      return Construct<IR::JSDocTypeLiteral>(storage, pool);
    case Kind::JSDOC_SIGNATURE:         return Construct<IR::JSDocSignature>(storage, pool);
    case Kind::JSDOC_LINK:              return Construct<IR::JSDocLink>(storage, pool);
    case Kind::JSDOC_LINK_CODE:         return Construct<IR::JSDocLinkCode>(storage, pool);
    case Kind::JSDOC_LINK_PLAIN:        return Construct<IR::JSDocLinkPlain>(storage, pool);
    case Kind::JSDOC_UNKNOWN_TAG:       return Construct<IR::JSDocUnknownTag>(storage, pool);
    case Kind::JSDOC_AUGMENTS_TAG:      return Construct<IR::JSDocAugmentsTag>(storage, pool);
    case Kind::JSDOC_IMPLEMENTS_TAG:    return Construct<IR::JSDocImplementsTag>(storage, pool);
    case Kind::JSDOC_DEPRECATED_TAG:    return Construct<IR::JSDocDeprecatedTag>(storage, pool);
    case Kind::JSDOC_PUBLIC_TAG:        return Construct<IR::JSDocPublicTag>(storage, pool);
    case Kind::JSDOC_PRIVATE_TAG:       return Construct<IR::JSDocPrivateTag>(storage, pool);
    case Kind::JSDOC_PROTECTED_TAG:     return Construct<IR::JSDocProtectedTag>(storage, pool);
    case Kind::JSDOC_READONLY_TAG:      return Construct<IR::JSDocReadonlyTag>(storage, pool);
    case Kind::JSDOC_OVERRIDE_TAG:      return Construct<IR::JSDocOverrideTag>(storage, pool);
    case Kind::JSDOC_CALLBACK_TAG:      return Construct<IR::JSDocCallbackTag>(storage, pool);
    case Kind::JSDOC_OVERLOAD_TAG:      return Construct<IR::JSDocOverloadTag>(storage, pool);
    case Kind::JSDOC_PARAMETER_TAG:     return Construct<IR::JSDocParameterTag>(storage, pool);
    case Kind::JSDOC_RETURN_TAG:        return Construct<IR::JSDocReturnTag>(storage, pool);
    case Kind::JSDOC_THIS_TAG:          return Construct<IR::JSDocThisTag>(storage, pool);
    case Kind::JSDOC_TYPE_TAG:          return Construct<IR::JSDocTypeTag>(storage, pool);
    case Kind::JSDOC_TEMPLATE_TAG:      return Construct<IR::JSDocTemplateTag>(storage, pool);
    case Kind::JSDOC_TYPEDEF_TAG:       return Construct<IR::JSDocTypedefTag>(storage, pool);
    case Kind::JSDOC_SEE_TAG:           return Construct<IR::JSDocSeeTag>(storage, pool);
    case Kind::JSDOC_PROPERTY_TAG:      return Construct<IR::JSDocPropertyTag>(storage, pool);
    case Kind::JSDOC_THROWS_TAG:        return Construct<IR::JSDocThrowsTag>(storage, pool);
    case Kind::JSDOC_SATISFIES_TAG:     return Construct<IR::JSDocSatisfiesTag>(storage, pool);
    case Kind::JSDOC_IMPORT_TAG:        return Construct<IR::JSDocImportTag>(storage, pool);
    case Kind::SYNTAX_LIST:             return Construct<IR::SyntaxList>(storage, pool);
    case Kind::JSTYPE_ALIAS_DECLARATION:
        return Construct<IR::JSTypeAliasDeclaration>(storage, pool);
    case Kind::JSIMPORT_DECLARATION:  return Construct<IR::JSImportDeclaration>(storage, pool);
    case Kind::NOT_EMITTED_STATEMENT: return Construct<IR::NotEmittedStatement>(storage, pool);
    case Kind::PARTIALLY_EMITTED_EXPRESSION:
        return Construct<IR::PartiallyEmittedExpression>(storage, pool);
    case Kind::SYNTHETIC_REFERENCE_EXPRESSION:
        return Construct<IR::SyntheticReferenceExpression>(storage, pool);
    case Kind::NOT_EMITTED_TYPE_ELEMENT: return Construct<IR::NotEmittedTypeElement>(storage, pool);
    default:                             throw std::out_of_range(Strings::kInvalidKind);
    }
}

}
