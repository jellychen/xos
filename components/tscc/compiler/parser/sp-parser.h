/**
 * @file sp-parser.h
 * @brief Recursive descent declarations and precedence-based expression parsing.
 */

#ifndef TSCC_PARSER_SP_PARSER_H
#define TSCC_PARSER_SP_PARSER_H

#include "sp-diagnostic.h"
#include "../ast/ir-arena.h"
#include "../ast/ir-flags.h"
#include "../lexical/lex-token.h"

#include <span>

namespace XOS::TSCC {

/**
 * @brief Single-use parser borrowing the source, token buffer and program arena.
 */
class Parser {
public:

    /**
     * @brief Bind a complete token stream including EOF.
     * @param tokens Source-backed tokens.
     * @param arena Node storage.
     * @param errors Destination for recoverable syntax errors.
     * @param declaration True for declaration files with an implicit ambient context.
     * @param jsx Whether a leading angle bracket can open a JSX element.
     * @param javascript Apply JavaScript source flags to all syntax nodes.
     * @param source Borrowed expanded source for documentation ranges.
     */
    Parser(
        std::span<const Token>        tokens,
        Arena&                        arena,
        std::pmr::vector<Diagnostic>& errors,
        bool                          declaration = false,
        bool                          jsx         = false,
        bool                          javascript  = false,
        std::string_view              source      = {})
        : tokens_(tokens),
          arena_(arena),
          errors_(errors),
          flags_((declaration ? Flags::kAmbient : 0) | (javascript ? Flags::kJavaScriptFile : 0)),
          jsx_(jsx),
          source_(source) {
    }

    /**
     * @brief Parse the entire source file.
     * @return Arena-owned root including EOF and any recovery nodes.
     */
    Node* Parse();

    /**
     * @brief Attach scope and control-flow flags after the syntax tree is complete.
     * @param root Raw source file returned by this parser.
     */
    void Bind(Node& root);

private:

    friend class Recognizer;

    /**
     * @brief Validate leading triple-slash reference comments after parsing the file.
     */
    void References();

    /**
     * @brief Test whether a signature or named property can start here.
     * @return True for a type member prefix.
     */
    bool TypeMemberStart() const;

    /**
     * @brief Close a decorator list whose declaration is absent.
     * @param node Owner of the parsed modifiers.
     * @param code Diagnostic for the enclosing production.
     * @return Placeholder retaining the source range and decorators.
     */
    Node* MissingDeclaration(Node* node, int code);

    /**
     * @brief Parse a type or a narrowing predicate in a return position.
     * @return Arena-owned return type.
     */
    Node* ResultType();

    /**
     * @brief Consume a keyword in a position where an escaped identifier is illegal.
     */
    void ConsumeKeyword();

    /**
     * @brief True inside classes whose members can terminate a malformed block.
     */
    bool class_members_ = false;

    /**
     * @brief Look ahead for an unambiguous class member.
     * @return True if a member can start at the current token.
     */
    bool ClassMemberStart() const;

    /**
     * @brief Nearest enclosing JSX tag for detecting a missing inner closing tag.
     */
    const Node* jsx_parent_ = nullptr;

    /**
     * @brief Predict a source or block statement before entering its recognizer.
     * @return False for tokens that must be skipped or reclaimed by an enclosing list.
     */
    bool StatementStart() const;

    /**
     * @brief Nested lists are represented by one bit per active grammar context.
     */
    enum class List : unsigned {
        /**
         * @brief Function call arguments.
         */
        ARGUMENTS,
        /**
         * @brief Array literal elements including holes.
         */
        ARRAY,
        /**
         * @brief Parameter declarations.
         */
        PARAMETERS,
        /**
         * @brief Object binding pattern properties.
         */
        OBJECT_BINDINGS,
        /**
         * @brief Array binding pattern elements.
         */
        ARRAY_BINDINGS,
        /**
         * @brief Variable declarators following a declaration keyword.
         */
        VARIABLES,
        /**
         * @brief Enumeration members.
         */
        ENUM_MEMBERS,
        /**
         * @brief Object literal properties.
         */
        PROPERTIES,
        /**
         * @brief Named import specifiers.
         */
        IMPORTS,
        /**
         * @brief Named export specifiers.
         */
        EXPORTS,
        /**
         * @brief Exclusive upper bound when checking enclosing lists.
         */
        COUNT
    };

    /**
     * @brief Contexts that can reclaim the current token during recovery.
     */
    unsigned lists_ = 0;

    /**
     * @brief Parse a comma-separated production and preserve enclosing delimiters.
     * @param node Owner receiving the elements in source order.
     * @param list Grammar context for the list.
     */
    void DelimitedList(Node* node, List list);

    /**
     * @brief Test a potential element before invoking its recognizer.
     * @param list Grammar context at the cursor.
     * @return True if this token can begin an element.
     */
    bool ListStart(List list) const;

    /**
     * @brief Test closing tokens and recovery boundaries.
     * @param list Context whose end is being tested.
     * @return True when this token belongs outside the list.
     */
    bool ListEnd(List list) const;

    /**
     * @brief Report a malformed element and synchronize the cursor.
     * @param list Context that could not consume this token.
     * @return True when an enclosing production must resume.
     */
    bool RecoverList(List list);

    /**
     * @brief Recognize expression starts shared by lists and statement recovery.
     * @return True if the current token can start an expression.
     */
    bool ExpressionStart() const;

