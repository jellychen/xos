/**
 * @file sp-state.h
 * @brief Shares bounded lookahead and arena services across grammar productions.
 */

#ifndef GLSL_SP_STATE_H
#define GLSL_SP_STATE_H

#include <array>
#include <bitset>
#include <cstdint>
#include "../ast/ir-nodes.h"
#include "../lexical/lexical-cxxwrap.h"
#include "../ast/ir-arena.h"
#include "sp-binding.h"
#include "sp-depth.h"
#include "sp-token.h"
#include "parser-cxxwrap.h"
#include "sp-builtin-interface-kind.h"

namespace GLSL {

struct ParserPrecisionDefault;

/**
 * @brief Parses one translation unit using shared, locally predictive grammar productions.
 */
class ParserState final {
public:

    /**
     * @brief Rewinds the arena and dispatches the translation unit production.
     * @param source_lexing Stream reader, or null to use input_tokens.
     * @param source Preprocessed shader bytes.
     * @param input_tokens Optional array of preexisting tokens.
     * @param count Number of preexisting tokens.
     * @param stage Actual shader stage.
     * @return Complete syntax root or null on failure.
     */
    IrAggregate* Run(
        LexicalAnalyzer* source_lexing,
        std::string_view source,
        const LexToken*  input_tokens,
        std::size_t      count,
        IrShaderStage    stage);

    /**
     * @brief Stores a resource override independently of the current tree.
     * @param name Exact source spelling.
     * @param value Replacement value.
     * @return Whether the override was applied.
     */
    bool SetResourceLimit(std::string_view name, int value) noexcept;

    /**
     * @brief Arena that owns every syntax address and its attached metadata.
     */
    IrArena arena_;

    /**
     * @brief Last grammar or token stream failure.
     */
    ParserError error_;

    /**
     * @brief Borrowed source for interpreting token and node spans.
     */
    std::string_view source_;

    /**
     * @brief Optional side list of retained preprocessing directives.
     */
    IrAggregate* directives_ = nullptr;

    /**
     * @brief Client environment retained across arena resets.
     */
    GLSLTarget target_ = GLSL_TARGET_SOURCE;

    /**
     * @brief Whether the do-while body scope ends before evaluating the condition.
     */
    bool standard_do_while_scope_ = false;

    /**
     * @brief Records whether this parse folded any out-of-range ESSL shift using ANGLE's rule.
     */
    bool used_angle_shift_fallback_ = false;

    /**
     * @brief Records a negative floating-point constant folded to unsigned zero.
     */
    bool used_negative_float_to_unsigned_fallback_ = false;

private:

    friend class Parser;

    /**
     * @brief Iterates over external declarations without left recursion or list copying.
     * @return Root covering the entire preprocessed byte range.
     */
    IrAggregate* ParseTranslationUnit();

    /**
     * @brief Lazily owns requirements and execution modes for the active translation unit.
     */
    IrSpirvModule* spirv_module_ = nullptr;

    /**
     * @brief Gives only external declarations permission to consume a function body.
     * @return Source declaration or an explicit empty declaration.
     */
    IrNode* ParseExternalDeclaration();

    /**
     * @brief Uses the token after the name to distinguish a function from a variable declarator.
     * @param allow_definition True in a translation unit, where a function body is legal.
     * @param member True inside a structure or interface block.
     * @return Retained declaration, including otherwise lowered-away qualifier declarations.
     */
    IrAggregate* ParseDeclaration(bool allow_definition, bool member = false);

    /**
     * @brief Preserves shared base metadata while building each declaration's outer array
     * dimensions.
     * @param name Identifier token.
     * @param type Qualified type from the common declaration prefix.
     * @param initializer Whether the surrounding production permits an initializer.
     * @return Name, dimensions and optional initializer under one declarator.
     */
    IrAggregate* ParseDeclarator(const ParserToken& name, const IrType& type, bool initializer);

    /**
     * @brief Binds a named interface instance or exposes the members of an unnamed instance.
     * @param declaration External declaration containing the block type.
     * @param type Parsed block type and member declarations.
     */
    void ParseInterfaceBlock(IrAggregate& declaration, IrAggregate& type);

    /**
     * @brief Applies a declaration of defaults to subsequently declared blocks in its storage
     * class.
     * @param qualifier Standalone global layout qualification.
     */
    void RememberBlockLayout(const IrQualifier& qualifier) noexcept;

    /**
     * @brief Resolves inherited layouts and fixed offsets or locations for a parsed block.
     * @param block Block type with the members retained in declaration order.
     */
    void NormalizeBlockLayout(IrType& block) const noexcept;

    /**
     * @brief Measures one addressed block and rounds its end offset to the reference alignment.
     * @param reference Scalar physical buffer reference.
     * @return Byte stride, or zero when the referent has no fixed layout.
     */
    std::uint64_t BufferReferenceStride(const IrType& reference) const noexcept;

    /**
     * @brief Lowers address arithmetic to typed 64-bit operations.
     * @param token Arithmetic or indexing token.
     * @param op Addition or subtraction.
     * @param left First detached operand.
     * @param right Second detached operand.
     * @return Lowered expression, or null when the argument types do not match.
     */
    IrTyped* LowerBufferReferenceMath(
        const ParserToken& token,
        IrOperatorKind     op,
        IrTyped&           left,
        IrTyped&           right);

    /**
     * @brief Records standalone stage layouts that determine arrayed input or output size.
     * @param type Standalone layout and storage qualifier syntax.
     */
    void RememberStageLayout(const IrAggregate& type);

    /**
     * @brief Resolves a per-vertex array extent or shares it with a delayed stage layout.
     * @param type Interface declaration after its written array dimensions have been parsed.
     */
    void ResolveStageArray(IrType& type);

    /**
     * @brief Sizes the mesh view dimension independently of the vertex or primitive dimension.
     * @param type Output type after its explicit and inherited qualifiers have been applied.
     * @param member Whether the view dimension belongs to a block member.
     */
    void ResolveMeshViewArray(IrType& type, bool member) const noexcept;

    /**
     * @brief Tracks the next offset independently for each atomic counter buffer binding.
     * @param type Atomic uniform type with its final shape.
     * @param object Whether this is an object rather than a declaration of the default offset.
     */
    void ResolveAtomicOffset(IrType& type, bool object);

    /**
     * @brief Builds the implicit block dereference for a directly visible interface member.
     * @param name Source spelling of the member access.
     * @param member Field declaration found by lexical lookup.
     * @return Typed access, or null when the binding does not name an unnamed block member.
     */
    IrTyped* ResolveInterfaceMember(const ParserToken& name, const IrSymbol& member);

