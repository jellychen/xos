/**
 * @file ir-kind.h
 * @brief Public TypeScript 7.0.2 syntax discriminants.
 */

#ifndef TSCC_AST_IR_KIND_H
#define TSCC_AST_IR_KIND_H

#include <cstdint>

namespace XOS::TSCC {

/**
 * @brief Token, trivia and node kinds shared by the scanner, parser and optimizer.
 */
enum class Kind : std::uint16_t {
    /**
     * @brief Retains input that did not match a lexical rule.
     */
    UNKNOWN = 0,

    /**
     * @brief Terminates the syntax tree and owns trailing file trivia.
     */
    END_OF_FILE = 1,

    /**
     * @brief Retains the SingleLineCommentTrivia source range for accurate source
     * reconstruction.
     */
    SINGLE_LINE_COMMENT_TRIVIA = 2,

    /**
     * @brief Retains the MultiLineCommentTrivia source range for accurate source reconstruction.
     */
    MULTI_LINE_COMMENT_TRIVIA = 3,

    /**
     * @brief Retains the NewLineTrivia source range for accurate source reconstruction.
     */
    NEW_LINE_TRIVIA = 4,

    /**
     * @brief Retains the WhitespaceTrivia source range for accurate source reconstruction.
     */
    WHITESPACE_TRIVIA = 5,

    /**
     * @brief Retains the ConflictMarkerTrivia source range for accurate source reconstruction.
     */
    CONFLICT_MARKER_TRIVIA = 6,

    /**
     * @brief Retains the NonTextFileMarkerTrivia source range for accurate source
     * reconstruction.
     */
    NON_TEXT_FILE_MARKER_TRIVIA = 7,

    /**
     * @brief Preserves a numeric spelling for number evaluation and folding.
     */
    NUMERIC_LITERAL = 8,

    /**
     * @brief Represents an arbitrary precision integer with the bigint suffix.
     */
    BIG_INT_LITERAL = 9,

    /**
     * @brief Stores a quoted string including its original escapes.
     */
    STRING_LITERAL = 10,

    /**
     * @brief Preserves literal element content between JSX tags or expressions.
     */
    JSX_TEXT = 11,

    /**
     * @brief Retains the JsxTextAllWhiteSpaces source range for accurate source reconstruction.
     */
    JSX_TEXT_ALL_WHITE_SPACES = 12,

    /**
     * @brief Stores the pattern and flags used to construct a RegExp.
     */
    REGULAR_EXPRESSION_LITERAL = 13,

    /**
     * @brief Represents a template with no interpolated values.
     */
    NO_SUBSTITUTION_TEMPLATE_LITERAL = 14,

    /**
     * @brief Starts a template and opens its first substitution.
     */
    TEMPLATE_HEAD = 15,

    /**
     * @brief Ends one substitution and introduces the next.
     */
    TEMPLATE_MIDDLE = 16,

    /**
     * @brief Ends the last substitution and closes the template.
     */
    TEMPLATE_TAIL = 17,

    /**
     * @brief Preserves the spelling '{' as a distinct OpenBraceToken token.
     */
    OPEN_BRACE_TOKEN = 18,

    /**
     * @brief Preserves the spelling '}' as a distinct CloseBraceToken token.
     */
    CLOSE_BRACE_TOKEN = 19,

    /**
     * @brief Preserves the spelling '(' as a distinct OpenParenToken token.
     */
    OPEN_PAREN_TOKEN = 20,

    /**
     * @brief Preserves the spelling ')' as a distinct CloseParenToken token.
     */
    CLOSE_PAREN_TOKEN = 21,

    /**
     * @brief Preserves the spelling '[' as a distinct OpenBracketToken token.
     */
    OPEN_BRACKET_TOKEN = 22,

    /**
     * @brief Preserves the spelling ']' as a distinct CloseBracketToken token.
     */
    CLOSE_BRACKET_TOKEN = 23,

    /**
     * @brief Preserves the spelling '.' as a distinct DotToken token.
     */
    DOT_TOKEN = 24,

    /**
     * @brief Preserves the spelling '...' as a distinct DotDotDotToken token.
     */
    DOT_DOT_DOT_TOKEN = 25,

    /**
     * @brief Preserves the spelling ';' as a distinct SemicolonToken token.
     */
    SEMICOLON_TOKEN = 26,

    /**
     * @brief Preserves the spelling ',' as a distinct CommaToken token.
     */
    COMMA_TOKEN = 27,

    /**
     * @brief Preserves the spelling '?.' as a distinct QuestionDotToken token.
     */
    QUESTION_DOT_TOKEN = 28,

    /**
     * @brief Preserves the spelling '<' as a distinct LessThanToken token.
     */
    LESS_THAN_TOKEN = 29,

    /**
     * @brief Preserves the spelling '</' as a distinct LessThanSlashToken token.
     */
    LESS_THAN_SLASH_TOKEN = 30,

    /**
     * @brief Preserves the spelling '>' as a distinct GreaterThanToken token.
     */
    GREATER_THAN_TOKEN = 31,

    /**
     * @brief Preserves the spelling '<=' as a distinct LessThanEqualsToken token.
     */
    LESS_THAN_EQUALS_TOKEN = 32,

    /**
     * @brief Preserves the spelling '>=' as a distinct GreaterThanEqualsToken token.
     */
    GREATER_THAN_EQUALS_TOKEN = 33,

    /**
     * @brief Preserves the spelling '==' as a distinct EqualsEqualsToken token.
     */
    EQUALS_EQUALS_TOKEN = 34,

    /**
     * @brief Preserves the spelling '!=' as a distinct ExclamationEqualsToken token.
     */
    EXCLAMATION_EQUALS_TOKEN = 35,

    /**
     * @brief Preserves the spelling '===' as a distinct EqualsEqualsEqualsToken token.
     */
    EQUALS_EQUALS_EQUALS_TOKEN = 36,

    /**
     * @brief Preserves the spelling '!==' as a distinct ExclamationEqualsEqualsToken token.
     */
    EXCLAMATION_EQUALS_EQUALS_TOKEN = 37,