    /**
     * @brief Destination for JSDoc declarations nested inside class members.
     */
    Node* statements_ = nullptr;

    /**
     * @brief Recover adjacent JSX roots in an expression.
     * @param first First root used for the diagnostic range.
     * @return JSX subtree or a synthetic comma expression.
     */
    Node* JsxRoots(const Token& first);

    /**
     * @brief Exclusive end of the current top-level await recovery span.
     */
    size_t reparse_end_ = 0;

    /**
     * @brief Whether the current statement contains ambiguous await syntax.
     */
    bool possible_await_ = false;

    /**
     * @brief Cache the result of checking module indicators for ambiguous await tokens.
     */
    bool module_checked_  = false;
    bool external_module_ = false;

    /**
     * @brief Detect top-level imports, exports and import.meta.
     * @return True for an external module.
     */
    bool ExternalModule();

    /**
     * @brief Reparse ambiguous module statements in await context.
     * @return Completed top-level statement.
     */
    Node* TopLevelStatement();

    /**
     * @brief A syntax error belongs to the next completed syntax node.
     */
    bool pending_error_ = false;

    /**
     * @brief A conditional true branch reserves its terminating colon.
     */
    bool conditional_operand_ = false;

    /**
     * @brief Remember lookahead diagnostics for a rescanned literal.
     */
    size_t checked_   = static_cast<size_t>(-1);
    bool   malformed_ = false;

    /**
     * @brief Diagnose literal errors once when the current token becomes visible.
     * @return Whether the current token has a lexical error.
     */
    bool CheckToken();

    /**
     * @brief Transfer outstanding parse errors to the completed syntax node.
     * @param node Completed node.
     * @return The same node with error flags updated.
     */
    Node* Complete(Node* node);

    /**
     * @brief Allow an omitted argument.
     * @param left Completed operand, or null for a prefix marker.
     * @return Arena-owned type.
     */
    Node* JSDocOptionalType(Node* left);

    /**
     * @brief Recognize a variable number of arguments.
     * @return Arena-owned type.
     */
    Node* JSDocVariadicType();

    /**
     * @brief Recognize the wildcard type.
     * @return Arena-owned type.
     */
    Node* JSDocAllType();

    /**
     * @brief Exclude null from the documented type.
     * @param left Completed operand, or null for a prefix marker.
     * @return Arena-owned type.
     */
    Node* JSDocNonNullableType(Node* left = nullptr);

    /**
     * @brief Allow null in the documented type.
     * @param left Completed operand, or null for a prefix marker.
     * @return Arena-owned type.
     */
    Node* JSDocNullableType(Node* left = nullptr);

    /**
     * @brief Distinguish instantiation expressions from relational operators.
     * @return Token following the type arguments, or Unknown for a relational operator.
     */
    Kind InstantiationStart() const;

    /**
     * @brief Diagnose invalid separators, radix prefixes and decimal exponents.
     * @param token Complete number token.
     */
    void CheckNumber(const Token& token);

    /**
     * @brief Validate hex and Unicode escapes in untagged literal text.
     * @param token String or template fragment.
     */
    void CheckEscapes(const Token& token);

    /**
     * @brief Distinguish generic arrow signatures from assertions and JSX.
     * @param offset Distance to the first token after an optional async modifier.
     * @return True for a parameter list followed by an arrow.
     */
    bool ArrowStart(size_t offset) const;

    friend class Documentation;

    /**
     * @brief Propagate receiver and flow facts across scope boundaries.
     * @param root Current subtree.
     * @return Whether the enclosing scope observes this receiver.
     */
    static bool BindFlow(Node& root);

    /**
     * @brief File flags that become observable only after binding.
     */
    unsigned binding_flags_ = 0;

    /**
     * @brief Context of modifiers on parameters in the enclosing class or function.
     */
    unsigned parameter_flags_ = 0;

    /**
     * @brief Mark implicit exports in ambient declarations without explicit export lists.
     * @param node Source file or module declaration receiving the flag.
     * @param statements Block or file containing the direct statements, null for no body.
     */
    static void ExportContext(Node* node, const Node* statements);

    /**
     * @brief Parse a member signature and body in the member's own async context.
     * @param node Callable member after its name or constructor keyword.
     */
    void MemberBody(Node* node);

    /**
     * @brief Read the constructor or heritage path before optional type arguments.
     * @return Arena-owned member chain.
     */
    Node* MemberPath();

    /**
     * @brief Accumulate property and element accesses before an argument list.
     * @param left Initial constructor or heritage operand.
     * @return Arena-owned member chain.
     */
    Node* MemberPathTail(Node* left);

    /**
     * @brief Recognize statements with a unique leading terminal in the grammar.
     * @return Detached statement or null when a contextual production is required.
     */
    Node* PredictiveStatement();

    using K    = Kind;
    using View = std::string_view;

    /**
     * @brief Borrowed stream, allocator and diagnostic sink.
     */
    std::span<const Token>        tokens_;
    Arena&                        arena_;
    std::pmr::vector<Diagnostic>& errors_;

    /**
     * @brief Current token and active grammar context.
     */
    size_t   index_ = 0;
    unsigned flags_ = 0;

    /**
     * @brief File-wide flags discovered while reading nested declarations.
     */
    unsigned source_flags_ = 0;

    /**
     * @brief JSX mode selects the angle-bracket grammar for this file.
     */
    bool jsx_ = false;