    /**
     * @brief Preserves a prototype even when there is no executable body to lower.
     * @param declaration Destination aggregate for the function.
     * @param type Return type syntax, already attached to the declaration.
     * @param name Function identifier.
     * @param allow_definition Whether this scope admits a function definition.
     * @return Function aggregate containing its return type, parameters and optional body.
     */
    IrAggregate* ParseFunction(
        IrAggregate&       declaration,
        IrAggregate&       type,
        const ParserToken& name,
        bool               allow_definition);

    /**
     * @brief Finds the return type established by the first declaration of an overload.
     * @param function Matched definition or prototype.
     * @param earlier Older bindings in the same hash bucket.
     * @param scope Scope containing the matched function binding.
     * @return Return type used by calls and return-statement precision propagation.
     */
    static const IrType& DeclaredReturnType(
        const IrAggregate&   function,
        const ParserBinding* earlier,
        unsigned             scope) noexcept;

    /**
     * @brief Declares a parameter if a name follows its type, otherwise preserves its type alone.
     * @return Parameter aggregate in the function's source-ordered parameter list.
     */
    IrAggregate* ParseParameter();

    /**
     * @brief Applies a qualified prefix before classifying the underlying type.
     * @param qualified Whether this site admits storage and other type qualifier prefixes.
     * @param global Whether this site uses the default storage of an external declaration.
     * @return Arena-owned type syntax and normalized type payload.
     */
    IrAggregate* ParseTypeSpecifier(bool qualified = true, bool global = false);

    /**
     * @brief Records a precision declaration in the active lexical scope.
     * @param type Parsed type and explicit precision.
     */
    void SetDefaultPrecision(const IrType& type);

    /**
     * @brief Applies the nearest matching default or the profile's initial default.
     * @param type Parsed type to complete when it has no explicit precision.
     */
    void ApplyDefaultPrecision(IrType& type) const noexcept;

    /**
     * @brief Removes precision declarations from the scope being closed.
     */
    void RestorePrecisionScope() noexcept;

    /**
     * @brief Reads an optional leading element type and then unary constant expressions.
     * @param type Type receiving ordered parameter syntax and normalized metadata.
     */
    void ParseTypeParameters(IrAggregate& type);

    /**
     * @brief Registers the name only after the member list, matching source visibility rules.
     * @param type Destination type node with already parsed qualifiers.
     */
    void ParseStruct(IrAggregate& type);

    /**
     * @brief Gives field names a nested scope and retains each original declaration.
     * @param type Structure or interface block receiving ordered fields.
     */
    void ParseStructMembers(IrAggregate& type);

    /**
     * @brief Retains size expressions and appends any dimensions inherited from a base type.
     * @param owner Aggregate receiving each explicit source dimension.
     * @param inner Optional preexisting element shape.
     * @return Memory-pool-owned shape metadata linked to the original expressions.
     */
    IrArraySizes* ParseArraySpecifier(IrAggregate& owner, const IrArraySizes* inner = nullptr);

    /**
     * @brief Retains all qualifier spellings and applies directly representable flags.
     * @param owner Type or standalone qualifier declaration receiving syntax and normalized values.
     * @param global Whether this declaration uses the external storage default.
     * @return Whether the optional qualifier list was present.
     */
    bool ParseQualifiers(IrAggregate& owner, bool global);

    /**
     * @brief Reads a nonempty layout list with source-order entries and optional assignments.
     * @param owner Type whose qualifiers receive the parsed layout.
     */
    void ParseLayoutQualifier(IrAggregate& owner);

    /**
     * @brief Parses an initializer with the destination type available to nested brace lists.
     * @param expected Optional destination type.
     * @return Scalar expression, typed brace list, or a folded composite constant.
     */
    IrTyped* ParseInitializer(const IrType* expected = nullptr);

    /**
     * @brief Dispatches structured control flow, blocks, declarations and expression statements.
     * @return One source statement.
     */
    IrNode* ParseStatement();

    /**
     * @brief Preserves an empty block and restores all names declared within a nested block.
     * @param new_scope False when a function body shares the parameter scope.
     * @return Compound statement with statements in lexical order.
     */
    IrAggregate* ParseCompoundStatement(bool new_scope = true);

    /**
     * @brief Retains the statement boundary and the trailing semicolon in its span.
     * @return Explicit empty node or one expression wrapped in a statement aggregate.
     */
    IrNode* ParseExpressionStatement();

    /**
     * @brief Admits a single initialized declaration where the grammar permits condition.
     * @return Typed expression or initialized declarator.
     */
    IrTyped* ParseCondition();

    /**
     * @brief Parses the nested true statement before deciding which if owns an else clause.
     * @return Selection with a condition and separate true and optional false roles.
     */
    IrNode* ParseSelectionStatement();

    /**
     * @brief Retains each case as a branch in the containing switch's direct statement sequence.
     * @return Switch with typed condition and a compound body.
     */
    IrNode* ParseSwitchStatement();

    /**
     * @brief Keeps for-initialization outside the loop node and inside the loop's lexical scope.
     * @return Loop, or a for-statement aggregate containing initialization and loop.
     */
    IrNode* ParseIterationStatement();

    /**
     * @brief Parses return values and validates the lexical nesting of break and continue.
     * @return Branch with its optional value in the EXPRESSION role.
     */
    IrNode* ParseJumpStatement();

    /**
     * @brief Parses a double-bracket list and attaches the controlled statement after the
     * attributes.
     * @return Aggregate holding attributes in source order followed by the controlled statement.
     */
    IrNode* ParseAttributedStatement();

    /**
     * @brief Preserves names and constant-expression arguments in source order.
     * @return Complete double-bracket attribute list.
     */
    IrAggregate* ParseAttributeList();

    /**
     * @brief Preserves a requirement value list or a scalar operand from intrinsic syntax.
     * @return Arena-owned operand with an exact source span.
     */
    IrTyped* ParseSpirvOperand();

    /**
     * @brief Decodes an instruction and stores its optional typed operands.
     * @param syntax Aggregate containing the operands in source order.
     * @param instruction Instruction receiving the set and opcode.
     * @param type Optional SPIR-V type receiving positional operands.
     */
    void DecodeSpirvInstruction(
        const IrAggregate&  syntax,
        IrSpirvInstruction& instruction,
        IrSpirvType*        type = nullptr);