    /**
     * @brief Preserves the spelling '=>' as a distinct EqualsGreaterThanToken token.
     */
    EQUALS_GREATER_THAN_TOKEN = 38,

    /**
     * @brief Preserves the spelling '+' as a distinct PlusToken token.
     */
    PLUS_TOKEN = 39,

    /**
     * @brief Preserves the spelling '-' as a distinct MinusToken token.
     */
    MINUS_TOKEN = 40,

    /**
     * @brief Preserves the spelling '*' as a distinct AsteriskToken token.
     */
    ASTERISK_TOKEN = 41,

    /**
     * @brief Preserves the spelling '**' as a distinct AsteriskAsteriskToken token.
     */
    ASTERISK_ASTERISK_TOKEN = 42,

    /**
     * @brief Preserves the spelling '/' as a distinct SlashToken token.
     */
    SLASH_TOKEN = 43,

    /**
     * @brief Preserves the spelling '%' as a distinct PercentToken token.
     */
    PERCENT_TOKEN = 44,

    /**
     * @brief Preserves the spelling '++' as a distinct PlusPlusToken token.
     */
    PLUS_PLUS_TOKEN = 45,

    /**
     * @brief Preserves the spelling '--' as a distinct MinusMinusToken token.
     */
    MINUS_MINUS_TOKEN = 46,

    /**
     * @brief Preserves the spelling '<<' as a distinct LessThanLessThanToken token.
     */
    LESS_THAN_LESS_THAN_TOKEN = 47,

    /**
     * @brief Preserves the spelling '>>' as a distinct GreaterThanGreaterThanToken token.
     */
    GREATER_THAN_GREATER_THAN_TOKEN = 48,

    /**
     * @brief Preserves the spelling '>>>' as a distinct GreaterThanGreaterThanGreaterThanToken
     * token.
     */
    GREATER_THAN_GREATER_THAN_GREATER_THAN_TOKEN = 49,

    /**
     * @brief Preserves the spelling '&' as a distinct AmpersandToken token.
     */
    AMPERSAND_TOKEN = 50,

    /**
     * @brief Preserves the spelling '|' as a distinct BarToken token.
     */
    BAR_TOKEN = 51,

    /**
     * @brief Preserves the spelling '^' as a distinct CaretToken token.
     */
    CARET_TOKEN = 52,

    /**
     * @brief Preserves the spelling '!' as a distinct ExclamationToken token.
     */
    EXCLAMATION_TOKEN = 53,

    /**
     * @brief Preserves the spelling '~' as a distinct TildeToken token.
     */
    TILDE_TOKEN = 54,

    /**
     * @brief Preserves the spelling '&&' as a distinct AmpersandAmpersandToken token.
     */
    AMPERSAND_AMPERSAND_TOKEN = 55,

    /**
     * @brief Preserves the spelling '||' as a distinct BarBarToken token.
     */
    BAR_BAR_TOKEN = 56,

    /**
     * @brief Preserves the spelling '?' as a distinct QuestionToken token.
     */
    QUESTION_TOKEN = 57,

    /**
     * @brief Preserves the spelling ':' as a distinct ColonToken token.
     */
    COLON_TOKEN = 58,

    /**
     * @brief Preserves the spelling '@' as a distinct AtToken token.
     */
    AT_TOKEN = 59,

    /**
     * @brief Preserves the spelling '??' as a distinct QuestionQuestionToken token.
     */
    QUESTION_QUESTION_TOKEN = 60,

    /**
     * @brief Preserves the spelling '`' as a distinct BacktickToken token.
     */
    BACKTICK_TOKEN = 61,

    /**
     * @brief Preserves the spelling '#' as a distinct HashToken token.
     */
    HASH_TOKEN = 62,

    /**
     * @brief Preserves the spelling '=' as a distinct EqualsToken token.
     */
    EQUALS_TOKEN = 63,

    /**
     * @brief Preserves the spelling '+=' as a distinct PlusEqualsToken token.
     */
    PLUS_EQUALS_TOKEN = 64,

    /**
     * @brief Preserves the spelling '-=' as a distinct MinusEqualsToken token.
     */
    MINUS_EQUALS_TOKEN = 65,

    /**
     * @brief Preserves the spelling '*=' as a distinct AsteriskEqualsToken token.
     */
    ASTERISK_EQUALS_TOKEN = 66,

    /**
     * @brief Preserves the spelling '**=' as a distinct AsteriskAsteriskEqualsToken token.
     */
    ASTERISK_ASTERISK_EQUALS_TOKEN = 67,

    /**
     * @brief Preserves the spelling '/=' as a distinct SlashEqualsToken token.
     */
    SLASH_EQUALS_TOKEN = 68,

    /**
     * @brief Preserves the spelling '%=' as a distinct PercentEqualsToken token.
     */
    PERCENT_EQUALS_TOKEN = 69,

    /**
     * @brief Preserves the spelling '<<=' as a distinct LessThanLessThanEqualsToken token.
     */
    LESS_THAN_LESS_THAN_EQUALS_TOKEN = 70,

    /**
     * @brief Preserves the spelling '>>=' as a distinct GreaterThanGreaterThanEqualsToken token.
     */
    GREATER_THAN_GREATER_THAN_EQUALS_TOKEN = 71,

    /**
     * @brief Preserves the spelling '>>>=' as a distinct
     * GreaterThanGreaterThanGreaterThanEqualsToken token.
     */
    GREATER_THAN_GREATER_THAN_GREATER_THAN_EQUALS_TOKEN = 72,

    /**
     * @brief Preserves the spelling '&=' as a distinct AmpersandEqualsToken token.
     */
    AMPERSAND_EQUALS_TOKEN = 73,

    /**
     * @brief Preserves the spelling '|=' as a distinct BarEqualsToken token.
     */
    BAR_EQUALS_TOKEN = 74,

    /**
     * @brief Preserves the spelling '||=' as a distinct BarBarEqualsToken token.
     */
    BAR_BAR_EQUALS_TOKEN = 75,