    /**
     * @brief UTF-8 text underlying the significant token sequence.
     */
    View source_;

    /**
     * @brief Classify a reassembled binary operator.
     * @param operatorKind Operator after combining adjacent right angles.
     * @return Binding power or zero for a non-operator.
     */
    int Precedence(K operatorKind) const;

    /**
     * @brief Look ahead across a balanced delimiter pair.
     * @param open Opening delimiter.
     * @param close Closing delimiter.
     * @param after Required token following the pair.
     * @return True on a match.
     */
    bool Followed(K open, K close, K after) const;

    /**
     * @brief Inspect a token without advancing past EOF.
     * @param ahead Number of tokens to skip.
     * @return Borrowed token or the EOF sentinel.
     */
    const Token& Peek(size_t ahead = 0) const;

    /**
     * @brief Test the current token kind.
     * @param kind Expected token category.
     * @return True on a match.
     */
    bool At(K kind) const;

    /**
     * @brief Consume a matching nonempty token.
     * @param kind Expected token category.
     * @return True on a match.
     */
    bool Take(K kind);

    /**
     * @brief Record the first syntax error at the current position.
     * @param code TypeScript diagnostic number.
     */
    void Error(int code);

    /**
     * @brief Require a delimiter and recover by inserting it when absent.
     * @param kind Expected token category.
     */
    void Expect(K kind);

    /**
     * @brief Accept explicit or automatic semicolon termination.
     */
    void Semi();

    /**
     * @brief Allocate an unfinished node at the current token.
     * @param kind Syntax category for the new node.
     * @return Borrowed node owned by the program arena.
     */
    Node* Begin(K kind);

    /**
     * @brief Close the source range at the most recently consumed token.
     * @param node Arena-owned node being populated.
     * @return Borrowed node owned by the program arena.
     */
    Node* Finish(Node* node);

    /**
     * @brief Attach a child in traversal order and propagate error flags.
     * @param node Arena-owned node being populated.
     * @param child Borrowed subtree to attach.
     */
    void Add(Node* node, Node* child);

    /**
     * @brief Start a composite expression with an already parsed operand.
     * @param kind Syntax category for the new node.
     * @param left Previously parsed left operand.
     * @return Borrowed node owned by the program arena.
     */
    Node* Wrap(K kind, Node* left);

    /**
     * @brief Consume one token as a syntax leaf.
     * @param kind Syntax category for the new node.
     * @return Borrowed node owned by the program arena.
     */
    Node* Leaf(K kind = K::UNKNOWN);

    /**
     * @brief Insert a zero-width identifier for recovery.
     * @param code TypeScript diagnostic number.
     * @return Borrowed node owned by the program arena.
     */
    Node* Missing(int code);

    /**
     * @brief Read a declaration or member name including contextual keywords.
     * @return Borrowed node owned by the program arena.
     */
    Node* Name();

    /**
     * @brief Advance on unsuccessful recovery to prevent repeated diagnostics.
     * @param before Token index before attempting a production.
     */
    void Progress(size_t before);

    /**
     * @brief Recognize the SourceFile production.
     * @return Arena-owned subtree.
     */
    Node* SourceFile();

    /**
     * @brief Recognize the Statements production.
     * @param node Owner of the children in source order.
     * @param clause Whether a case label ends this statement list.
     */
    void Statements(Node* node, bool clause);

    /**
     * @brief Recognize the Block production.
     * @return Arena-owned subtree.
     */
    Node* Block();

    /**
     * @brief Recognize the ModuleBlock production.
     * @return Arena-owned subtree.
     */
    Node* ModuleBlock();

    /**
     * @brief Dispatch by leading token before resolving contextual declarations and expressions.
     * @return Arena-owned subtree.
     */
    Node* Statement();

    /**
     * @brief Recognize the ExpressionStatement production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ExpressionStatement(Node* node);

    /**
     * @brief Recognize the LabeledStatement production.
     * @return Arena-owned subtree.
     */
    Node* LabeledStatement();

    /**
     * @brief Recognize the Else production.
     * @param node Owner of the children in source order.
     */
    void Else(Node* node);

    /**
     * @brief Recognize the OptionalSemi production.
     */
    void OptionalSemi();

    /**
     * @brief Recognize the Jump production.
     * @return Arena-owned subtree.
     */
    Node* Jump();

    /**
     * @brief Recognize the ReturnStatement production.
     * @return Arena-owned subtree.
     */
    Node* ReturnStatement();

    /**
     * @brief Recognize the BreakStatement production.
     * @return Arena-owned subtree.
     */
    Node* BreakStatement();

    /**
     * @brief Recognize the ContinueStatement production.
     * @return Arena-owned subtree.
     */
    Node* ContinueStatement();

    /**
     * @brief Recognize the OptionalLabel production.
     * @param node Owner of the children in source order.
     */
    void OptionalLabel(Node* node);

    /**
     * @brief The caller supplies the delimiter that makes this expression optional.
     * @param node Owner of the children in source order.
     * @param stop Terminator of the optional expression.
     */
    void OptionalExpression(Node* node, K stop);

    /**
     * @brief Read the shared for header and select a counted, in or of loop.
     * @return Arena-owned subtree.
     */
    Node* ForLoop();

    /**
     * @brief Recognize the OptionalAwait production.
     * @param node Owner of the children in source order.
     */
    void OptionalAwait(Node* node);