    /**
     * @brief Applies a parsed SPIR-V qualifier to a type or to shader-level metadata.
     * @param kind Original qualifier token.
     * @param syntax Parsed qualifier and its operand occurrences.
     * @param owner Syntax and type receiving the decoded qualifier.
     */
    void ApplySpirvQualifier(LexTokenKind kind, const IrAggregate& syntax, IrAggregate& owner);

    /**
     * @brief Merges the module requirements at a keyed operand.
     * @param key Assignment whose right side may be a capability or extension list.
     */
    void AddSpirvRequirements(const IrBinary& key);

    /**
     * @brief Returns the translation unit's optional metadata, allocating it on first use.
     * @return Arena-owned module metadata.
     */
    IrSpirvModule& SpirvModule();

    /**
     * @brief Reads comma operators where the surrounding production allows them.
     * @param prefix Optional completed first postfix expression.
     * @return Left-associated expression tree.
     */
    IrTyped* ParseExpression(IrTyped* prefix = nullptr);

    /**
     * @brief Preserves binding direction for chains such as a = b += c.
     * @param prefix Optional completed first postfix expression.
     * @return Conditional expression or assignment with its recursive right operand.
     */
    IrTyped* ParseAssignment(IrTyped* prefix = nullptr);

    /**
     * @brief The middle arm admits comma operators. The last arm admits assignments.
     * @param prefix Optional completed first postfix expression.
     * @return Logical expression or a typed selection node.
     */
    IrTyped* ParseConditional(IrTyped* prefix = nullptr);

    /**
     * @brief Reuses one prefix parse and iterates over each left-associated run.
     * @param minimum Lowest precedence admitted at this position.
     * @param prefix Optional completed first postfix expression.
     * @return Left-associated tree. Recursive calls only move to higher precedence levels.
     */
    IrTyped* ParseBinary(unsigned minimum = 1, IrTyped* prefix = nullptr);

    /**
     * @brief Recursively consumes prefix unary operators before widening to binary precedence.
     * @return Unary operation or postfix expression.
     */
    IrTyped* ParseUnary();

    /**
     * @brief Attaches each suffix to the complete expression to its left.
     * @param type_prefix Previously parsed constructor type, if any.
     * @return Complete postfix chain.
     */
    IrTyped* ParsePostfix(IrTyped* type_prefix = nullptr);

    /**
     * @brief Reads an indivisible expression and retains parentheses in its original byte span.
     * @param binding Previously resolved binding for the current identifier, if any.
     * @return Arena-owned typed expression.
     */
    IrTyped* ParsePrimary(const ParserBinding* binding);

    /**
     * @brief Produces one typed source constant with shared arena storage for its scalar payload.
     * @return Constant node including its exact source range.
     */
    IrTyped* ParseLiteral();

    /**
     * @brief Copies evaluated constant components into the current AST arena.
     * @param type Resolved shape and basic type.
     * @param values Nonempty sequence of scalar components in column-major order.
     * @param count Number of components.
     * @param source Node carrying the folded expression's location and source span.
     * @return Folded constant with arena-owned component storage.
     */
    IrConstantUnion*
    Constant(const IrType& type, const IrConstant* values, std::size_t count, const IrNode& source);

    /**
     * @brief Creates a folded constant using a populated arena range.
     * @param type Resolved value type.
     * @param values Flattened components.
     * @param source Location and span to preserve.
     * @return New constant expression referencing the range.
     */
    IrConstantUnion*
    Constant(const IrType& type, const IrConstantArray& values, const IrNode& source);

    /**
     * @brief Selects a contiguous aggregate member without copying multi-component payloads.
     * @param type Selected value type.
     * @param value Existing aggregate constant.
     * @param start Offset in the aggregate's flattened representation.
     * @param count Width of the selection.
     * @return Folded element with independent storage when it is a scalar.
     */
    IrConstantUnion* ConstantSlice(
        const IrType&          type,
        const IrConstantUnion& value,
        std::size_t            start,
        std::size_t            count);

    /**
     * @brief Builds the type of one element of a known array.
     * @param array Source array type.
     * @return Element type with just the outer array dimension removed.
     */
    IrType ArrayElementType(const IrType& array);

    /**
     * @brief Fills inferred constructor extents without changing the original type syntax.
     * @param array Typed constructor array.
     * @param first First constructor operand.
     */
    void InferConstructorArray(IrType& array, const IrNode* first);

    /**
     * @brief Resolves a subscript's element or matrix column type.
     * @param node Building subscript with its receiver attached.
     * @param base Type before removing one outer dimension.
     */
    void ResolveSubscript(IrBinary& node, const IrType& base);

    /**
     * @brief Evaluates a constant vector component or matrix column.
     * @param token Opening bracket.
     * @param base Indexed expression.
     * @param index Index expression.
     * @return Folded constant, or null when the subscript requires an operator.
     */
    IrConstantUnion*
    FoldSubscript(const ParserToken& token, const IrTyped& base, const IrTyped& index);

    /**
     * @brief Resolves a known structure field or vector swizzle to its semantic operator.
     * @param dot Member access delimiter.
     * @param field Source member name.
     * @param base Receiver expression.
     * @param implicit Whether this access came from a directly visible block member.
     * @return Resolved index or unresolved method syntax when type information is unavailable.
     */
    IrTyped* ResolveMember(
        const ParserToken& dot,
        const ParserToken& field,
        IrTyped&           base,
        bool               implicit = false);

    /**
     * @brief Creates an integer payload for a semantic index with no extra heap control block.
     * @param token Anchor for the generated component.
     * @param value Field or lane index.
     * @param unsigned_index Whether the field ordinal is an unsigned IR constant.
     * @return Arena-owned integer constant.
     */
    IrConstantUnion*
    IndexConstant(const ParserToken& token, unsigned value, bool unsigned_index = false);

    /**
     * @brief Binds a call or folds a statically known method result.
     * @param call Aggregate containing the callee and all arguments.
     * @param extensions Numeric extensions at the call site.
     * @return Resolved expression or the original call.
     */
    IrTyped* ResolveCall(IrAggregate& call, ParserExtensions extensions);

    /**
     * @brief Selects a visible overload when the call requires an implicit conversion.
     * @param call Source call with its original argument types.
     * @param visible Latest binding of the call's name.
     * @param extensions Numeric extension rules at the call site.
     * @return Unambiguous overload, or null when no candidate can be selected.
     */
    const IrAggregate* FindConvertingOverload(
        const IrAggregate&   call,
        const ParserBinding& visible,
        ParserExtensions     extensions) const noexcept;