    /**
     * @brief Preserves the spelling '&&=' as a distinct AmpersandAmpersandEqualsToken token.
     */
    AMPERSAND_AMPERSAND_EQUALS_TOKEN = 76,

    /**
     * @brief Preserves the spelling '??=' as a distinct QuestionQuestionEqualsToken token.
     */
    QUESTION_QUESTION_EQUALS_TOKEN = 77,

    /**
     * @brief Preserves the spelling '^=' as a distinct CaretEqualsToken token.
     */
    CARET_EQUALS_TOKEN = 78,

    /**
     * @brief Names a binding or refers to a value, type or property.
     */
    IDENTIFIER = 79,

    /**
     * @brief Names a private member scoped to its declaring class.
     */
    PRIVATE_IDENTIFIER = 80,

    /**
     * @brief Retains the JSDocCommentTextToken source range for accurate source reconstruction.
     */
    JSDOC_COMMENT_TEXT_TOKEN = 81,

    /**
     * @brief Preserves the spelling 'break' as a distinct BreakKeyword token.
     */
    BREAK_KEYWORD = 82,

    /**
     * @brief Preserves the spelling 'case' as a distinct CaseKeyword token.
     */
    CASE_KEYWORD = 83,

    /**
     * @brief Preserves the spelling 'catch' as a distinct CatchKeyword token.
     */
    CATCH_KEYWORD = 84,

    /**
     * @brief Preserves the spelling 'class' as a distinct ClassKeyword token.
     */
    CLASS_KEYWORD = 85,

    /**
     * @brief Preserves the spelling 'const' as a distinct ConstKeyword token.
     */
    CONST_KEYWORD = 86,

    /**
     * @brief Preserves the spelling 'continue' as a distinct ContinueKeyword token.
     */
    CONTINUE_KEYWORD = 87,

    /**
     * @brief Preserves the spelling 'debugger' as a distinct DebuggerKeyword token.
     */
    DEBUGGER_KEYWORD = 88,

    /**
     * @brief Preserves the spelling 'default' as a distinct DefaultKeyword token.
     */
    DEFAULT_KEYWORD = 89,

    /**
     * @brief Preserves the spelling 'delete' as a distinct DeleteKeyword token.
     */
    DELETE_KEYWORD = 90,

    /**
     * @brief Preserves the spelling 'do' as a distinct DoKeyword token.
     */
    DO_KEYWORD = 91,

    /**
     * @brief Preserves the spelling 'else' as a distinct ElseKeyword token.
     */
    ELSE_KEYWORD = 92,

    /**
     * @brief Preserves the spelling 'enum' as a distinct EnumKeyword token.
     */
    ENUM_KEYWORD = 93,

    /**
     * @brief Preserves the spelling 'export' as a distinct ExportKeyword token.
     */
    EXPORT_KEYWORD = 94,

    /**
     * @brief Preserves the spelling 'extends' as a distinct ExtendsKeyword token.
     */
    EXTENDS_KEYWORD = 95,

    /**
     * @brief Preserves the spelling 'false' as a distinct FalseKeyword token.
     */
    FALSE_KEYWORD = 96,

    /**
     * @brief Preserves the spelling 'finally' as a distinct FinallyKeyword token.
     */
    FINALLY_KEYWORD = 97,

    /**
     * @brief Preserves the spelling 'for' as a distinct ForKeyword token.
     */
    FOR_KEYWORD = 98,

    /**
     * @brief Preserves the spelling 'function' as a distinct FunctionKeyword token.
     */
    FUNCTION_KEYWORD = 99,

    /**
     * @brief Preserves the spelling 'if' as a distinct IfKeyword token.
     */
    IF_KEYWORD = 100,

    /**
     * @brief Preserves the spelling 'import' as a distinct ImportKeyword token.
     */
    IMPORT_KEYWORD = 101,

    /**
     * @brief Preserves the spelling 'in' as a distinct InKeyword token.
     */
    IN_KEYWORD = 102,

    /**
     * @brief Preserves the spelling 'instanceof' as a distinct InstanceOfKeyword token.
     */
    INSTANCE_OF_KEYWORD = 103,

    /**
     * @brief Preserves the spelling 'new' as a distinct NewKeyword token.
     */
    NEW_KEYWORD = 104,

    /**
     * @brief Preserves the spelling 'null' as a distinct NullKeyword token.
     */
    NULL_KEYWORD = 105,

    /**
     * @brief Preserves the spelling 'return' as a distinct ReturnKeyword token.
     */
    RETURN_KEYWORD = 106,

    /**
     * @brief Preserves the spelling 'super' as a distinct SuperKeyword token.
     */
    SUPER_KEYWORD = 107,

    /**
     * @brief Preserves the spelling 'switch' as a distinct SwitchKeyword token.
     */
    SWITCH_KEYWORD = 108,

    /**
     * @brief Preserves the spelling 'this' as a distinct ThisKeyword token.
     */
    THIS_KEYWORD = 109,

    /**
     * @brief Preserves the spelling 'throw' as a distinct ThrowKeyword token.
     */
    THROW_KEYWORD = 110,

    /**
     * @brief Preserves the spelling 'true' as a distinct TrueKeyword token.
     */
    TRUE_KEYWORD = 111,

    /**
     * @brief Preserves the spelling 'try' as a distinct TryKeyword token.
     */
    TRY_KEYWORD = 112,

    /**
     * @brief Preserves the spelling 'typeof' as a distinct TypeOfKeyword token.
     */
    TYPE_OF_KEYWORD = 113,

    /**
     * @brief Preserves the spelling 'var' as a distinct VarKeyword token.
     */
    VAR_KEYWORD = 114,

    /**
     * @brief Preserves the spelling 'void' as a distinct VoidKeyword token.
     */
    VOID_KEYWORD = 115,

    /**
     * @brief Preserves the spelling 'while' as a distinct WhileKeyword token.
     */
    WHILE_KEYWORD = 116,

    /**
     * @brief Preserves the spelling 'with' as a distinct WithKeyword token.
     */
    WITH_KEYWORD = 117,