    /**
     * @brief Recognize the Initializer production.
     * @param node Owner of the children in source order.
     */
    void Initializer(Node* node);

    /**
     * @brief The loop header already owns its initializer. Read the separator and remaining
     * clauses.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ForStatement(Node* node);

    /**
     * @brief The loop header already owns its initializer. Read the separator and remaining
     * clauses.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ForInStatement(Node* node);

    /**
     * @brief The loop header already owns its initializer. Read the separator and remaining
     * clauses.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ForOfStatement(Node* node);

    /**
     * @brief Recognize the TryStatement production.
     * @return Arena-owned subtree.
     */
    Node* TryStatement();

    /**
     * @brief Recognize the OptionalCatch production.
     * @param node Owner of the children in source order.
     */
    void OptionalCatch(Node* node);

    /**
     * @brief Recognize the OptionalFinally production.
     * @param node Owner of the children in source order.
     */
    void OptionalFinally(Node* node);

    /**
     * @brief Recognize the CatchClause production.
     * @return Arena-owned subtree.
     */
    Node* CatchClause();

    /**
     * @brief Recognize the SwitchStatement production.
     * @return Arena-owned subtree.
     */
    Node* SwitchStatement();

    /**
     * @brief Recognize the CaseBlock production.
     * @return Arena-owned subtree.
     */
    Node* CaseBlock();

    /**
     * @brief Recognize the Clauses production.
     * @param node Owner of the children in source order.
     */
    void Clauses(Node* node);

    /**
     * @brief Recognize the CaseClause production.
     * @return Arena-owned subtree.
     */
    Node* CaseClause();

    /**
     * @brief Recognize the DefaultClause production.
     * @return Arena-owned subtree.
     */
    Node* DefaultClause();

    /**
     * @brief Check for a declaration list including await using.
     * @return True when the production matches.
     */
    bool IsVariableStart() const;

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* VariableStatement(Node* node);

    /**
     * @brief Recognize the VariableDeclarationList production.
     * @return Arena-owned subtree.
     */
    Node* VariableDeclarationList();

    /**
     * @brief Recognize the VariableKeyword production.
     * @param node Owner of the children in source order.
     */
    void VariableKeyword(Node* node);

    /**
     * @brief Recognize the Variables production.
     * @param node Owner of the children in source order.
     */
    void Variables(Node* node);

    /**
     * @brief Recognize the VariableDeclaration production.
     * @return Arena-owned subtree.
     */
    Node* VariableDeclaration();

    /**
     * @brief Recognize the Binding production.
     * @return Arena-owned subtree.
     */
    Node* Binding();

    /**
     * @brief Recognize the ObjectBindingPattern production.
     * @return Arena-owned subtree.
     */
    Node* ObjectBindingPattern();

    /**
     * @brief Recognize the ArrayBindingPattern production.
     * @return Arena-owned subtree.
     */
    Node* ArrayBindingPattern();

    /**
     * @brief Recognize the Bindings production.
     * @param node Owner of the children in source order.
     * @param close Closing delimiter for the current list.
     */
    void Bindings(Node* node, K close);

    /**
     * @brief A comma at the start of an array binding reserves a zero-width element.
     * @param object True for property names in an object pattern.
     * @return Arena-owned subtree.
     */
    Node* BindingElement(bool object);

    /**
     * @brief Recognize the ComputedPropertyName production.
     * @return Arena-owned subtree.
     */
    Node* ComputedPropertyName();

    /**
     * @brief Recognize the Declaration production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* Declaration(Node* node);

    /**
     * @brief Read decorators and contextual modifiers until the declaration or member starts.
     * @param node Owner of the children in source order.
     */
    void Modifiers(Node* node);

    /**
     * @brief Recognize the Modifier production.
     * @return True when the production matches.
     */
    bool Modifier() const;

    /**
     * @brief Recognize the Decorator production.
     * @return Arena-owned subtree.
     */
    Node* Decorator();

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ModuleDeclaration(Node* node);

    /**
     * @brief Recognize the ModuleIntroducer production.
     */
    void ModuleIntroducer();

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* TypeAliasDeclaration(Node* node);

    /**
     * @brief Recognize the Signature production.
     * @param node Owner of the children in source order.
     */
    void Signature(Node* node);

    /**
     * @brief Recognize the Parameters production.
     * @param node Owner of the children in source order.
     */
    void Parameters(Node* node);

    /**
     * @brief Recognize the Parameter production.
     * @return Arena-owned subtree.
     */
    Node* Parameter();

    /**
     * @brief Recognize the Rest production.
     * @param node Owner of the children in source order.
     */
    void Rest(Node* node);

    /**
     * @brief Recognize the OptionalMark production.
     * @param node Owner of the children in source order.
     */
    void OptionalMark(Node* node);

    /**
     * @brief Recognize the Annotation production.
     * @param node Owner of the children in source order.
     */
    void Annotation(Node* node);

    /**
     * @brief Recognize the Default production.
     * @param node Owner of the children in source order.
     */
    void Default(Node* node);

    /**
     * @brief Recognize the DefaultType production.
     * @param node Owner of the children in source order.
     */
    void DefaultType(Node* node);

    /**
     * @brief Recognize the Constraint production.
     * @param node Owner of the children in source order.
     */
    void Constraint(Node* node);

    /**
     * @brief Recognize the TypeParameters production.
     * @param node Owner of the children in source order.
     */
    void TypeParameters(Node* node);