    /**
     * @brief Materializes conversions around a selected user-defined call.
     * @param call Resolved call before changing its argument list.
     * @param function Selected declaration containing the parameter types and directions.
     * @param extensions Numeric extension rules at the call site.
     * @return Typed call or a sequence that also copies converted output parameters back.
     */
    IrTyped*
    LowerUserCall(IrAggregate& call, const IrAggregate& function, ParserExtensions extensions);

    /**
     * @brief Writes back a sparse built-in's texel when its destination needs a conversion.
     * @param call Resolved operation with a typed resource and output operand.
     * @param extensions Numeric conversion rules at the call site.
     * @return Original call or a sequence retaining both result and output.
     */
    IrTyped* LowerSparseCall(IrAggregate& call, ParserExtensions extensions);

    /**
     * @brief Materializes the resolved call's input conversions and output temporaries.
     * @param call Resolved call with its original arguments.
     * @param param First user formal parameter, when resolving a user overload.
     * @param builtin_output Concrete destination type when lowering one built-in output.
     * @param extensions Numeric conversion rules at the call site.
     * @param copy_generic_output Whether the native prototype needs a typed temporary and copy-out.
     * @return Call or a typed comma sequence with any required write-back assignments.
     */
    IrTyped* LowerCallArguments(
        IrAggregate&     call,
        const IrNode*    param,
        const IrType*    builtin_output,
        ParserExtensions extensions,
        bool             copy_generic_output = false);

    /**
     * @brief Lowers an intrinsic prototype with an exact or promotable argument list.
     * @param call Call that owns the argument occurrences.
     * @param function Visible intrinsic prototype.
     * @param extensions Numeric extensions active at the call.
     * @param exact Whether the argument list was already checked for an exact match.
     * @return Whether the intrinsic operation was resolved.
     */
    bool LowerSpirvCall(
        IrAggregate&       call,
        const IrAggregate& function,
        ParserExtensions   extensions,
        bool               exact);

    /**
     * @brief Assigns the operation and result shape and converts matching built-in arguments.
     * @param call Call with no visible user-defined overload.
     * @param extensions Numeric extensions at the call site.
     */
    void ResolveBuiltinCall(IrAggregate& call, ParserExtensions extensions);

    /**
     * @brief Types an ARM tensor call and materializes the optional operand mask.
     * @param call Call whose first argument is a tensor.
     * @param first Tensor operand in source order.
     * @param extensions Extensions active at the call.
     * @return Whether the tensor and argument types match the intrinsic.
     */
    bool ResolveTensorBuiltin(IrAggregate& call, IrNode& first, ParserExtensions extensions);

    /**
     * @brief Resolves the typed tile-image attachment read and optional sample index.
     * @param call Source call receiving the attachment operation.
     * @param argument First argument, if supplied.
     * @param extensions Active conversion and tile-image extensions.
     * @return Whether the call matches an attachment read.
     */
    bool
    ResolveTileImageBuiltin(IrAggregate& call, const IrNode* argument, ParserExtensions extensions);

    /**
     * @brief Resolves integer dot products and expectation hints declared by GLSL extensions.
     * @param call Call without a visible user overload.
     * @param first First value argument.
     * @param extensions Extensions in effect at the call.
     * @return Whether an extension overload matched the call.
     */
    bool ResolveNumericExtensionBuiltin(
        IrAggregate&     call,
        const IrNode&    first,
        ParserExtensions extensions);

    /**
     * @brief Matches an integer packing or bit reinterpretation overload.
     * @param call Call receiving its exact operator and result type.
     * @param first First source argument.
     * @param extensions Numeric extension directives active at the call.
     * @return Whether a supported bit-level signature matched.
     */
    bool ResolveBitPackingBuiltin(
        IrAggregate&     call,
        const IrNode&    first,
        ParserExtensions extensions) const noexcept;

    /**
     * @brief Resolves synchronization, atomic and image operations.
     * @param call Call with no visible user-defined overload.
     * @param argument First argument, or null when the argument list is empty.
     * @param extensions Extensions active at the call.
     * @return Whether the arguments matched a supported memory built-in.
     */
    bool
    ResolveMemoryBuiltin(IrAggregate& call, const IrNode* argument, ParserExtensions extensions);

    /**
     * @brief Resolves vote, arithmetic, shuffle and ballot operations on subgroups.
     * @param call Call without a visible user-defined overload.
     * @param argument First argument, or null for election.
     * @return Whether a subgroup signature matched the call.
     */
    bool
    ResolveSubgroupBuiltin(IrAggregate& call, const IrNode* argument, ParserExtensions extensions);

    /**
     * @brief Resolves desktop ARB and AMD ballot operations.
     * @param call Source call receiving the selected operation and result shape.
     * @param argument First source argument.
     * @param extensions Extension and numeric conversion rules in scope.
     * @return Whether a ballot, exchange, reduction, or scan overload matched.
     */
    bool ResolveLegacyBallotBuiltin(
        IrAggregate&     call,
        const IrNode&    argument,
        ParserExtensions extensions);

    /**
     * @brief Binds a ray query or ray tracing intrinsic and materializes input conversions.
     * @param call Call without a visible user overload.
     * @param extensions Numeric extensions at the call site.
     * @return Whether the call matched a ray intrinsic signature.
     */
    bool ResolveRayBuiltin(IrAggregate& call, ParserExtensions extensions);

    /**
     * @brief Reattaches an intrinsic's arguments in order after component conversions.
     * @param call Call with its leading callee followed by its argument nodes.
     * @param types Target component types in operand order.
     * @param count Number of argument nodes.
     * @param extensions Numeric extensions active at the call.
     */
    void ConvertCallArguments(
        IrAggregate&       call,
        const IrBasicType* types,
        unsigned           count,
        ParserExtensions   extensions);

    /**
     * @brief Resolves a typed input supplied to a ray tracing shader stage.
     * @param symbol Unbound source reference.
     * @return Whether the current stage supplies this ray input.
     */
    bool ResolveRayVariable(IrSymbol& symbol);

    /**
     * @brief Materializes a ray flag, intersection classification or hit-kind constant.
     * @param token Source token of the constant.
     * @param name Exact source spelling.
     * @return Foldable constant or null for another name.
     */
    IrConstantUnion* ResolveRayConstant(const ParserToken& token, std::string_view name);

    /**
     * @brief Resolves modern texture sampling, fetch, gather and query signatures.
     * @param call Call without a visible user-defined overload.
     * @param sampler First argument, whose type describes the sampled resource.
     * @param extensions Extensions active at the call.
     * @return Whether the call matched a supported texture signature.
     */
    bool ResolveTextureBuiltin(
        IrAggregate&     call,
        const IrNode&    sampler,
        ParserExtensions extensions) const noexcept;