    /**
     * @brief Preserves the spelling 'implements' as a distinct ImplementsKeyword token.
     */
    IMPLEMENTS_KEYWORD = 118,

    /**
     * @brief Preserves the spelling 'interface' as a distinct InterfaceKeyword token.
     */
    INTERFACE_KEYWORD = 119,

    /**
     * @brief Preserves the spelling 'let' as a distinct LetKeyword token.
     */
    LET_KEYWORD = 120,

    /**
     * @brief Preserves the spelling 'package' as a distinct PackageKeyword token.
     */
    PACKAGE_KEYWORD = 121,

    /**
     * @brief Preserves the spelling 'private' as a distinct PrivateKeyword token.
     */
    PRIVATE_KEYWORD = 122,

    /**
     * @brief Preserves the spelling 'protected' as a distinct ProtectedKeyword token.
     */
    PROTECTED_KEYWORD = 123,

    /**
     * @brief Preserves the spelling 'public' as a distinct PublicKeyword token.
     */
    PUBLIC_KEYWORD = 124,

    /**
     * @brief Preserves the spelling 'static' as a distinct StaticKeyword token.
     */
    STATIC_KEYWORD = 125,

    /**
     * @brief Preserves the spelling 'yield' as a distinct YieldKeyword token.
     */
    YIELD_KEYWORD = 126,

    /**
     * @brief Preserves the spelling 'abstract' as a distinct AbstractKeyword token.
     */
    ABSTRACT_KEYWORD = 127,

    /**
     * @brief Preserves the spelling 'accessor' as a distinct AccessorKeyword token.
     */
    ACCESSOR_KEYWORD = 128,

    /**
     * @brief Preserves the spelling 'as' as a distinct AsKeyword token.
     */
    AS_KEYWORD = 129,

    /**
     * @brief Preserves the spelling 'asserts' as a distinct AssertsKeyword token.
     */
    ASSERTS_KEYWORD = 130,

    /**
     * @brief Preserves the spelling 'assert' as a distinct AssertKeyword token.
     */
    ASSERT_KEYWORD = 131,

    /**
     * @brief Preserves the spelling 'any' as a distinct AnyKeyword token.
     */
    ANY_KEYWORD = 132,

    /**
     * @brief Preserves the spelling 'async' as a distinct AsyncKeyword token.
     */
    ASYNC_KEYWORD = 133,

    /**
     * @brief Preserves the spelling 'await' as a distinct AwaitKeyword token.
     */
    AWAIT_KEYWORD = 134,

    /**
     * @brief Preserves the spelling 'boolean' as a distinct BooleanKeyword token.
     */
    BOOLEAN_KEYWORD = 135,

    /**
     * @brief Preserves the spelling 'constructor' as a distinct ConstructorKeyword token.
     */
    CONSTRUCTOR_KEYWORD = 136,

    /**
     * @brief Preserves the spelling 'declare' as a distinct DeclareKeyword token.
     */
    DECLARE_KEYWORD = 137,

    /**
     * @brief Preserves the spelling 'get' as a distinct GetKeyword token.
     */
    GET_KEYWORD = 138,

    /**
     * @brief Retains the ImmediateKeyword source range for accurate source reconstruction.
     */
    IMMEDIATE_KEYWORD = 139,

    /**
     * @brief Preserves the spelling 'infer' as a distinct InferKeyword token.
     */
    INFER_KEYWORD = 140,

    /**
     * @brief Preserves the spelling 'intrinsic' as a distinct IntrinsicKeyword token.
     */
    INTRINSIC_KEYWORD = 141,

    /**
     * @brief Preserves the spelling 'is' as a distinct IsKeyword token.
     */
    IS_KEYWORD = 142,

    /**
     * @brief Preserves the spelling 'keyof' as a distinct KeyOfKeyword token.
     */
    KEY_OF_KEYWORD = 143,

    /**
     * @brief Preserves the spelling 'module' as a distinct ModuleKeyword token.
     */
    MODULE_KEYWORD = 144,

    /**
     * @brief Preserves the spelling 'namespace' as a distinct NamespaceKeyword token.
     */
    NAMESPACE_KEYWORD = 145,

    /**
     * @brief Preserves the spelling 'never' as a distinct NeverKeyword token.
     */
    NEVER_KEYWORD = 146,

    /**
     * @brief Preserves the spelling 'out' as a distinct OutKeyword token.
     */
    OUT_KEYWORD = 147,

    /**
     * @brief Preserves the spelling 'readonly' as a distinct ReadonlyKeyword token.
     */
    READONLY_KEYWORD = 148,

    /**
     * @brief Preserves the spelling 'require' as a distinct RequireKeyword token.
     */
    REQUIRE_KEYWORD = 149,

    /**
     * @brief Preserves the spelling 'number' as a distinct NumberKeyword token.
     */
    NUMBER_KEYWORD = 150,

    /**
     * @brief Preserves the spelling 'object' as a distinct ObjectKeyword token.
     */
    OBJECT_KEYWORD = 151,

    /**
     * @brief Preserves the spelling 'satisfies' as a distinct SatisfiesKeyword token.
     */
    SATISFIES_KEYWORD = 152,

    /**
     * @brief Preserves the spelling 'set' as a distinct SetKeyword token.
     */
    SET_KEYWORD = 153,

    /**
     * @brief Preserves the spelling 'string' as a distinct StringKeyword token.
     */
    STRING_KEYWORD = 154,

    /**
     * @brief Preserves the spelling 'symbol' as a distinct SymbolKeyword token.
     */
    SYMBOL_KEYWORD = 155,

    /**
     * @brief Preserves the spelling 'type' as a distinct TypeKeyword token.
     */
    TYPE_KEYWORD = 156,

    /**
     * @brief Preserves the spelling 'undefined' as a distinct UndefinedKeyword token.
     */
    UNDEFINED_KEYWORD = 157,

    /**
     * @brief Preserves the spelling 'unique' as a distinct UniqueKeyword token.
     */
    UNIQUE_KEYWORD = 158,

    /**
     * @brief Preserves the spelling 'unknown' as a distinct UnknownKeyword token.
     */
    UNKNOWN_KEYWORD = 159,