    /**
     * @brief Recognize the ParameterTypes production.
     * @param node Owner of the children in source order.
     */
    void ParameterTypes(Node* node);

    /**
     * @brief Recognize the TypeArguments production.
     * @param node Owner of the children in source order.
     */
    void TypeArguments(Node* node);

    /**
     * @brief Recognize the Types production.
     * @param node Owner of the children in source order.
     */
    void Types(Node* node);

    /**
     * @brief Recognize the TypeParameter production.
     * @return Arena-owned subtree.
     */
    Node* TypeParameter();

    /**
     * @brief A braced body starts here. The enclosing signature handles bodyless declarations.
     * @param owner Enclosing node.
     */
    void FunctionBody(Node* owner);

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* FunctionDeclaration(Node* node);

    /**
     * @brief Recognize the FunctionExpression production.
     * @return Arena-owned subtree.
     */
    Node* FunctionExpression();

    /**
     * @brief Apply callable context to the parameters and implementation.
     * @param node Owner of the children in source order.
     */
    void Function(Node* node);

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ClassDeclaration(Node* node);

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* InterfaceDeclaration(Node* node);

    /**
     * @brief Recognize the ClassExpression production.
     * @return Arena-owned subtree.
     */
    Node* ClassExpression();

    /**
     * @brief Recognize the Heritage production.
     * @param node Owner of the children in source order.
     */
    void Heritage(Node* node);

    /**
     * @brief Recognize the HeritageClause production.
     * @return Arena-owned subtree.
     */
    Node* HeritageClause();

    /**
     * @brief Recognize the Bases production.
     * @param node Owner of the children in source order.
     */
    void Bases(Node* node);

    /**
     * @brief Recognize the ExpressionWithTypeArguments production.
     * @return Arena-owned subtree.
     */
    Node* ExpressionWithTypeArguments();

    /**
     * @brief Modifiers are already attached. The cursor points at the declaration keyword.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* EnumDeclaration(Node* node);

    /**
     * @brief Recognize the EnumMembers production.
     * @param node Owner of the children in source order.
     */
    void EnumMembers(Node* node);

    /**
     * @brief Recognize the EnumMember production.
     * @return Arena-owned subtree.
     */
    Node* EnumMember();

    /**
     * @brief Recognize the Members production.
     * @param node Owner of the children in source order.
     */
    void Members(Node* node);

    /**
     * @brief Recognize the Member production.
     * @param signature True for interface and type literal members.
     * @return Arena-owned subtree.
     */
    Node* Member(bool signature);

    /**
     * @brief Recognize the SemicolonClassElement production.
     * @return Arena-owned subtree.
     */
    Node* SemicolonClassElement();

    /**
     * @brief Recognize the ClassStaticBlockDeclaration production.
     * @param node Member with its decorators and modifiers.
     * @return Arena-owned subtree.
     */
    Node* ClassStaticBlockDeclaration(Node* node);

    /**
     * @brief Accept a comma, explicit semicolon or automatic terminator.
     */
    void MemberEnd();

    /**
     * @brief The member name is attached. Read its annotation and the remaining field syntax.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* PropertySignature(Node* node);

    /**
     * @brief The member name is attached. Read its annotation and the remaining field syntax.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* PropertyDeclaration(Node* node);

    /**
     * @brief The name and optional marker are attached. Resume at the type parameters or opening
     * parenthesis.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* MethodSignature(Node* node);

    /**
     * @brief The name and optional marker are attached. Resume at the type parameters or opening
     * parenthesis.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* MethodDeclaration(Node* node);

    /**
     * @brief Recognize the CallSignature production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* CallSignature(Node* node);

    /**
     * @brief Recognize the ConstructSignature production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ConstructSignature(Node* node);

    /**
     * @brief Recognize the Constructor production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* Constructor(Node* node);

    /**
     * @brief Recognize the GetAccessor production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* GetAccessor(Node* node);

    /**
     * @brief Recognize the SetAccessor production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* SetAccessor(Node* node);

    /**
     * @brief Recognize the IndexSignature production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* IndexSignature(Node* node);

    /**
     * @brief Recognize the Type production.
     * @return Arena-owned subtree.
     */
    Node* Type();

    /**
     * @brief The check type is complete. An absent extends keyword leaves the original type
     * intact.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* ConditionalType(Node* left);

    /**
     * @brief Recognize the UnionType production.
     * @return Arena-owned subtree.
     */
    Node* UnionType();

    /**
     * @brief Recognize the UnionTail production.
     * @param node Owner of the children in source order.
     */
    void UnionTail(Node* node);

    /**
     * @brief Recognize the IntersectionType production.
     * @return Arena-owned subtree.
     */
    Node* IntersectionType();

    /**
     * @brief Recognize the IntersectionTail production.
     * @param node Owner of the children in source order.
     */
    void IntersectionTail(Node* node);

    /**
     * @brief Recognize the PostfixType production.
     * @return Arena-owned subtree.
     */
    Node* PostfixType();

    /**
     * @brief Recognize the TypeSuffix production.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* TypeSuffix(Node* left);

    /**
     * @brief The object type is complete. Consume one bracket suffix and wrap the given left
     * operand.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* ArrayType(Node* left);

    /**
     * @brief The object type is complete. Consume one bracket suffix and wrap the given left
     * operand.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* IndexedAccessType(Node* left);

    /**
     * @brief Recognize the PrimaryType production.
     * @return Arena-owned subtree.
     */
    Node* PrimaryType();