    /**
     * @brief Resolves NV texture footprints and AMD fragment mask operations.
     * @param call Source call to type.
     * @param resource Sampler or subpass attachment supplied as the first argument.
     * @param extensions Extension and conversion rules active at the call site.
     * @return Whether a texture extension overload matched.
     */
    bool ResolveExtendedTextureBuiltin(
        IrAggregate&     call,
        const IrNode&    resource,
        ParserExtensions extensions);

    /**
     * @brief Resolves the original GLSL and ESSL sampling aliases.
     * @param call Call whose name was absent from the core built-in table.
     * @param argument First supplied argument.
     */
    void ResolveLegacyTexture(IrAggregate& call, const IrNode& argument, bool arrays_only)
        const noexcept;

    /**
     * @brief Evaluates a resolved floating-point built-in with constant operands.
     * @param call Resolved built-in call and its argument subtrees.
     * @return Folded result when supported, or the original call.
     */
    IrTyped* FoldBuiltinCall(IrAggregate& call);

    /**
     * @brief Compares constant vectors lane by lane and constructs a Boolean vector.
     * @param call Built-in relational call.
     * @param left First constant argument.
     * @param right Second constant argument.
     * @return Folded vector, or null when the operator or operands are unsupported.
     */
    IrConstantUnion* FoldVectorComparison(
        const IrAggregate&     call,
        const IrConstantArray& left,
        const IrConstantArray& right);

    /**
     * @brief Records the type of a stage-specific built-in variable.
     * @param symbol Unbound identifier from the source.
     */
    void ResolveBuiltinVariable(IrSymbol& symbol);

    /**
     * @brief Records the type of a version-dependent extended fragment input.
     * @param symbol Unbound identifier in a fragment expression.
     */
    void ResolveExtendedFragmentInput(IrSymbol& symbol) const noexcept;

    /**
     * @brief Reads a configured scalar resource used by a built-in type.
     * @param name Exact source spelling.
     * @return Effective value, or zero if the resource is unknown.
     */
    int ResourceValue(std::string_view name) const noexcept;

    /**
     * @brief Emits the value of an implementation-dependent integer constant.
     * @param name Source token for the constant.
     * @param spelling Borrowed token spelling.
     * @return Constant node, or null when the name is unavailable.
     */
    IrConstantUnion* ResolveResourceConstant(const ParserToken& name, std::string_view spelling);

    /**
     * @brief Reads a named constant from the memory scope and semantics vocabulary.
     * @param token Token carrying the source coordinates.
     * @param name Constant spelling.
     * @return Arena-owned int constant, or null for an unknown name.
     */
    IrConstantUnion* ResolveMemoryConstant(const ParserToken& token, std::string_view name);

    /**
     * @brief Resolves the enumerants used by cooperative matrix and vector built-ins.
     * @param token Source identifier token.
     * @param spelling Name of the requested cooperative type or layout constant.
     * @return Resolved integer constant, or null when the name is unknown.
     */
    IrConstantUnion* ResolveCooperativeConstant(
        const ParserToken& token,
        std::string_view   spelling);

    /**
     * @brief Resolves cooperative matrix loads, stores and multiply-add calls.
     * @param call Source call and its ordered arguments.
     * @param first First argument, already known to have cooperative matrix type.
     * @param extensions Numeric extensions active at the call site.
     * @return Whether a compatible cooperative matrix overload was found.
     */
    bool
    ResolveCooperativeBuiltin(IrAggregate& call, const IrNode& first, ParserExtensions extensions);

    /**
     * @brief Resolves cooperative vector arithmetic, loads, stores and matrix operations.
     * @param call Source call receiving the resolved operation and type.
     * @param first First operand with cooperative vector type.
     * @param extensions Implicit conversion rules active at the call site.
     * @return Whether the arguments match a cooperative vector overload.
     */
    bool ResolveCooperativeVectorBuiltin(
        IrAggregate&     call,
        const IrNode&    first,
        ParserExtensions extensions);

    /**
     * @brief Finds the semantic identifier of an EXT mesh index output.
     * @param name Source spelling of the output variable.
     * @return Built-in semantic for a point, line or triangle index array, or EbvNone.
     */
    static IrBuiltInVariable MeshIndexBuiltin(std::string_view name) noexcept;

    /**
     * @brief Types the EXT mesh output-count or task dispatch operation.
     * @param call Parsed operation receiving its resolved type and opcode.
     * @param first First scalar operand, when present.
     * @param extensions Implicit conversion rules and active mesh language extension.
     * @return Whether the name, stage and operands match an EXT mesh builtin.
     */
    bool ResolveMeshBuiltin(IrAggregate& call, const IrNode& first, ParserExtensions extensions);

    /**
     * @brief Lowers a cooperative conversion that writes the result to its last argument.
     * @param call Source call with its input operands and destination.
     * @param first First source operand.
     * @param extensions Numeric conversion rules active at the call.
     * @return Typed assignment, or null when no conversion matches.
     */
    IrTyped* LowerCooperativeConversionQCOM(
        IrAggregate&     call,
        const IrNode&    first,
        ParserExtensions extensions);

    /**
     * @brief Resolves a fragment shading-rate flag.
     * @param token Source occurrence of the flag name.
     * @param name Exact flag spelling.
     * @return Constant flag value, or null when unavailable.
     */
    IrConstantUnion* ResolveShadingRateConstant(const ParserToken& token, std::string_view name);

    /**
     * @brief Returns the active compute, mesh or task workgroup size at a source use.
     * @param name Source token naming the built-in.
     * @return An ordinary constant, a specialization symbol or null for an unrelated stage.
     */
    IrTyped* ResolveWorkgroupSize(const ParserToken& name);

    /**
     * @brief Allocates an array shape for a built-in symbol or field.
     * @param extent First dimension, or zero for an unsized array.
     * @return Shape owned by the current arena.
     */
    IrArraySizes* MakeBuiltinArray(unsigned extent);

    /**
     * @brief Resolves a legacy OpenGL uniform array and shares its resource-sized extent.
     * @param symbol Unbound source reference.
     * @return Whether the symbol is one of the legacy arrays.
     */
    bool ResolveLegacyUniformArray(IrSymbol& symbol);

    /**
     * @brief Supplies typed subgroup variables to shader stages with subgroup operations.
     * @param symbol Unbound source reference.
     * @return Whether the symbol is one of the standard subgroup variables.
     */
    bool ResolveSubgroupVariable(IrSymbol& symbol) const noexcept;