    /**
     * @brief Preserves the spelling 'using' as a distinct UsingKeyword token.
     */
    USING_KEYWORD = 160,

    /**
     * @brief Preserves the spelling 'from' as a distinct FromKeyword token.
     */
    FROM_KEYWORD = 161,

    /**
     * @brief Preserves the spelling 'global' as a distinct GlobalKeyword token.
     */
    GLOBAL_KEYWORD = 162,

    /**
     * @brief Preserves the spelling 'bigint' as a distinct BigIntKeyword token.
     */
    BIG_INT_KEYWORD = 163,

    /**
     * @brief Preserves the spelling 'override' as a distinct OverrideKeyword token.
     */
    OVERRIDE_KEYWORD = 164,

    /**
     * @brief Preserves the spelling 'of' as a distinct OfKeyword token.
     */
    OF_KEYWORD = 165,

    /**
     * @brief Preserves the spelling 'defer' as a distinct DeferKeyword token.
     */
    DEFER_KEYWORD = 166,

    /**
     * @brief Resolves a member within a namespace or type-qualified name.
     */
    QUALIFIED_NAME = 167,

    /**
     * @brief Evaluates an expression to determine a property key.
     */
    COMPUTED_PROPERTY_NAME = 168,

    /**
     * @brief Binds a generic type variable with an optional bound and default.
     */
    TYPE_PARAMETER = 169,

    /**
     * @brief Binds an argument to a local name or pattern and describes defaults and rest
     * arguments.
     */
    PARAMETER = 170,

    /**
     * @brief Applies a decorator expression to its enclosing declaration.
     */
    DECORATOR = 171,

    /**
     * @brief Specifies a member type and optionality without allocating storage.
     */
    PROPERTY_SIGNATURE = 172,

    /**
     * @brief Declares a field and its optional class or instance initializer.
     */
    PROPERTY_DECLARATION = 173,

    /**
     * @brief Declares the callable shape of an object member.
     */
    METHOD_SIGNATURE = 174,

    /**
     * @brief Defines a named method with its own parameter scope and body.
     */
    METHOD_DECLARATION = 175,

    /**
     * @brief Runs a block once during class evaluation.
     */
    CLASS_STATIC_BLOCK_DECLARATION = 176,

    /**
     * @brief Initializes instances and may introduce parameter properties.
     */
    CONSTRUCTOR = 177,

    /**
     * @brief Invokes the getter body when the property is read.
     */
    GET_ACCESSOR = 178,

    /**
     * @brief Receives an assigned property value through the setter parameter.
     */
    SET_ACCESSOR = 179,

    /**
     * @brief Describes how a value can be called and what the call returns.
     */
    CALL_SIGNATURE = 180,

    /**
     * @brief Describes a constructible value and the resulting instance type.
     */
    CONSTRUCT_SIGNATURE = 181,

    /**
     * @brief Specifies the value type for a family of property keys.
     */
    INDEX_SIGNATURE = 182,

    /**
     * @brief Narrows the referenced parameter on a successful type guard.
     */
    TYPE_PREDICATE = 183,

    /**
     * @brief Resolves a named type and instantiates its optional type arguments.
     */
    TYPE_REFERENCE = 184,

    /**
     * @brief Describes a callable value through its parameters and result type.
     */
    FUNCTION_TYPE = 185,

    /**
     * @brief Describes the signature and produced instance type of a constructor.
     */
    CONSTRUCTOR_TYPE = 186,

    /**
     * @brief Obtains the static type of a value without evaluating it.
     */
    TYPE_QUERY = 187,

    /**
     * @brief Collects member signatures into an anonymous structural type.
     */
    TYPE_LITERAL = 188,

    /**
     * @brief Constructs an array type from its element type.
     */
    ARRAY_TYPE = 189,

    /**
     * @brief Preserves positional types, optional slots and rest elements.
     */
    TUPLE_TYPE = 190,

    /**
     * @brief Allows a tuple element to be omitted.
     */
    OPTIONAL_TYPE = 191,

    /**
     * @brief Expands a variadic sequence of tuple elements.
     */
    REST_TYPE = 192,

    /**
     * @brief Accepts values assignable to at least one constituent type.
     */
    UNION_TYPE = 193,

    /**
     * @brief Requires values to satisfy every constituent type.
     */
    INTERSECTION_TYPE = 194,

    /**
     * @brief Selects one of two result types by testing assignability.
     */
    CONDITIONAL_TYPE = 195,

    /**
     * @brief Introduces a type variable inferred while matching a conditional type.
     */
    INFER_TYPE = 196,

    /**
     * @brief Preserves grouping and changes type-operator precedence.
     */
    PARENTHESIZED_TYPE = 197,

    /**
     * @brief Refers to the polymorphic receiver type in a member declaration.
     */
    THIS_TYPE = 198,

    /**
     * @brief Computes property keys, immutability or a unique symbol type.
     */
    TYPE_OPERATOR = 199,

    /**
     * @brief Selects a property type using another type as its key.
     */
    INDEXED_ACCESS_TYPE = 200,

    /**
     * @brief Projects keys into a new object shape with per-key value types.
     */
    MAPPED_TYPE = 201,

    /**
     * @brief Restricts values to the represented literal.
     */
    LITERAL_TYPE = 202,

    /**
     * @brief Gives a positional tuple element a descriptive label.
     */
    NAMED_TUPLE_MEMBER = 203,

    /**
     * @brief Constructs string literal types by combining fixed text and type substitutions.
     */
    TEMPLATE_LITERAL_TYPE = 204,

    /**
     * @brief Substitutes one type and appends the following string fragment.
     */
    TEMPLATE_LITERAL_TYPE_SPAN = 205,

    /**
     * @brief Refers to a type exported by another module without a runtime import.
     */
    IMPORT_TYPE = 206,

    /**
     * @brief Extracts named properties into local bindings.
     */
    OBJECT_BINDING_PATTERN = 207,

    /**
     * @brief Binds iterable elements by position, including holes and rest elements.
     */
    ARRAY_BINDING_PATTERN = 208,