    /**
     * @brief Recognize the Primitive production.
     * @return True when the production matches.
     */
    bool Primitive() const;

    /**
     * @brief Recognize the ThisType production.
     * @return Arena-owned subtree.
     */
    Node* ThisType();

    /**
     * @brief Recognize the TypeOperator production.
     * @return Arena-owned subtree.
     */
    Node* TypeOperator();

    /**
     * @brief Recognize the TypePredicate production.
     * @return Arena-owned subtree.
     */
    Node* TypePredicate();

    /**
     * @brief Recognize the InferType production.
     * @return Arena-owned subtree.
     */
    Node* InferType();

    /**
     * @brief Recognize the LiteralType production.
     * @return Arena-owned subtree.
     */
    Node* LiteralType();

    /**
     * @brief Recognize the ParenthesizedType production.
     * @return Arena-owned subtree.
     */
    Node* ParenthesizedType();

    /**
     * @brief Recognize the Entity production.
     * @return Arena-owned subtree.
     */
    Node* Entity();

    /**
     * @brief The first name is the left operand. Fold successive dot segments into nested names.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* QualifiedName(Node* left);

    /**
     * @brief Recognize the TypeQuery production.
     * @return Arena-owned subtree.
     */
    Node* TypeQuery();

    /**
     * @brief Recognize the TypeReference production.
     * @return Arena-owned subtree.
     */
    Node* TypeReference();

    /**
     * @brief Recognize the ImportType production.
     * @return Arena-owned subtree.
     */
    Node* ImportType();

    /**
     * @brief Recognize the FunctionType production.
     * @return Arena-owned subtree.
     */
    Node* FunctionType();

    /**
     * @brief Recognize the ConstructorType production.
     * @return Arena-owned subtree.
     */
    Node* ConstructorType();

    /**
     * @brief Recognize the TypeLiteral production.
     * @return Arena-owned subtree.
     */
    Node* TypeLiteral();

    /**
     * @brief Recognize the MappedType production.
     * @return Arena-owned subtree.
     */
    Node* MappedType();

    /**
     * @brief Recognize the TupleType production.
     * @return Arena-owned subtree.
     */
    Node* TupleType();

    /**
     * @brief Recognize the TupleMembers production.
     * @param node Owner of the children in source order.
     */
    void TupleMembers(Node* node);

    /**
     * @brief Recognize the TupleMember production.
     * @return Arena-owned subtree.
     */
    Node* TupleMember();

    /**
     * @brief Recognize the OptionalType production.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* OptionalType(Node* left);

    /**
     * @brief Recognize the RestType production.
     * @return Arena-owned subtree.
     */
    Node* RestType();

    /**
     * @brief Recognize the NamedTupleMember production.
     * @return Arena-owned subtree.
     */
    Node* NamedTupleMember();

    /**
     * @brief Recognize the Expression production.
     * @return Arena-owned subtree.
     */
    Node* Expression();

    /**
     * @brief Recognize the CommaTail production.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* CommaTail(Node* left);

    /**
     * @brief Recognize the Assignment production.
     * @return Arena-owned subtree.
     */
    Node* Assignment();

    /**
     * @brief The target is complete. Consume the assignment operator before descending on its
     * right operand.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* AssignmentTail(Node* left);

    /**
     * @brief The condition is complete. An absent question mark leaves the original node intact.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* ConditionalExpression(Node* left);

    /**
     * @brief The binding power limits the binary tail. Tighter operations become nested right
     * operands.
     * @param minimum Minimum operator binding power.
     * @return Arena-owned subtree.
     */
    Node* BinaryExpression(int minimum);

    /**
     * @brief Accept operators at or above the current binding power. Only power associates to the
     * right.
     * @param left Detached left operand accumulated so far.
     * @param minimum Minimum operator binding power.
     * @return Arena-owned subtree.
     */
    Node* BinaryTail(Node* left, int minimum);

    /**
     * @brief Inspect adjacent angle tokens without advancing. The caller checks the operator
     * group.
     * @param width Number of adjacent tokens in the operator.
     * @return Operator kind after joining adjacent tokens.
     */
    Kind BinaryOperator(size_t& width) const;

    /**
     * @brief Retain the complete source range of a combined operator.
     * @param operatorKind Combined operator category.
     * @param width Number of adjacent tokens in the operator.
     * @return Arena-owned subtree.
     */
    Node* OperatorToken(K operatorKind, size_t width);

    /**
     * @brief The value is complete. Read the contextual operator and its type operand.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* AsExpression(Node* left);

    /**
     * @brief The value is complete. Read the contextual operator and its type operand.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* SatisfiesExpression(Node* left);

    /**
     * @brief Apply each suffix to the result of its predecessor without recursive left descent.
     * @param left Detached left operand accumulated so far.
     * @param update Permit a postfix update operator on this operand.
     * @return Arena-owned subtree.
     */
    Node* ExpressionSuffix(Node* left, bool update = true);