    /**
     * @brief Builds one of the stage's implicit interface blocks on demand.
     * @param kind Selects the block and its declared direction.
     * @return Arena-owned type shared by references to that block.
     */
    const IrType& BuiltinInterface(BuiltinInterfaceKind kind);

    /**
     * @brief Selects the anonymous stage block that supplies a directly visible built-in field.
     * @param name Source name of the candidate field.
     * @return Stage block kind, or COUNT when the field has no anonymous block.
     */
    BuiltinInterfaceKind UnnamedBuiltinInterface(std::string_view name) const noexcept;

    /**
     * @brief Tests whether the active invariant pragma covers a built-in output.
     * @param name Source name of the built-in variable.
     * @return Whether this implicit output is invariant.
     */
    bool InvariantBuiltin(std::string_view name) const noexcept;

    /**
     * @brief Records a precise redeclaration of an implicit built-in symbol.
     * @param name Borrowed built-in spelling retained in this translation unit.
     */
    void RememberPreciseBuiltin(std::string_view name);

    /**
     * @brief Checks whether the specified built-in symbol was redeclared precise.
     * @param name Exact source spelling of the built-in or anonymous block member.
     * @return Whether subsequent occurrences carry the no-contraction qualifier.
     */
    bool PreciseBuiltin(std::string_view name) const noexcept;

    /**
     * @brief Applies the canonical order and types to fields of a redeclared built-in block.
     * @param block Retained interface syntax with its authored member declarations.
     * @param named Whether the block has an instance name.
     */
    void ResolveBuiltinBlockRedeclaration(IrAggregate& block, bool named);

    /**
     * @brief Completes an existing anonymous interface member from an explicit array declaration.
     * @param symbol Declaration carrying the written array extent.
     * @return Whether this declaration updates a block member instead of introducing a symbol.
     */
    bool CompleteBuiltinInterfaceArray(IrSymbol& symbol);

    /**
     * @brief Lowers a visible built-in block member to a typed field selection.
     * @param token Token identifying the member.
     * @param name Exact spelling of the built-in member.
     * @return Field selection, or null if this stage does not use an anonymous block for it.
     */
    IrTyped* ResolveBuiltinInterfaceMember(const ParserToken& token, std::string_view name);

    /**
     * @brief Builds a shared built-in structure type on first use.
     * @param name Exact source spelling of the structure.
     * @return Type valid for the current translation unit, or null for an unknown name.
     */
    const IrType* BuiltinStruct(std::string_view name);

    /**
     * @brief Resolves a uniform supplied by the depth range or compatibility state.
     * @param symbol Unbound reference to a built-in uniform.
     * @return Whether the named uniform is available.
     */
    bool ResolveBuiltinStructUniform(IrSymbol& symbol);

    /**
     * @brief Marks a built-in constructor with its semantic operator and result type.
     * @param call Construction expression with the type followed by its arguments.
     * @param extensions Extensions active at the constructor.
     */
    void ResolveConstructor(IrAggregate& call, ParserExtensions extensions);

    /**
     * @brief Converts one constructor argument to the destination's component type.
     * @param operand Detached argument with its original shape and type.
     * @param target Constructed value type.
     * @param only_argument Whether the constructor has exactly one argument.
     * @param slot Argument's zero-based position in the constructor.
     * @param extensions Numeric extensions active at the constructor.
     * @return Original argument, folded constant, or explicit conversion over the argument.
     */
    IrTyped* ConvertConstructorArgument(
        IrTyped&         operand,
        const IrType&    target,
        bool             only_argument,
        std::size_t      slot,
        ParserExtensions extensions);

    /**
     * @brief Applies the core numeric promotions allowed for an initializer.
     * @param operand Detached initializer expression.
     * @param target Type of the variable or aggregate element being initialized.
     * @return Promoted expression, or the original value when no promotion applies.
     */
    IrTyped*
    ConvertInitializer(IrTyped& operand, const IrType& target, ParserExtensions extensions);

    /**
     * @brief Promotes a detached expression to the destination component type.
     * @param operand Operand of an assignment, return or other one-way conversion.
     * @param target Required component type.
     * @param extensions Numeric extensions at the operation.
     * @return Converted expression, or the original value when no promotion applies.
     */
    IrTyped* PromoteNumeric(IrTyped& operand, IrBasicType target, ParserExtensions extensions);

    /**
     * @brief Finds the common component type of the two operands of a GLSL operation.
     * @param left Detached left operand.
     * @param right Detached right operand.
     * @param op Operation that consumes both operands.
     * @param extensions Numeric extensions at the operation.
     */
    void PromoteNumericPair(
        IrTyped*&        left,
        IrTyped*&        right,
        IrOperatorKind   op,
        ParserExtensions extensions);

    /**
     * @brief Tests an implicit scalar or component-wise GLSL promotion.
     * @param from Current component type.
     * @param to Required component type.
     * @param extensions Numeric extensions at the operation.
     * @return Whether the current version or an extension allows the conversion.
     */
    bool CanPromoteNumeric(IrBasicType from, IrBasicType to, ParserExtensions extensions)
        const noexcept;

    /**
     * @brief Converts ordinary numeric components, preserving the original operand shape.
     * @param operand Detached source value.
     * @param target Result component type.
     * @param extensions Numeric extensions active at the conversion.
     * @param explicit_conversion Whether this is a constructor's unary conversion.
     * @return Folded constant or unary conversion, or the original unsupported value.
     */
    IrTyped* ConvertNumeric(
        IrTyped&         operand,
        IrBasicType      target,
        ParserExtensions extensions,
        bool             explicit_conversion = false);

    /**
     * @brief Folds a supported scalar or vector construction from constant arguments.
     * @param call Resolved constructor, whose source span is carried into the result.
     * @param extensions Numeric extensions active at the constructor.
     * @return Constant result or the unchanged constructor.
     */
    IrTyped* FoldConstructor(IrAggregate& call, ParserExtensions extensions);

    /**
     * @brief Builds a component conversion or folds known cooperative vector components.
     * @param call Constructor with its result type and source syntax.
     * @param first First argument in the constructor.
     * @param extensions Numeric extensions active at the constructor.
     * @return Equivalent typed expression, possibly the original constructor.
     */
    IrTyped*
    FoldCooperativeVectorConstructor(IrAggregate& call, IrNode& first, ParserExtensions extensions);