    /**
     * @brief Selects a value from a destructured source and applies an optional default.
     */
    BINDING_ELEMENT = 209,

    /**
     * @brief Builds an array by evaluating elements and expanding iterables from left to right.
     */
    ARRAY_LITERAL_EXPRESSION = 210,

    /**
     * @brief Creates an object with properties evaluated in source order.
     */
    OBJECT_LITERAL_EXPRESSION = 211,

    /**
     * @brief Reads a named property, short-circuiting the optional chain for nullish receivers.
     */
    PROPERTY_ACCESS_EXPRESSION = 212,

    /**
     * @brief Evaluates a receiver and key to select a property dynamically.
     */
    ELEMENT_ACCESS_EXPRESSION = 213,

    /**
     * @brief Invokes a callee with type arguments and evaluated runtime arguments.
     */
    CALL_EXPRESSION = 214,

    /**
     * @brief Allocates an instance by calling the target constructor.
     */
    NEW_EXPRESSION = 215,

    /**
     * @brief Calls the tag with cooked and raw template fragments and substitutions.
     */
    TAGGED_TEMPLATE_EXPRESSION = 216,

    /**
     * @brief Changes the static view of a value without converting it at runtime.
     */
    TYPE_ASSERTION_EXPRESSION = 217,

    /**
     * @brief Preserves explicit grouping and evaluation order.
     */
    PARENTHESIZED_EXPRESSION = 218,

    /**
     * @brief Produces a callable value with a dynamic receiver and local parameter scope.
     */
    FUNCTION_EXPRESSION = 219,

    /**
     * @brief Captures the lexical receiver and returns either an expression or a block result.
     */
    ARROW_FUNCTION = 220,

    /**
     * @brief Attempts to remove a property and reports whether deletion succeeded.
     */
    DELETE_EXPRESSION = 221,

    /**
     * @brief Computes the runtime type tag of the operand.
     */
    TYPE_OF_EXPRESSION = 222,

    /**
     * @brief Evaluates the operand for effects and produces undefined.
     */
    VOID_EXPRESSION = 223,

    /**
     * @brief Suspends the async computation until its operand settles.
     */
    AWAIT_EXPRESSION = 224,

    /**
     * @brief Applies a prefix operator and yields its computed value.
     */
    PREFIX_UNARY_EXPRESSION = 225,

    /**
     * @brief Updates a reference after capturing its previous value.
     */
    POSTFIX_UNARY_EXPRESSION = 226,

    /**
     * @brief Combines left and right operands according to the operator, including short-circuit
     * evaluation.
     */
    BINARY_EXPRESSION = 227,

    /**
     * @brief Evaluates exactly one branch after testing the condition.
     */
    CONDITIONAL_EXPRESSION = 228,

    /**
     * @brief Produces a string from literal fragments and evaluated substitutions.
     */
    TEMPLATE_EXPRESSION = 229,

    /**
     * @brief Suspends a generator and exposes the yielded value to its consumer.
     */
    YIELD_EXPRESSION = 230,

    /**
     * @brief Expands an iterable into array elements or call arguments.
     */
    SPREAD_ELEMENT = 231,

    /**
     * @brief Evaluates a class definition as a constructor value.
     */
    CLASS_EXPRESSION = 232,

    /**
     * @brief Reserves a hole in an array literal or destructuring pattern.
     */
    OMITTED_EXPRESSION = 233,

    /**
     * @brief Instantiates a base or generic expression with explicit type arguments.
     */
    EXPRESSION_WITH_TYPE_ARGUMENTS = 234,

    /**
     * @brief Asserts a static type while preserving the runtime operand.
     */
    AS_EXPRESSION = 235,

    /**
     * @brief Excludes null and undefined from the static type without a runtime check.
     */
    NON_NULL_EXPRESSION = 236,

    /**
     * @brief Reads the active constructor target or module metadata.
     */
    META_PROPERTY = 237,

    /**
     * @brief Represents a checker-created expression with no directly parsed source construct.
     */
    SYNTHETIC_EXPRESSION = 238,

    /**
     * @brief Checks assignability while retaining the expression's inferred type.
     */
    SATISFIES_EXPRESSION = 239,

    /**
     * @brief Evaluates one substitution and appends its following literal fragment.
     */
    TEMPLATE_SPAN = 240,

    /**
     * @brief Retains an empty class member without adding a property.
     */
    SEMICOLON_CLASS_ELEMENT = 241,

    /**
     * @brief Groups statements under a lexical scope and preserves their execution order.
     */
    BLOCK = 242,

    /**
     * @brief Occupies a statement position without evaluating an expression.
     */
    EMPTY_STATEMENT = 243,

    /**
     * @brief Introduces bindings, evaluating initializers from left to right.
     */
    VARIABLE_STATEMENT = 244,

    /**
     * @brief Evaluates an expression for its side effects.
     */
    EXPRESSION_STATEMENT = 245,

    /**
     * @brief Evaluates the condition once and selects at most one statement.
     */
    IF_STATEMENT = 246,

    /**
     * @brief Runs the body at least once and repeats while the condition is truthy.
     */
    DO_STATEMENT = 247,

    /**
     * @brief Tests the condition before each iteration of the body.
     */
    WHILE_STATEMENT = 248,

    /**
     * @brief Sequences initialization, condition, body and update with a loop scope.
     */
    FOR_STATEMENT = 249,

    /**
     * @brief Binds each enumerable property key before executing the body.
     */
    FOR_IN_STATEMENT = 250,

    /**
     * @brief Iterates values from the iterable, optionally awaiting each step.
     */
    FOR_OF_STATEMENT = 251,

    /**
     * @brief Transfers control to the next iteration of the nearest or named loop.
     */
    CONTINUE_STATEMENT = 252,

    /**
     * @brief Exits the nearest breakable construct or named statement.
     */
    BREAK_STATEMENT = 253,

    /**
     * @brief Ends the current function with the optional result or undefined.
     */
    RETURN_STATEMENT = 254,

    /**
     * @brief Introduces an object environment during body evaluation in non-strict code.
     */
    WITH_STATEMENT = 255,