    /**
     * @brief Carry optional chaining across contiguous access and call nodes.
     * @param kind Selected syntax category.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* Chain(K kind, Node* left);

    /**
     * @brief The receiver is complete. Read one suffix and propagate the optional chain flag.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* PropertyAccessExpression(Node* left);

    /**
     * @brief The receiver is complete. Read one suffix and propagate the optional chain flag.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* ElementAccessExpression(Node* left);

    /**
     * @brief The receiver is complete. Read one suffix and propagate the optional chain flag.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* CallExpression(Node* left);

    /**
     * @brief The operand is complete. The caller has already ruled out a line break.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* NonNullExpression(Node* left);

    /**
     * @brief The operand is complete. The caller has already ruled out a line break.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* PostfixUnaryExpression(Node* left);

    /**
     * @brief Recognize the TaggedTemplateExpression production.
     * @param left Detached left operand accumulated so far.
     * @return Arena-owned subtree.
     */
    Node* TaggedTemplateExpression(Node* left);

    /**
     * @brief Read a primary followed by its access, call and postfix suffixes.
     * @return Arena-owned subtree.
     */
    Node* UnaryOperand();

    /**
     * @brief Recognize the Primary production.
     * @return Arena-owned subtree.
     */
    Node* Primary();

    /**
     * @brief Recognize the Literal production.
     * @return Arena-owned subtree.
     */
    Node* Literal();

    /**
     * @brief Recognize the ParenthesizedExpression production.
     * @return Arena-owned subtree.
     */
    Node* ParenthesizedExpression();

    /**
     * @brief Recognize the NewExpression production.
     * @return Arena-owned subtree.
     */
    Node* NewExpression();

    /**
     * @brief Recognize the MetaProperty production.
     * @return Arena-owned subtree.
     */
    Node* MetaProperty();

    /**
     * @brief Recognize the UnaryOperator production.
     * @return True when the production matches.
     */
    bool UnaryOperator() const;

    /**
     * @brief Recognize the TypeAssertionExpression production.
     * @return Arena-owned subtree.
     */
    Node* TypeAssertionExpression();

    /**
     * @brief Recognize the TypeOfExpression production.
     * @return Arena-owned subtree.
     */
    Node* TypeOfExpression();

    /**
     * @brief Recognize the VoidExpression production.
     * @return Arena-owned subtree.
     */
    Node* VoidExpression();

    /**
     * @brief Recognize the DeleteExpression production.
     * @return Arena-owned subtree.
     */
    Node* DeleteExpression();

    /**
     * @brief Recognize the AwaitExpression production.
     * @return Arena-owned subtree.
     */
    Node* AwaitExpression();

    /**
     * @brief Recognize the PrefixUnaryExpression production.
     * @return Arena-owned subtree.
     */
    Node* PrefixUnaryExpression();

    /**
     * @brief Recognize the YieldExpression production.
     * @return Arena-owned subtree.
     */
    Node* YieldExpression();

    /**
     * @brief Recognize the SpreadElement production.
     * @return Arena-owned subtree.
     */
    Node* SpreadElement();

    /**
     * @brief Recognize the ArrowFunction production.
     * @return Arena-owned subtree.
     */
    Node* ArrowFunction();

    /**
     * @brief Recognize the ArrowBody production.
     * @param node Owner of the children in source order.
     */
    void ArrowBody(Node* node);

    /**
     * @brief The callee and any explicit type arguments have already been attached.
     * @param node Owner of the children in source order.
     */
    void Arguments(Node* node);

    /**
     * @brief Recognize the ArrayLiteralExpression production.
     * @return Arena-owned subtree.
     */
    Node* ArrayLiteralExpression();

    /**
     * @brief Recognize the Elements production.
     * @param node Owner of the children in source order.
     * @param close Closing delimiter for the current list.
     */
    void Elements(Node* node, K close);

    /**
     * @brief Recognize the Element production.
     * @return Arena-owned subtree.
     */
    Node* Element();

    /**
     * @brief Recognize the OmittedExpression production.
     * @return Arena-owned subtree.
     */
    Node* OmittedExpression();

    /**
     * @brief Recognize the ObjectLiteralExpression production.
     * @return Arena-owned subtree.
     */
    Node* ObjectLiteralExpression();

    /**
     * @brief Recognize the Properties production.
     * @param node Owner of the children in source order.
     */
    void Properties(Node* node);

    /**
     * @brief Recognize the Property production.
     * @return Arena-owned subtree.
     */
    Node* Property();

    /**
     * @brief The property name is attached. Consume the colon and its assignment expression.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* PropertyAssignment(Node* node);

    /**
     * @brief The identifier is attached. Only a default initializer may follow.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ShorthandPropertyAssignment(Node* node);

    /**
     * @brief Recognize the SpreadAssignment production.
     * @return Arena-owned subtree.
     */
    Node* SpreadAssignment();

    /**
     * @brief Recognize the TemplateExpression production.
     * @return Arena-owned subtree.
     */
    Node* TemplateExpression(bool tagged = false);

    /**
     * @brief Recognize the Spans production.
     * @param node Owner of the children in source order.
     */
    void Spans(Node* node, bool tagged);

    /**
     * @brief Recognize the TemplateSpan production.
     * @return Arena-owned subtree.
     */
    Node* TemplateSpan(bool tagged = false);

    /**
     * @brief Recognize the TemplateLiteralType production.
     * @return Arena-owned subtree.
     */
    Node* TemplateLiteralType();

    /**
     * @brief Recognize the TypeSpans production.
     * @param node Owner of the children in source order.
     */
    void TypeSpans(Node* node);

    /**
     * @brief Recognize the TemplateLiteralTypeSpan production.
     * @return Arena-owned subtree.
     */
    Node* TemplateLiteralTypeSpan();