    /**
     * @brief Folds a typed array or structure constructor with fully constant operands.
     * @param call Constructor expression.
     * @param first First constructor argument.
     * @return Flattened constant if evaluated, otherwise the constructor input.
     */
    IrTyped* FoldAggregateConstructor(IrAggregate& call, const IrNode* first);

    /**
     * @brief Resolves the result shape and operation for compatible arithmetic operands.
     * @param node Binary operation being typed.
     * @param left Left operand type.
     * @param right Right operand type.
     */
    static void ResolveBinaryType(IrBinary& node, const IrType& left, const IrType& right) noexcept;

    /**
     * @brief Folds arithmetic whose constant operands include a vector or matrix.
     * @param op Source arithmetic operation.
     * @param left Left expression.
     * @param right Right expression.
     * @return Folded result when the operation and its shape are supported.
     */
    IrConstantUnion*
    FoldComposite(IrOperatorKind op, const IrConstantUnion& left, const IrConstantUnion& right);

    /**
     * @brief Reads source spelling without allocating.
     * @param token Token to read.
     */
    std::string_view Text(const ParserToken& token) const noexcept;

    /**
     * @brief Returns the kind at the predictive cursor.
     */
    LexTokenKind Kind() const noexcept {
        return current_.Kind();
    }

    /**
     * @brief Returns the first token after the predictive cursor.
     */
    LexTokenKind NextKind() const noexcept {
        return next_.Kind();
    }

    /**
     * @brief Consumes the current token when its source record is not needed by the caller.
     */
    void Advance();

    /**
     * @brief Advances one token and returns its source record.
     */
    ParserToken Take();

    /**
     * @brief Consumes a token if present.
     * @param kind Optional token kind.
     */
    bool Match(LexTokenKind kind);

    /**
     * @brief Consumes a required token or fails.
     * @param kind Expected token.
     */
    ParserToken Require(LexTokenKind kind);

    /**
     * @brief Reports a structured failure at the active lookahead token.
     * @param message Static expectation or error description.
     * @param expected Required exact token, if applicable.
     */
    [[noreturn]] void Fail(
        std::string_view message,
        LexTokenKind     expected = LexTokenKind::END_OF_INPUT);

    /**
     * @brief Checks and enters a structural nesting level.
     */
    ParserDepth Enter();

    /**
     * @brief Reads the next significant token and retains directive metadata.
     */
    ParserToken Read();

    /**
     * @brief Applies one preprocessing line control.
     * @param token Directive token.
     */
    void ReadDirective(const ParserToken& token);

    /**
     * @brief Initializes a node from a token.
     * @param node Target node.
     * @param start Location.
     */
    void Locate(IrNode& node, const ParserToken& start) const noexcept;

    /**
     * @brief Extends an anchored node through the last consumed token.
     * @param node Target node.
     */
    void Finish(IrNode& node) const noexcept;

    /**
     * @brief Creates one aggregate using the same syntax and semantic storage as other IR nodes.
     * @param start Location anchoring the span.
     * @param syntax Source production.
     * @param op Initial semantic operator.
     * @return Stable arena-owned aggregate.
     */
    IrAggregate* Aggregate(
        const ParserToken& start,
        IrSyntaxKind       syntax,
        IrOperatorKind     op = IrOperatorKind::EOpSequence);

    /**
     * @brief Creates a source symbol and resolves any visible lexical value binding.
     * @param token Identifier or retained spelled keyword.
     * @param binding Optional visible declaration supplying symbol identity and type.
     * @return Stable arena-owned symbol.
     */
    IrSymbol* Symbol(const ParserToken& token, const ParserBinding* binding = nullptr);

    /**
     * @brief Attaches a completed child by role.
     * @param parent Owner.
     * @param child Optional child.
     * @param role Incoming edge role.
     */
    void Attach(IrNode& parent, IrNode* child, IrChildRole role = IrChildRole::SEQUENCE);

    /**
     * @brief Returns whether the active tokens can start a declaration.
     */
    bool StartsDeclaration() const noexcept;

    /**
     * @brief Returns whether the lookahead names a type.
     * @param token Candidate token.
     * @param binding Optional destination for the identifier's visible binding.
     */
    bool NamesType(const ParserToken& token, const ParserBinding** binding = nullptr)
        const noexcept;

    /**
     * @brief Tests qualifier tokens without reading their arguments.
     * @param kind Candidate kind.
     */
    static bool IsQualifier(LexTokenKind kind) noexcept;

    /**
     * @brief Maps one built-in type.
     * @param kind Kind.
     * @param type Optional destination.
     */
    static bool BuiltinType(LexTokenKind kind, IrType* type = nullptr) noexcept;

    /**
     * @brief Recognizes names introduced as structures by extension built-ins.
     */
    static bool IsBuiltinStruct(std::string_view name) noexcept;

    /**
     * @brief Finds the most recent visible type or value of a spelling.
     * @param name Borrowed identifier.
     * @return Visible binding, or null for an unresolved name.
     */
    ParserBinding* Find(std::string_view name) const noexcept;

    /**
     * @brief Opens a lexical scope and returns the binding stack marker for leaving it.
     */
    ParserBinding* PushScope() noexcept {
        ++scope_level_;
        return binding_top_;
    }

    /**
     * @brief Adds a declaration to the current lexical scope.
     * @param name Declaration spelling.
     * @param declaration Type or symbol to bind.
     * @param is_type True for a user-defined type.
     */
    void Bind(std::string_view name, IrTyped& declaration, bool is_type);

    /**
     * @brief Removes all bindings above a saved scope marker.
     * @param marker Previous top.
     */
    void RestoreScope(ParserBinding* marker) noexcept;

    /**
     * @brief Maps a branch keyword to its upstream operator.
     * @param kind Token kind.
     */
    static IrOperatorKind BranchOperator(LexTokenKind kind) noexcept;

    /**
     * @brief Constructs one typed binary operation using left/right roles.
     * @param token Source operator.
     * @param operation Upstream operator identity.
     * @param left Left expression.
     * @param right Right expression.
     * @return Completed operation with both operands and the entire expression span.
     */
    IrBinary*
    Binary(const ParserToken& token, IrOperatorKind operation, IrTyped& left, IrTyped& right);

    /**
     * @brief Forms a typed unary node.
     * @param token Operator.
     * @param operation IR operator.
     * @param operand Expression.
     * @param prefix Whether the operator precedes the operand.
     */
    IrUnary*
    Unary(const ParserToken& token, IrOperatorKind operation, IrTyped& operand, bool prefix);

    /**
     * @brief Streaming token supplier; mutually exclusive with array input.
     */
    LexicalAnalyzer* lexer_ = nullptr;