    /**
     * @brief Evaluates the selector once and transfers control to a matching clause.
     */
    SWITCH_STATEMENT = 256,

    /**
     * @brief Names a statement as a target for control transfers.
     */
    LABELED_STATEMENT = 257,

    /**
     * @brief Raises the evaluated exception and leaves normal control flow.
     */
    THROW_STATEMENT = 258,

    /**
     * @brief Runs protected statements with optional exception handling and cleanup.
     */
    TRY_STATEMENT = 259,

    /**
     * @brief Requests a debugger breakpoint when debugging is enabled.
     */
    DEBUGGER_STATEMENT = 260,

    /**
     * @brief Binds a name or pattern to an optional initializer under an optional type
     * annotation.
     */
    VARIABLE_DECLARATION = 261,

    /**
     * @brief Shares binding and disposal rules across comma-separated declarations.
     */
    VARIABLE_DECLARATION_LIST = 262,

    /**
     * @brief Binds a named callable with parameters, result type and optional implementation.
     */
    FUNCTION_DECLARATION = 263,

    /**
     * @brief Introduces a constructor value and the instance type described by its members.
     */
    CLASS_DECLARATION = 264,

    /**
     * @brief Describes a mergeable structural contract without a runtime constructor.
     */
    INTERFACE_DECLARATION = 265,

    /**
     * @brief Gives a type expression a reusable name with optional type parameters.
     */
    TYPE_ALIAS_DECLARATION = 266,

    /**
     * @brief Groups named constants and their optional explicit values.
     */
    ENUM_DECLARATION = 267,

    /**
     * @brief Introduces a namespace or ambient module that scopes its declarations.
     */
    MODULE_DECLARATION = 268,

    /**
     * @brief Contains module declarations and statements in source order.
     */
    MODULE_BLOCK = 269,

    /**
     * @brief Preserves the ordered switch clauses so fallthrough remains observable.
     */
    CASE_BLOCK = 270,

    /**
     * @brief Makes a module visible as a global namespace in declaration files.
     */
    NAMESPACE_EXPORT_DECLARATION = 271,

    /**
     * @brief Binds a local alias to a module reference.
     */
    IMPORT_EQUALS_DECLARATION = 272,

    /**
     * @brief Loads a module and optionally binds its exported names.
     */
    IMPORT_DECLARATION = 273,

    /**
     * @brief Describes the default, namespace or named bindings of an import.
     */
    IMPORT_CLAUSE = 274,

    /**
     * @brief Binds the module namespace object to one local name.
     */
    NAMESPACE_IMPORT = 275,

    /**
     * @brief Groups the explicitly imported bindings of a module.
     */
    NAMED_IMPORTS = 276,

    /**
     * @brief Selects an exported name and its optional local alias.
     */
    IMPORT_SPECIFIER = 277,

    /**
     * @brief Exports the value of one expression as the module assignment or default.
     */
    EXPORT_ASSIGNMENT = 278,

    /**
     * @brief Publishes bindings from the current module or re-exports another module.
     */
    EXPORT_DECLARATION = 279,

    /**
     * @brief Groups the named exports in a declaration.
     */
    NAMED_EXPORTS = 280,

    /**
     * @brief Re-exports a namespace under one public name.
     */
    NAMESPACE_EXPORT = 281,

    /**
     * @brief Publishes a binding with an optional external alias.
     */
    EXPORT_SPECIFIER = 282,

    /**
     * @brief Keeps a declaration position in the tree after a syntax error.
     */
    MISSING_DECLARATION = 283,

    /**
     * @brief Identifies a required module by its string specifier.
     */
    EXTERNAL_MODULE_REFERENCE = 284,

    /**
     * @brief Pairs a start tag with its children and closing tag.
     */
    JSX_ELEMENT = 285,

    /**
     * @brief Creates an element without a separate closing tag or children.
     */
    JSX_SELF_CLOSING_ELEMENT = 286,

    /**
     * @brief Supplies the tag and attributes for an element with children.
     */
    JSX_OPENING_ELEMENT = 287,

    /**
     * @brief Ends the current element and identifies the matching tag.
     */
    JSX_CLOSING_ELEMENT = 288,

    /**
     * @brief Groups sibling elements without adding a named wrapper.
     */
    JSX_FRAGMENT = 289,

    /**
     * @brief Starts an unnamed JSX fragment.
     */
    JSX_OPENING_FRAGMENT = 290,

    /**
     * @brief Ends an unnamed JSX fragment.
     */
    JSX_CLOSING_FRAGMENT = 291,

    /**
     * @brief Assigns a literal or embedded expression to an element property.
     */
    JSX_ATTRIBUTE = 292,

    /**
     * @brief Preserves attribute order so later values can override earlier ones.
     */
    JSX_ATTRIBUTES = 293,

    /**
     * @brief Expands an object's properties into the current attribute list.
     */
    JSX_SPREAD_ATTRIBUTE = 294,

    /**
     * @brief Embeds a TypeScript expression in JSX content or an attribute.
     */
    JSX_EXPRESSION = 295,

    /**
     * @brief Separates the namespace prefix from the local JSX name.
     */
    JSX_NAMESPACED_NAME = 296,

    /**
     * @brief Supplies a comparison expression and the statements reached on a match.
     */
    CASE_CLAUSE = 297,

    /**
     * @brief Selects the fallback statements when no case matches.
     */
    DEFAULT_CLAUSE = 298,

    /**
     * @brief Records base types or implemented contracts in declaration order.
     */
    HERITAGE_CLAUSE = 299,

    /**
     * @brief Optionally binds a thrown value before running the handler.
     */
    CATCH_CLAUSE = 300,

    /**
     * @brief Carries metadata that controls module loading.
     */
    IMPORT_ATTRIBUTES = 301,

    /**
     * @brief Associates one loader attribute name with its required value.
     */
    IMPORT_ATTRIBUTE = 302,

    /**
     * @brief Initializes the named object property from the value expression.
     */
    PROPERTY_ASSIGNMENT = 303,