    /**
     * @brief Recognize the TemplateFragment production.
     * @param node Owner of the children in source order.
     */
    void TemplateFragment(Node* node, bool tagged);

    /**
     * @brief Recognize the ImportDeclaration production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ImportDeclaration(Node* node);

    /**
     * @brief Recognize the ImportBody production.
     * @param node Owner of the children in source order.
     */
    void ImportBody(Node* node);

    /**
     * @brief Recognize the ImportClause production.
     * @return Arena-owned subtree.
     */
    Node* ImportClause();

    /**
     * @brief Recognize the ImportEqualsDeclaration production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ImportEqualsDeclaration(Node* node);

    /**
     * @brief Recognize the ExternalModuleReference production.
     * @return Arena-owned subtree.
     */
    Node* ExternalModuleReference();

    /**
     * @brief Recognize the ExportDeclaration production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ExportDeclaration(Node* node);

    /**
     * @brief Recognize the ExportAssignment production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* ExportAssignment(Node* node);

    /**
     * @brief Recognize the NamespaceExportDeclaration production.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* NamespaceExportDeclaration(Node* node);

    /**
     * @brief Recognize the NamespaceImport production.
     * @return Arena-owned subtree.
     */
    Node* NamespaceImport();

    /**
     * @brief Recognize the NamedImports production.
     * @return Arena-owned subtree.
     */
    Node* NamedImports();

    /**
     * @brief Recognize the ImportList production.
     * @param node Owner of the children in source order.
     */
    void ImportList(Node* node);

    /**
     * @brief Recognize the ImportSpecifier production.
     * @return Arena-owned subtree.
     */
    Node* ImportSpecifier();

    /**
     * @brief Recognize the NamespaceExport production.
     * @return Arena-owned subtree.
     */
    Node* NamespaceExport();

    /**
     * @brief Recognize the NamedExports production.
     * @return Arena-owned subtree.
     */
    Node* NamedExports();

    /**
     * @brief Recognize the ExportList production.
     * @param node Owner of the children in source order.
     */
    void ExportList(Node* node);

    /**
     * @brief Recognize the ExportSpecifier production.
     * @return Arena-owned subtree.
     */
    Node* ExportSpecifier();

    /**
     * @brief Recognize the OptionalAttributes production.
     * @param node Owner of the children in source order.
     */
    void OptionalAttributes(Node* node);

    /**
     * @brief Recognize the ImportAttributes production.
     * @return Arena-owned subtree.
     */
    Node* ImportAttributes();

    /**
     * @brief Recognize the AttributeList production.
     * @param node Owner of the children in source order.
     */
    void AttributeList(Node* node);

    /**
     * @brief Recognize the ImportAttribute production.
     * @return Arena-owned subtree.
     */
    Node* ImportAttribute();

    /**
     * @brief Select a JSX fragment, paired element or self-closing tag.
     * @return Arena-owned subtree.
     */
    Node* Jsx();

    /**
     * @brief Leave the closing delimiter to Jsx so it can distinguish paired and self-closing
     * tags.
     * @return Arena-owned subtree.
     */
    Node* JsxOpeningElement();

    /**
     * @brief The name and attributes are attached. Consume the slash and closing angle.
     * @param node Owner of the children in source order.
     * @return Arena-owned subtree.
     */
    Node* JsxSelfClosingElement(Node* node);

    /**
     * @brief The opening tag is complete. Read children until the matching closing tag.
     * @param open Completed opening tag.
     * @return Arena-owned subtree.
     */
    Node* JsxElement(Node* open);

    /**
     * @brief Recognize the JsxFragment production.
     * @return Arena-owned subtree.
     */
    Node* JsxFragment();

    /**
     * @brief Recognize the JsxOpeningFragment production.
     * @return Arena-owned subtree.
     */
    Node* JsxOpeningFragment();

    /**
     * @brief Recognize the JsxClosingElement production.
     * @return Arena-owned subtree.
     */
    Node* JsxClosingElement();

    /**
     * @brief Recognize the JsxClosingFragment production.
     * @return Arena-owned subtree.
     */
    Node* JsxClosingFragment();

    /**
     * @brief Recognize the JsxChildren production.
     * @param node Owner of the children in source order.
     */
    void JsxChildren(Node* node);

    /**
     * @brief Recognize the JsxChild production.
     * @return Arena-owned subtree.
     */
    Node* JsxChild();

    /**
     * @brief Recognize the JsxExpression production.
     * @return Arena-owned subtree.
     */
    Node* JsxExpression();

    /**
     * @brief Read an identifier or a colon-qualified JSX name.
     * @return Arena-owned subtree.
     */
    Node* JsxName();

    /**
     * @brief Recognize the JsxNamespacedName production.
     * @return Arena-owned subtree.
     */
    Node* JsxNamespacedName();

    /**
     * @brief Recognize the JsxAttributes production.
     * @return Arena-owned subtree.
     */
    Node* JsxAttributes();

    /**
     * @brief Recognize the JsxSpreadAttribute production.
     * @return Arena-owned subtree.
     */
    Node* JsxSpreadAttribute();

    /**
     * @brief Recognize the JsxAttribute production.
     * @return Arena-owned subtree.
     */
    Node* JsxAttribute();

    /**
     * @brief Recognize the JsxValue production.
     * @return Arena-owned subtree or null for a missing initializer.
     */
    Node* JsxValue();
};

}

#endif