    /**
     * @brief Current array position for preexisting input.
     */
    const LexToken* tokens_ = nullptr;

    /**
     * @brief Unread array records.
     */
    std::size_t remaining_ = 0;

    /**
     * @brief Current and next significant lookahead, including stable EOF.
     */
    ParserToken current_, next_;

    /**
     * @brief Most recently consumed token, used to complete source spans.
     */
    ParserToken previous_;

    /**
     * @brief Active physical-to-logical line offset.
     */
    std::int64_t line_delta_ = 0;

    /**
     * @brief Logical numbered source string.
     */
    int source_index_ = 0;

    /**
     * @brief Logical filename, borrowed from arena storage when present.
     */
    std::string* source_name_ = nullptr;

    /**
     * @brief Distinguishes old desktop #line semantics from the next-line rule.
     */
    bool line_sets_next_ = false;

    /**
     * @brief Whether the active language uses embedded-profile literal rules.
     */
    bool essl_ = false;

    /**
     * @brief Effective language version for profile-specific built-ins.
     */
    int language_version_ = 0;

    /**
     * @brief Whether the selected desktop profile declares the compatibility built-ins.
     */
    bool legacy_desktop_ = false;

    /**
     * @brief Numeric extensions in effect at the next token read from the source.
     */
    ParserExtensions extensions_ = 0;

    /**
     * @brief Actual source stage recorded on symbols.
     */
    IrShaderStage stage_ = IrShaderStage::EShLangVertex;

    /**
     * @brief Effective default dimensions from the input layout.
     */
    std::array<unsigned, 3> workgroup_size_{};

    /**
     * @brief Shared constant payload for the current dimensions, built on the first reference.
     */
    IrConstant* workgroup_values_ = nullptr;

    /**
     * @brief Whether an input layout explicitly specifies any dimension.
     */
    bool workgroup_declared_ = false;

    /**
     * @brief Whether any input dimension can be specialized.
     */
    bool workgroup_specialized_ = false;

    /**
     * @brief Whether a parsed layout declares an explicit specialization constant.
     */
    bool specialization_declared_ = false;

    /**
     * @brief Layout defaults for uniform, buffer and shared blocks in that order.
     */
    std::array<IrLayoutMatrix, 3>  block_matrix_{};
    std::array<IrLayoutPacking, 3> block_packing_{};

    /**
     * @brief Per-vertex and per-primitive extents established by the current stage.
     */
    std::array<unsigned, 3> stage_array_sizes_{};

    /**
     * @brief Vertex count per mesh primitive, used by the NV flat index array.
     */
    unsigned mesh_primitive_width_ = 0;

    /**
     * @brief Arena-backed shapes awaiting a source-ordered stage layout declaration.
     */
    std::array<std::pmr::vector<IrArraySizes*>*, 3> stage_arrays_{};

    /**
     * @brief Number of scalar entries in the immutable resource table.
     */
    static constexpr std::size_t kResourceLimitCount = 85;

    /**
     * @brief Device values populated only when a caller configures an override.
     */
    std::array<int, kResourceLimitCount> resource_overrides_;

    /**
     * @brief Distinguishes explicit zero limits from the default resource values.
     */
    std::bitset<kResourceLimitCount> resource_overridden_;

    /**
     * @brief Shapes shared by references to stage built-in arrays.
     */
    std::array<IrArraySizes*, 16> builtin_arrays_{};

    /**
     * @brief Shared fixed dimensions for ray inputs with two or three elements.
     */
    std::array<IrArraySizes*, 2> ray_input_arrays_{};

    /**
     * @brief Legacy uniform array shapes grouped by texture coordinates, units and clip planes.
     */
    std::array<IrArraySizes*, 3> legacy_uniform_arrays_{};

    /**
     * @brief Types shared by references to the current stage's built-in interface blocks.
     */
    std::array<IrType*, static_cast<std::size_t>(BuiltinInterfaceKind::COUNT)>
        builtin_interfaces_{};

    /**
     * @brief Sparse next offsets for atomic bindings, allocated only for atomic uniforms.
     */
    std::pmr::vector<std::pair<unsigned, int>>* atomic_offsets_ = nullptr;

    /**
     * @brief Whether type declarations are being read inside a function scope.
     */
    bool function_scope_ = false;

    /**
     * @brief Whether this translation unit has an explicit precise qualifier to propagate.
     */
    bool has_precise_ = false;

    /**
     * @brief Implicit built-ins explicitly redeclared precise, allocated only when encountered.
     */
    std::pmr::vector<std::string_view>* precise_builtins_ = nullptr;

    /**
     * @brief Return type of the current function while parsing its statements.
     */
    const IrType* return_type_ = nullptr;

    /**
     * @brief Monotonic identity generator for declared value symbols.
     */
    long long next_symbol_ = 1;

    /**
     * @brief Number of entries in the built-in structure table.
     */
    static constexpr std::size_t kBuiltinStructCount = 10;

    /**
     * @brief Built-in structures materialized in the arena for the current shader.
     */
    std::array<IrType*, kBuiltinStructCount> builtin_structs_{};

    /**
     * @brief Resource-sized array shared by the compatibility-profile light uniforms.
     */
    IrArraySizes* light_array_ = nullptr;

    /**
     * @brief Structural recursion budget, separate from left-associative iteration.
     */
    std::size_t depth_ = 0;

    /**
     * @brief Enclosing iteration and switch depths for jump syntax.
     */
    unsigned loops_ = 0, switches_ = 0;

    /**
     * @brief Fixed hash heads; records themselves occupy reusable arena bytes.
     */
    std::array<ParserBinding*, 1024> bindings_{};

    /**
     * @brief Scope stack for undoing declarations without hash allocations.
     */
    ParserBinding* binding_top_ = nullptr;

    /**
     * @brief Current float and integer overrides, with none selecting the profile default.
     */
    std::array<IrPrecisionQualifier, 2> scalar_precisions_{};

    /**
     * @brief Active scalar precision overrides in lexical scope order.
     */
    ParserPrecisionDefault* scalar_precision_top_ = nullptr;

    /**
     * @brief Sampler precision overrides retained by the pinned frontend for the whole request.
     */
    ParserPrecisionDefault* sampler_precision_top_ = nullptr;

    /**
     * @brief Depth used to distinguish a redeclaration from a shadowing declaration.
     */
    unsigned scope_level_ = 0;

    /**
     * @brief End of the previous caller-supplied token for array range validation.
     */
    std::size_t raw_end_ = 0;
};

}

#endif