    /**
     * @brief Initializes a property from the same-named binding.
     */
    SHORTHAND_PROPERTY_ASSIGNMENT = 304,

    /**
     * @brief Copies enumerable own properties into the object being built.
     */
    SPREAD_ASSIGNMENT = 305,

    /**
     * @brief Declares one enum constant with an inferred or explicit value.
     */
    ENUM_MEMBER = 306,

    /**
     * @brief Owns the file's ordered statements and the EOF token, including trailing trivia.
     */
    SOURCE_FILE = 307,

    /**
     * @brief Wraps a braced documentation type for the checker.
     */
    JSDOC_TYPE_EXPRESSION = 308,

    /**
     * @brief Names a declaration referenced by a documentation tag.
     */
    JSDOC_NAME_REFERENCE = 309,

    /**
     * @brief Accepts values of any type in a documentation annotation.
     */
    JSDOC_ALL_TYPE = 310,

    /**
     * @brief Adds null to the annotated type.
     */
    JSDOC_NULLABLE_TYPE = 311,

    /**
     * @brief Removes null from a documentation type.
     */
    JSDOC_NON_NULLABLE_TYPE = 312,

    /**
     * @brief Allows an omitted argument in a documented signature.
     */
    JSDOC_OPTIONAL_TYPE = 313,

    /**
     * @brief Collects repeated arguments of the documented element type.
     */
    JSDOC_VARIADIC_TYPE = 314,

    /**
     * @brief Groups a documentation comment with the tags that describe its declaration.
     */
    JSDOC = 315,

    /**
     * @brief Keeps prose between structured documentation tags.
     */
    JSDOC_TEXT = 316,

    /**
     * @brief Combines documented properties into a structural object type.
     */
    JSDOC_TYPE_LITERAL = 317,

    /**
     * @brief Records the documented parameters and result of a callable.
     */
    JSDOC_SIGNATURE = 318,

    /**
     * @brief Links to a symbol or URL from documentation prose.
     */
    JSDOC_LINK = 319,

    /**
     * @brief Displays a documentation link using code formatting.
     */
    JSDOC_LINK_CODE = 320,

    /**
     * @brief Displays a documentation link as plain text.
     */
    JSDOC_LINK_PLAIN = 321,

    /**
     * @brief Preserves an unrecognized tag and its payload for downstream tools.
     */
    JSDOC_UNKNOWN_TAG = 322,

    /**
     * @brief Names a documented base class for inheritance checking.
     */
    JSDOC_AUGMENTS_TAG = 323,

    /**
     * @brief Lists a contract implemented by a documented class.
     */
    JSDOC_IMPLEMENTS_TAG = 324,

    /**
     * @brief Marks a declaration as deprecated for editor diagnostics.
     */
    JSDOC_DEPRECATED_TAG = 325,

    /**
     * @brief Documents a member as publicly accessible.
     */
    JSDOC_PUBLIC_TAG = 326,

    /**
     * @brief Restricts documented access to the containing class.
     */
    JSDOC_PRIVATE_TAG = 327,

    /**
     * @brief Allows documented access in the containing class and its subclasses.
     */
    JSDOC_PROTECTED_TAG = 328,

    /**
     * @brief Marks a documented property as immutable after initialization.
     */
    JSDOC_READONLY_TAG = 329,

    /**
     * @brief Identifies an inherited member replaced by this declaration.
     */
    JSDOC_OVERRIDE_TAG = 330,

    /**
     * @brief Names a documented function type with a callback signature.
     */
    JSDOC_CALLBACK_TAG = 331,

    /**
     * @brief Introduces an alternative documented call signature.
     */
    JSDOC_OVERLOAD_TAG = 332,

    /**
     * @brief Associates a parameter name with its documented type and description.
     */
    JSDOC_PARAMETER_TAG = 333,

    /**
     * @brief Specifies the result type of a documented function.
     */
    JSDOC_RETURN_TAG = 334,

    /**
     * @brief Specifies the receiver type within a documented function.
     */
    JSDOC_THIS_TAG = 335,

    /**
     * @brief Annotates the static type of a JavaScript declaration.
     */
    JSDOC_TYPE_TAG = 336,

    /**
     * @brief Introduces documented generic parameters and optional bounds.
     */
    JSDOC_TEMPLATE_TAG = 337,

    /**
     * @brief Creates a reusable type name from a documentation comment.
     */
    JSDOC_TYPEDEF_TAG = 338,

    /**
     * @brief Points readers to a related symbol or reference.
     */
    JSDOC_SEE_TAG = 339,

    /**
     * @brief Defines one property of a documented object type.
     */
    JSDOC_PROPERTY_TAG = 340,

    /**
     * @brief Describes an exception that a function may throw.
     */
    JSDOC_THROWS_TAG = 341,

    /**
     * @brief Checks a documented value against a type while preserving inference.
     */
    JSDOC_SATISFIES_TAG = 342,

    /**
     * @brief Makes a type from another module available in documentation.
     */
    JSDOC_IMPORT_TAG = 343,

    /**
     * @brief Groups syntactic siblings for tooling without adding a runtime scope.
     */
    SYNTAX_LIST = 344,

    /**
     * @brief Represents a JavaScript type alias inferred from documentation.
     */
    JSTYPE_ALIAS_DECLARATION = 345,

    /**
     * @brief Represents an import introduced by JavaScript documentation.
     */
    JSIMPORT_DECLARATION = 346,

    /**
     * @brief Preserves source associations for a statement omitted during emission.
     */
    NOT_EMITTED_STATEMENT = 347,

    /**
     * @brief Connects a transformed expression to its original source expression.
     */
    PARTIALLY_EMITTED_EXPRESSION = 348,

    /**
     * @brief Represents a compiler-created reference used during transformation.
     */
    SYNTHETIC_REFERENCE_EXPRESSION = 349,

    /**
     * @brief Keeps source metadata for a type member omitted during emission.
     */
    NOT_EMITTED_TYPE_ELEMENT = 350,

    /**
     * @brief Exclusive upper bound for the syntax kind table.
     */
    COUNT = 351,
};

}

#endif
