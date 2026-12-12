/**
 * @file program-semantic-checker.cc
 * @brief Checks lowered shader expressions, function bindings and graphics stage interfaces.
 */

#include "program-semantic-checker.h"
#include "program.h"
#include "../ast/ir-nodes.h"
#include "../ast/ir-value-type.h"
#include <array>
#include <limits>
#include <memory_resource>
#include <unordered_map>
#include <vector>

namespace GLSL {

namespace {

using B     = IrBasicType;
using Code  = ProgramDiagnostic::Code;
using Error = std::optional<ProgramDiagnostic>;
using K     = Declaration::Kind;
using O     = IrOperatorKind;
using Q     = IrStorageQualifier;
using R     = IrChildRole;
using S     = IrSyntaxKind;
using Stage = IrShaderStage;

constexpr auto kNoFunction  = std::numeric_limits<std::size_t>::max();
constexpr auto kNoLocation  = 0xFFFu;
constexpr auto kNoComponent = 4u;

/**
 * @brief Borrows a nullable AST name as a comparable string view.
 * @param name Arena string, if present.
 * @return Name without a copy.
 */
std::string_view Name(const std::string* name) noexcept {
    return name == nullptr ? std::string_view{} : std::string_view(*name);
}

/**
 * @brief Retrieves an expression type from the concrete IR kind.
 * @param node Resolved semantic node, or null.
 * @return Borrowed type, or null for an untyped node.
 */
const IrType* TypeOf(const IrNode* node) noexcept {
    if (node == nullptr) {
        return nullptr;
    }

    switch (node->GetKind()) {
    case IrNodeKind::SYMBOL:
    case IrNodeKind::CONSTANT_UNION:
    case IrNodeKind::UNARY:
    case IrNodeKind::BINARY:
    case IrNodeKind::AGGREGATE:
    case IrNodeKind::SELECTION:
    case IrNodeKind::METHOD:         return &static_cast<const IrTyped*>(node)->type_;
    default:                         return nullptr;
    }
}

/**
 * @brief Compares separately allocated GLSL types across an interface boundary.
 * @param a First type.
 * @param b Second type.
 * @param skip_a Leading per-vertex array dimensions to ignore on the first side.
 * @param skip_b Leading per-vertex array dimensions to ignore on the second side.
 * @return True when the type names, array extents and component shapes agree.
 */
bool SameInterfaceType(
    const IrType& a,
    const IrType& b,
    std::size_t   skip_a = 0,
    std::size_t   skip_b = 0) noexcept {
    if (!IrSameValueElement(a, b)) {
        return false;
    }

    const auto size_a = a.array_sizes_ == nullptr ? 0 : a.array_sizes_->sizes_.size();
    const auto size_b = b.array_sizes_ == nullptr ? 0 : b.array_sizes_->sizes_.size();
    if (skip_a > size_a || skip_b > size_b || size_a - skip_a != size_b - skip_b) {
        return false;
    }

    for (std::size_t i = 0; i < size_a - skip_a; ++i) {
        const auto& x = a.array_sizes_->sizes_[i + skip_a];
        const auto& y = b.array_sizes_->sizes_[i + skip_b];
        if (x.size_ != y.size_ && (x.size_ != 0 && y.size_ != 0)) {
            return false;
        }
    }

    if (a.referent_type_ != b.referent_type_) {
        // A buffer reference is nominal. Comparing its pointee recursively could close a cycle.
        if (Name(a.type_name_).empty() || Name(a.type_name_) != Name(b.type_name_)) {
            return false;
        }
    }

    if (a.structure_ == b.structure_) {
        return true;
    }
    if (a.structure_ == nullptr || b.structure_ == nullptr ||
        Name(a.type_name_) != Name(b.type_name_) || a.structure_->size() != b.structure_->size()) {
        return false;
    }

    for (std::size_t i = 0; i < a.structure_->size(); ++i) {
        const auto* x = (*a.structure_)[i].type_;
        const auto* y = (*b.structure_)[i].type_;
        if (x == nullptr || y == nullptr || Name(x->field_name_) != Name(y->field_name_) ||
            !SameInterfaceType(*x, *y)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Finds the first formal parameter, treating a lone void as an empty list.
 * @param function Function declaration or definition.
 * @return First parameter entry, or null.
 */
const IrNode* FirstParameter(const IrAggregate& function) noexcept {
    for (auto* entry = function.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* child = entry->GetTarget();
        const auto* list  = child == nullptr ? nullptr : child->As<IrAggregate>();
        if (list != nullptr && list->syntax_ == S::PARAMETER_LIST) {
            const auto* parameter = list->GetChild();
            const auto* type      = parameter == nullptr ? nullptr : TypeOf(parameter->GetTarget());
            return type != nullptr && type->basic_type_ != B::EbtVoid ? parameter : nullptr;
        }
    }
    return nullptr;
}

/**
 * @brief Compares overload signatures, excluding the return type and storage qualifiers.
 * @param a First function with the same source name.
 * @param b Second function with the same source name.
 * @return True when both declarations denote the same overload.
 */
bool SameParameters(const IrAggregate& a, const IrAggregate& b) noexcept {
    auto* x = FirstParameter(a);
    auto* y = FirstParameter(b);
    while (x != nullptr && y != nullptr &&
           IrSameValueType(*TypeOf(x->GetTarget()), *TypeOf(y->GetTarget()))) {
        x = x->GetSibling();
        y = y->GetSibling();
    }
    return x == nullptr && y == nullptr;
}

/**
 * @brief Builds one owned diagnostic from logical and physical AST coordinates.
 * @param program Originating translation unit.
 * @param code Validation rule that failed.
 * @param node Offending node, or null for a program-wide failure.
 * @param message Diagnostic explanation.
 * @param name Optional offending name appended to the message.
 * @return Diagnostic independent of the AST owner's lifetime.
 */
ProgramDiagnostic Report(
    const Program&   program,
    Code             code,
    const IrNode*    node,
    std::string_view message,
    std::string_view name = {}) {
    ProgramDiagnostic error;
    error.code_    = code;
    error.stage_   = program.GetStage();
    error.message_ = message;
    error.file_    = program.GetSourceName();
    if (!name.empty()) {
        error.message_.append(" '").append(name).append("'");
    }
    if (node != nullptr) {
        const auto& location = node->location_;
        if (location.name_ != nullptr) {
            error.file_ = *location.name_;
        }
        error.source_index_ = location.string_;
        error.line_         = location.line_;
        error.column_       = location.column_;
        error.span_         = node->span_;
    }
    return error;
}

/**
 * @brief Checks whether a value is a scalar of the given base type.
 * @param type Borrowed expression type, if available.
 * @param basic Required scalar type.
 * @return True for an ordinary scalar of the required type.
 */
bool IsScalar(const IrType* type, B basic) noexcept {
    return type != nullptr && type->basic_type_ == basic && type->vector_size_ == 1 &&
           !type->vector1_ && type->matrix_cols_ == 0 && type->array_sizes_ == nullptr &&
           !type->coopmat_nv_ && !type->coopmat_khr_ && !type->coopvec_nv_ &&
           type->tensor_rank_arm_ == 0;
}

/**
 * @brief Recognizes ordinary scalar, vector and matrix arithmetic domains.
 * @param type Operand after implicit conversions.
 * @return True for built-in numeric and Boolean types without extension-specific shapes.
 */
bool Ordinary(const IrType& type) noexcept {
    return type.basic_type_ >= B::EbtFloat && type.basic_type_ <= B::EbtBool &&
           !type.coopmat_khr_ && !type.coopmat_nv_ && !type.coopvec_nv_ && !type.tensor_rank_arm_;
}

/**
 * @brief Recognizes integer components of any supported precision.
 * @param basic Component domain.
 * @return True for signed or unsigned integer types.
 */
bool Integer(B basic) noexcept {
    return basic >= B::EbtInt8 && basic <= B::EbtUint64;
}

/**
 * @brief Checks operands after overload resolution, before any backend can broadcast values.
 * @param op Resolved operator.
 * @param left Left expression type.
 * @param right Right expression type.
 * @return True when operand shapes agree or the operation has separate extension rules.
 */
bool Compatible(O op, const IrType& left, const IrType& right) noexcept {
    if (op == O::EOpLogicalAnd || op == O::EOpLogicalOr || op == O::EOpLogicalXor) {
        return IsScalar(&left, B::EbtBool) && IsScalar(&right, B::EbtBool);
    }
    const auto a = left.basic_type_;
    const auto b = right.basic_type_;
    if (op == O::EOpEqual || op == O::EOpNotEqual || op == O::EOpVectorEqual ||
        op == O::EOpVectorNotEqual) {
        return a != B::EbtVoid && b != B::EbtVoid &&
               (!Ordinary(left) || !Ordinary(right) || IrSameValueType(left, right));
    }
    if (op != O::EOpComma && (a == B::EbtVoid || b == B::EbtVoid)) {
        return false;
    }
    if (!Ordinary(left) || !Ordinary(right)) {
        return true;
    }
    const bool compound = op >= O::EOpAddAssign && op <= O::EOpRightShiftAssign;
    const bool ordered  = op >= O::EOpLessThan && op <= O::EOpGreaterThanEqual;
    if (!compound && !ordered && !(op >= O::EOpAdd && op <= O::EOpExclusiveOr) &&
        !(op >= O::EOpVectorTimesScalar && op <= O::EOpMatrixTimesScalar) &&
        op != O::EOpMatrixTimesMatrix) {
        return true;
    }
    if (left.array_sizes_ || right.array_sizes_ || a == B::EbtBool || b == B::EbtBool) {
        return false;
    }
    const bool scalarLeft  = IsScalar(&left, a);
    const bool scalarRight = IsScalar(&right, b);
    if (op == O::EOpLeftShift || op == O::EOpRightShift || op == O::EOpLeftShiftAssign ||
        op == O::EOpRightShiftAssign) {
        return Integer(a) && Integer(b) && (scalarRight || left.vector_size_ == right.vector_size_);
    }
    if (a != b) {
        return false;
    }
    if (ordered) {
        return scalarLeft && scalarRight;
    }
    if (((op >= O::EOpMod && op <= O::EOpExclusiveOr) ||
         (op >= O::EOpModAssign && op <= O::EOpRightShiftAssign)) &&
        !Integer(a)) {
        return false;
    }
    if (scalarRight || (scalarLeft && !compound)) {
        return true;
    }
    /*
     * Products contract the left column dimension with the right row dimension.
     * A compound assignment must also reproduce the shape on its left.
     */
    if (left.matrix_cols_ || right.matrix_cols_) {
        if (op == O::EOpMatrixTimesVector || op == O::EOpVectorTimesMatrix ||
            op == O::EOpMatrixTimesMatrix || op == O::EOpVectorTimesMatrixAssign ||
            op == O::EOpMatrixTimesMatrixAssign || op == O::EOpMul || op == O::EOpMulAssign) {
            const unsigned inner = left.matrix_cols_ ? left.matrix_cols_ : left.vector_size_;
            const unsigned rows  = right.matrix_cols_ ? right.matrix_rows_ : right.vector_size_;
            return inner == rows && (!compound || right.matrix_cols_ == inner);
        }
        return left.matrix_cols_ == right.matrix_cols_ && left.matrix_rows_ == right.matrix_rows_;
    }
    return left.vector_size_ == right.vector_size_;
}

/**
 * @brief Checks scalar splats, flattened components and nominal aggregate constructors.
 * @param target Resolved result type.
 * @param first First argument entry, excluding the type specifier.
 * @return True if the constructor consumes exactly the permitted arguments.
 */
bool ConstructorFits(const IrType& target, const IrNode* first) noexcept {
    if (!first) {
        return false;
    }
    if (target.array_sizes_) {
        const auto& dimensions = target.array_sizes_->sizes_;
        if (dimensions.empty() || !dimensions.front().size_ ||
            (dimensions.front().node_ &&
             dimensions.front().node_->type_.qualifier_.spec_constant_)) {
            return true;
        }
        unsigned count = 0;
        for (auto* entry = first; entry; entry = entry->GetSibling()) {
            const auto* source = TypeOf(entry->GetTarget());
            if (!source || !IrSameValueElement(*source, target) ||
                source->structure_ != target.structure_ ||
                source->referent_type_ != target.referent_type_) {
                return false;
            }
            const auto rank = source->array_sizes_ ? source->array_sizes_->sizes_.size() : 0;
            if (rank + 1 != dimensions.size()) {
                return false;
            }
            for (std::size_t i = 0; i < rank; ++i) {
                const auto size = dimensions[i + 1].size_;
                if (size && size != source->array_sizes_->sizes_[i].size_) {
                    return false;
                }
            }
            ++count;
        }
        return count == dimensions.front().size_;
    }
    if (target.basic_type_ == B::EbtStruct && target.structure_) {
        auto* argument = first;
        for (const auto& field : *target.structure_) {
            const auto* source = argument ? TypeOf(argument->GetTarget()) : nullptr;
            if (!source || !field.type_ || !IrSameValueType(*source, *field.type_)) {
                return false;
            }
            argument = argument->GetSibling();
        }
        return !argument;
    }
    if (!Ordinary(target)) {
        return true;
    }
    const auto required =
        target.matrix_cols_ ? target.matrix_rows_ * target.matrix_cols_ : target.vector_size_;
    unsigned supplied = 0;
    for (auto* entry = first; entry; entry = entry->GetSibling()) {
        const auto* source = TypeOf(entry->GetTarget());
        if (!source || source->array_sizes_ || supplied >= required) {
            return false;
        }
        if (!Ordinary(*source)) {
            return source->basic_type_ != B::EbtVoid && !source->structure_;
        }
        const bool only = first == entry && !entry->GetSibling();
        if (only && IsScalar(source, source->basic_type_)) {
            return true;
        }
        if (source->matrix_cols_ && target.matrix_cols_) {
            return only;
        }
        supplied += source->matrix_cols_ ? source->matrix_rows_ * source->matrix_cols_
                                         : source->vector_size_;
    }
    /*
     * The last vector argument may have unused trailing lanes.
     */
    return supplied >= required;
}

/**
 * @brief Checks component access without interpreting a specialization-dependent bound.
 * @param base Indexed expression type.
 * @param operand Subscript expression.
 * @return True for a valid dynamic index or an in-range constant.
 */
bool IndexFits(const IrType& base, const IrNode& operand) noexcept {
    const auto* type = TypeOf(&operand);
    if (!type || !Integer(type->basic_type_) || !IsScalar(type, type->basic_type_)) {
        return false;
    }
    unsigned extent = base.matrix_cols_ ? base.matrix_cols_ : base.vector_size_;
    if (base.array_sizes_ && !base.array_sizes_->sizes_.empty()) {
        const auto& dim = base.array_sizes_->sizes_.front();
        extent          = dim.node_ && dim.node_->type_.qualifier_.spec_constant_ ? 0 : dim.size_;
    } else if (base.coopmat_nv_ || base.coopmat_khr_ || base.coopvec_nv_ || base.tensor_rank_arm_) {
        return true;
    } else if (extent <= 1 && !base.vector1_) {
        return false;
    }
    const auto* constant = operand.As<IrConstantUnion>();
    if (constant && !type->qualifier_.spec_constant_ && constant->const_array_.Size() == 1) {
        const auto& value = constant->const_array_[0].GetValue();
        if (const auto* index = std::get_if<int>(&value)) {
            return *index >= 0 && (!extent || unsigned(*index) < extent);
        }
        if (const auto* index = std::get_if<unsigned>(&value)) {
            return !extent || *index < extent;
        }
    }
    return true;
}

/**
 * @brief Checks whether a vector swizzle selects each written lane at most once.
 * @param selector AST list of constant component indexes.
 * @return True when the swizzle selects distinct components.
 */
bool HasDistinctLanes(const IrNode* selector) noexcept {
    unsigned mask = 0;
    for (auto* entry = selector == nullptr ? nullptr : selector->GetChild(); entry != nullptr;
         entry       = entry->GetSibling()) {
        const auto* target = entry->GetTarget();
        const auto* lane   = target == nullptr ? nullptr : target->As<IrConstantUnion>();
        if (lane == nullptr || lane->const_array_.Size() != 1) {
            return false;
        }
        const auto* index = std::get_if<int>(&lane->const_array_[0].GetValue());
        if (index == nullptr || *index < 0 || *index >= 4 || (mask & (1u << *index)) != 0) {
            return false;
        }
        mask |= 1u << *index;
    }
    return true;
}

/**
 * @brief Follows lvalue accesses to the storage they modify.
 * @param node Target of a write or an output argument.
 * @return True for an addressable value whose qualifiers allow a write.
 */
bool IsWritable(const IrNode* node) noexcept {
    while (const auto* type = TypeOf(node)) {
        const auto& q = type->qualifier_;
        if (q.readonly_ || q.storage_ == Q::EvqConst || q.storage_ == Q::EvqConstReadOnly ||
            q.storage_ == Q::EvqUniform || q.storage_ == Q::EvqVaryingIn ||
            (q.built_in_ != IrBuiltInVariable::EbvNone && q.storage_ == Q::EvqIn)) {
            return false;
        }

        if (node->As<IrSymbol>() != nullptr) {
            return true;
        }
        if (const auto* method = node->As<IrMethod>(); method != nullptr) {
            node = method->GetChildTarget(R::OBJECT);
            continue;
        }

        const auto* access = node->As<IrBinary>();
        if (access == nullptr ||
            (access->op_ != O::EOpIndexDirect && access->op_ != O::EOpIndexIndirect &&
             access->op_ != O::EOpIndexDirectStruct && access->op_ != O::EOpVectorSwizzle &&
             access->op_ != O::EOpMatrixSwizzle)) {
            return false;
        }
        if (access->op_ == O::EOpVectorSwizzle &&
            !HasDistinctLanes(access->GetChildTarget(R::RIGHT))) {
            return false;
        }
        node             = access->GetChildTarget(R::LEFT);
        const auto* base = TypeOf(node);
        if (access->op_ == O::EOpIndexDirectStruct && base != nullptr &&
            base->basic_type_ == B::EbtReference && base->referent_type_ != nullptr) {
            return !base->referent_type_->qualifier_.readonly_;
        }
    }
    return false;
}

/**
 * @brief Checks the required geometry stage layouts on the linked translation unit.
 * @param root Translation unit including all standalone qualifier declarations.
 * @return True when both topologies and the maximum output vertex count are present.
 */
bool GeometryLayouts(const IrNode& root) noexcept {
    bool input       = false;
    bool output      = false;
    bool maximum     = false;
    bool passthrough = false;
    for (auto* entry = root.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* group = entry->GetTarget() ? entry->GetTarget()->As<IrAggregate>() : nullptr;
        if (!group) {
            continue;
        }
        passthrough |= group->type_.qualifier_.layout_passthrough_;
        if (group->syntax_ != S::QUALIFIER_DECLARATION) {
            continue;
        }
        const bool  out        = group->type_.qualifier_.storage_ == Q::EvqVaryingOut;
        const auto* qualifiers = group->GetChild();
        for (auto* attribute = qualifiers ? qualifiers->GetChild() : nullptr; attribute;
             attribute       = attribute->GetSibling()) {
            const auto* layout = attribute->As<IrAggregate>();
            if (!layout || layout->name_ != "layout") {
                continue;
            }
            for (auto* item = layout->GetChild(); item; item = item->GetSibling()) {
                if (const auto* symbol = item->As<IrSymbol>()) {
                    const auto& name = symbol->name_;
                    if (out) {
                        output |=
                            name == "points" || name == "line_strip" || name == "triangle_strip";
                    } else {
                        input |= name == "points" || name == "lines" || name == "triangles" ||
                                 name == "lines_adjacency" || name == "triangles_adjacency";
                    }
                } else if (out) {
                    const auto* left = item->GetChildTarget(R::LEFT);
                    const auto* name = left ? left->As<IrSymbol>() : nullptr;
                    maximum |= name && name->name_ == "max_vertices";
                }
            }
        }
    }
    return input && (passthrough || (output && maximum));
}

/**
 * @brief Validates the underlying storage class of an atomic memory argument.
 * @param node First builtin operand after overload resolution.
 * @return True for writable storage buffers, physical references or shared variables.
 */
bool AtomicStorage(const IrNode* node) noexcept {
    if (!IsWritable(node)) {
        return false;
    }
    while (node) {
        const auto* type = TypeOf(node);
        if (!type || type->qualifier_.writeonly_) {
            return false;
        }
        if (type->basic_type_ == B::EbtReference || type->qualifier_.storage_ == Q::EvqShared ||
            type->qualifier_.storage_ == Q::EvqBuffer) {
            return true;
        }
        node = node->GetChildTarget(R::LEFT);
    }
    return false;
}

/**
 * @brief Recognizes input and output arrays whose outer extent comes from the stage.
 * @param stage Shader stage declaring the interface.
 * @param q Qualifiers of the named input or output.
 * @return Number of stage-specific outer dimensions.
 */
std::size_t StageArrayRank(Stage stage, const IrQualifier& q) noexcept {
    if (q.patch_) {
        return 0;
    }

    if (q.storage_ == Q::EvqVaryingIn &&
        (stage == Stage::EShLangTessControl || stage == Stage::EShLangTessEvaluation ||
         stage == Stage::EShLangGeometry)) {
        return 1;
    }

    return q.storage_ == Q::EvqVaryingOut && stage == Stage::EShLangTessControl ? 1 : 0;
}

/**
 * @brief Encodes a declared interface location and its component as one lookup key.
 * @param qualifier Interface layout qualifiers.
 * @return Location and component key, with an omitted component treated as zero.
 */
unsigned InterfaceLocation(const IrQualifier& qualifier) noexcept {
    const auto component =
        qualifier.layout_component_ == kNoComponent ? 0 : qualifier.layout_component_;
    return qualifier.layout_location_ * kNoComponent + component;
}

/**
 * @brief Stores the canonical declaration and executable references of one function overload.
 */
struct FunctionRecord {
    /**
     * @brief Latest definition, or the first prototype while the body is absent.
     */
    Declaration declaration_;

    /**
     * @brief Half-open interval of calls and stage input reads in the executable body.
     */
    std::size_t first_ = 0;
    std::size_t end_   = 0;

    /**
     * @brief Marks call graph traversal progress for cycle detection.
     */
    enum class Visit {
        UNSEEN,
        ACTIVE,
        DONE,
    };
    Visit visit_ = Visit::UNSEEN;
};

/**
 * @brief Resumes scanning a function after exploring one of its callees.
 */
struct CallFrame {
    /**
     * @brief Index of the active function, or kNoFunction for global initializers.
     */
    std::size_t function_;

    /**
     * @brief Next event and the end of this function's event range.
     */
    std::size_t next_;
    std::size_t end_;
};

/**
 * @brief Validates one stage using an inline scratch arena with per-invocation lifetime.
 */
class CheckState {
public:

    /**
     * @brief Prepares state for one borrowed translation unit.
     * @param program Shader to inspect.
     * @param linking Whether to collect executable events for the linker.
     * @param preceding Previous graphics stage, when comparing adjacent stage interfaces.
     */
    CheckState(const Program& program, bool linking, const Program* preceding)
        : program_(program), preceding_(preceding), linking_(linking) {
    }

    /**
     * @brief Validates declarations and executable nodes before consulting the stage interface.
     * @return First error, if any.
     */
    Error Run() {
        const auto* root = program_.GetRoot();
        const auto* unit = root == nullptr ? nullptr : root->As<IrAggregate>();
        if (unit == nullptr || unit->syntax_ != S::TRANSLATION_UNIT) {
            return Report(
                program_, Code::INVALID_PROGRAM, root, "Expected a shader translation unit");
        }

        for (const auto declaration : program_) {
            const auto kind = declaration.GetKind();
            if (kind == K::VARIABLE || kind == K::INTERFACE_BLOCK) {
                if (auto error = CheckGlobal(declaration)) {
                    return error;
                }
            }
            if (kind == K::FUNCTION || kind == K::PROTOTYPE) {
                if (auto error = AddFunction(declaration)) {
                    return error;
                }
            } else if (kind == K::VARIABLE) {
                if (auto error = Walk(*declaration.GetNode(), nullptr)) {
                    return error;
                }
            }
        }

        const auto globals_end = events_.size();
        for (auto& function : functions_) {
            function.first_ = events_.size();
            if (const auto* body = function.declaration_.GetBody(); body != nullptr) {
                if (auto error = Walk(*body, function.declaration_.GetType())) {
                    return error;
                }
            }
            function.end_ = events_.size();
        }

        if (!linking_) {
            return {};
        }
        if (program_.GetStage() == Stage::EShLangGeometry && !GeometryLayouts(*root)) {
            return Report(
                program_,
                Code::INTERFACE_MISMATCH,
                root,
                "Missing geometry input, output or maximum vertex layout");
        }
        if (auto error = CheckEntryAndCalls(globals_end)) {
            return error;
        }
        return preceding_ == nullptr ? Error{} : CheckInterface(*preceding_);
    }

private:

    /**
     * @brief Checks explicit component ranges and client-specific resource contracts.
     * @param declaration Top-level variable or interface block.
     * @return First invalid binding, stage or overlapping location.
     */
    Error CheckGlobal(Declaration declaration) {
        const auto* symbol = declaration.GetSymbol();
        if (!symbol || symbol->name_.starts_with("gl_")) {
            return {};
        }
        const auto& type   = symbol->type_;
        const auto& q      = type.qualifier_;
        const bool  vulkan = program_.GetTarget() >= GLSL_TARGET_VULKAN_1_0;
        const bool  block  = type.basic_type_ == B::EbtBlock;
        if (q.layout_spec_constant_id_ != IrQualifier{}.layout_spec_constant_id_) {
            if (q.storage_ != Q::EvqConst || type.vector_size_ != 1 || type.array_sizes_ ||
                type.structure_ || type.matrix_cols_ ||
                std::find(spec_ids_.begin(), spec_ids_.end(), q.layout_spec_constant_id_) !=
                    spec_ids_.end()) {
                return Report(
                    program_,
                    Code::TYPE_MISMATCH,
                    symbol,
                    "Expected a scalar constant with a unique specialization ID");
            }
            spec_ids_.push_back(q.layout_spec_constant_id_);
        }
        if (q.layout_shader_record_ && (program_.GetStage() < Stage::EShLangRayGen ||
                                        program_.GetStage() > Stage::EShLangCallable)) {
            return Report(
                program_,
                Code::INTERFACE_MISMATCH,
                symbol,
                "Shader records require a ray tracing stage");
        }
        if (block && (q.storage_ == Q::EvqUniform || q.storage_ == Q::EvqBuffer) &&
            !q.layout_buffer_reference_ && !Name(type.type_name_).empty()) {
            const auto key = std::pair{q.storage_, Name(type.type_name_)};
            if (std::find(blocks_.begin(), blocks_.end(), key) != blocks_.end()) {
                return Report(
                    program_,
                    Code::INTERFACE_MISMATCH,
                    symbol,
                    "Duplicate block name in one interface");
            }
            blocks_.push_back(key);
        }
        if (vulkan && (q.storage_ == Q::EvqUniform || q.storage_ == Q::EvqBuffer) &&
            !q.layout_push_constant_ && !q.layout_shader_record_ && !q.layout_buffer_reference_ &&
            !q.layout_hit_object_shader_record_nv_) {
            if (!block && !IrContainsResource(type)) {
                return Report(
                    program_, Code::TYPE_MISMATCH, symbol, "Vulkan uniforms require a block");
            }
            if (type.basic_type_ != B::EbtStruct && !type.tensor_rank_arm_ &&
                q.layout_binding_ == IrQualifier{}.layout_binding_) {
                return Report(
                    program_,
                    Code::INTERFACE_MISMATCH,
                    symbol,
                    "Missing Vulkan descriptor binding");
            }
        }

        const auto stage = program_.GetStage();
        const bool input = q.storage_ == Q::EvqVaryingIn;
        if (!input && q.storage_ != Q::EvqVaryingOut) {
            return {};
        }
        if (type.basic_type_ == B::EbtBool) {
            return Report(
                program_, Code::INTERFACE_MISMATCH, symbol, "Boolean stage interface variable");
        }
        if ((q.flat_ || q.smooth_ || q.nopersp_) && ((input && stage == Stage::EShLangVertex) ||
                                                     (!input && stage == Stage::EShLangFragment))) {
            return Report(
                program_, Code::INTERFACE_MISMATCH, symbol, "Interpolation on a stage endpoint");
        }
        if (block && type.structure_ && q.layout_location_ == kNoLocation) {
            for (const auto& field : *type.structure_) {
                if (!field.type_ || field.type_->qualifier_.layout_location_ == kNoLocation) {
                    continue;
                }
                if (auto error = CheckSlot(symbol, *field.type_, input, true)) {
                    return error;
                }
            }
            return {};
        }
        if (q.layout_location_ == kNoLocation) {
            if (vulkan && !block) {
                return Report(
                    program_,
                    Code::INTERFACE_MISMATCH,
                    symbol,
                    "Missing Vulkan interface location");
            }
            return {};
        }
        return CheckSlot(symbol, type, input, false);
    }

    /**
     * @brief Reserves a location range shared by standalone variables and block members.
     * @param symbol Owning declaration for diagnostic locations and patch storage.
     * @param type Resolved variable or member type.
     * @param input Selects the input location space.
     * @param member True for a field whose own array dimensions all consume locations.
     * @return First invalid component or conflicting range.
     */
    Error CheckSlot(const IrSymbol* symbol, const IrType& type, bool input, bool member) {
        const auto& q     = type.qualifier_;
        const auto  stage = program_.GetStage();
        const auto  first = q.layout_component_ == kNoComponent ? 0u : q.layout_component_;
        const bool  wide  = type.basic_type_ == B::EbtDouble || type.basic_type_ == B::EbtInt64 ||
                          type.basic_type_ == B::EbtUint64;
        const unsigned lanes = wide ? 2 : 1;
        if (q.layout_component_ != kNoComponent &&
            (type.matrix_cols_ || type.structure_ || first % lanes ||
             first + lanes * type.vector_size_ > kNoComponent)) {
            return Report(
                program_, Code::INTERFACE_MISMATCH, symbol, "Invalid interface component range");
        }
        /*
         * A per-vertex array consumes only the locations of one vertex.
         * Dual-source fragment outputs have separate location spaces.
         */
        if (!Ordinary(type)) {
            return {};
        }
        unsigned count = type.matrix_cols_ ? type.matrix_cols_ : 1;
        if (type.array_sizes_) {
            bool perVertex =
                !member && !q.patch_ &&
                (q.pervertex_nv_ || q.pervertex_ext_ || stage == Stage::EShLangTessControl ||
                 (input &&
                  (stage == Stage::EShLangTessEvaluation || stage == Stage::EShLangGeometry)) ||
                 (!input && stage == Stage::EShLangMesh));
            bool perView = !member && q.per_view_nv_;
            for (const auto& dim : type.array_sizes_->sizes_) {
                if (perView) {
                    perView = false;
                    continue;
                }
                if (perVertex) {
                    perVertex = false;
                    continue;
                }
                if (!dim.size_ || dim.size_ > kNoLocation / count) {
                    return {};
                }
                count *= dim.size_;
            }
        }
        const unsigned space = unsigned(input) | ((q.layout_index_ == 1) << 1) |
                               (unsigned(q.patch_ || symbol->type_.qualifier_.patch_) << 2);
        const unsigned width = type.matrix_cols_ ? type.matrix_rows_ : type.vector_size_;
        if (!width || width > 4) {
            return {};
        }
        /*
         * OpenGL vertex attributes consume a single location per column.
         * Vulkan and interstage dvec3 use four components followed by two.
         * Keep alternating masks to avoid expanding arrays of wide columns.
         */
        const bool vertexAttribute =
            input && stage == Stage::EShLangVertex && program_.GetTarget() < GLSL_TARGET_VULKAN_1_0;
        const unsigned components = width * lanes;
        const bool     split      = components > kNoComponent && !vertexAttribute;
        const unsigned mask       = ((1u << std::min(components, kNoComponent)) - 1) << first;
        const unsigned alternate  = split ? ((1u << (components - kNoComponent)) - 1) : mask;
        const auto     start      = q.layout_location_;
        const auto     end        = start + count * (split ? 2 : 1);
        const unsigned even       = (start & 1) ? alternate : mask;
        const unsigned odd        = (start & 1) ? mask : alternate;
        for (const auto& slot : slots_) {
            const auto begin = std::max(start, slot[1]);
            const auto limit = std::min(end, slot[2]);
            if (space != slot[0] || begin >= limit) {
                continue;
            }
            const bool both = limit - begin > 1;
            if (((both || !(begin & 1)) && (slot[3] & even)) ||
                ((both || (begin & 1)) && (slot[4] & odd))) {
                return Report(
                    program_, Code::INTERFACE_MISMATCH, symbol, "Overlapping stage locations");
            }
        }
        slots_.push_back({space, start, end, even, odd});
        return {};
    }

    /**
     * @brief Finds the canonical overload for a definition, prototype or call binding.
     * @param function Declaration whose signature identifies the overload.
     * @return Index in functions_, or kNoFunction when unknown.
     */
    std::size_t FindOverload(const IrAggregate& function) const {
        const auto range = overloads_.equal_range(function.name_);
        for (auto it = range.first; it != range.second; ++it) {
            if (SameParameters(function, *functions_[it->second].declaration_.GetNode())) {
                return it->second;
            }
        }
        return kNoFunction;
    }

    /**
     * @brief Adds an overload and checks equivalent prototypes and duplicate bodies.
     * @param declaration Source-ordered function declaration.
     * @return Conflicting declaration error, if any.
     */
    Error AddFunction(Declaration declaration) {
        const auto* function = declaration.GetNode();
        const auto  index    = FindOverload(*function);
        if (index == kNoFunction) {
            overloads_.emplace(declaration.GetName(), functions_.size());
            functions_.push_back({declaration});
            return {};
        }

        auto&       canonical   = functions_[index].declaration_;
        const auto* earlier     = canonical.GetNode();
        bool        conflicting = !IrSameValueType(function->type_, earlier->type_);
        auto*       a           = FirstParameter(*function);
        auto*       b           = FirstParameter(*earlier);
        while (a != nullptr && b != nullptr) {
            conflicting |= TypeOf(a->GetTarget())->qualifier_.storage_ !=
                           TypeOf(b->GetTarget())->qualifier_.storage_;
            a = a->GetSibling();
            b = b->GetSibling();
        }
        if (conflicting) {
            return Report(
                program_,
                Code::CONFLICTING_FUNCTION_DECLARATION,
                function,
                "Conflicting return type or parameter qualifier for",
                function->name_);
        }

        if (declaration.GetKind() == K::FUNCTION) {
            if (canonical.GetKind() == K::FUNCTION) {
                return Report(
                    program_,
                    Code::DUPLICATE_FUNCTION_DEFINITION,
                    function,
                    "Multiple definitions of",
                    function->name_);
            }
            canonical = declaration;
        }
        return {};
    }

    /**
     * @brief Validates operands before the expressions that use them without recursive calls.
     * @param root Function body or variable declarator.
     * @param return_type Function return type, or null for global initializers.
     * @return First error found in the subtree, if any.
     */
    Error Walk(const IrNode& root, const IrType* return_type) {
        pending_.clear();
        const IrNode* entry   = &root;
        bool          descend = true;
        while (entry != nullptr || !pending_.empty()) {
            if (entry == nullptr) {
                entry = pending_.back();
                pending_.pop_back();
                descend = false;
            }

            if (const auto* node = entry->GetTarget(); node != nullptr) {
                const auto* child = descend ? FirstExecutableChild(*node) : nullptr;
                if (child != nullptr) {
                    pending_.push_back(entry);
                    entry = child;
                    continue;
                }
                if (auto error = Inspect(*node, return_type)) {
                    return error;
                }
            }
            entry   = entry == &root ? nullptr : entry->GetSibling();
            descend = true;
        }
        return {};
    }

    /**
     * @brief Finds syntax children that contain executable expressions or statements.
     * @param node Already inspected AST node.
     * @return First child entry included in validation.
     */
    static const IrNode* FirstExecutableChild(const IrNode& node) noexcept {
        const auto* entry     = node.GetChild();
        const auto* aggregate = node.As<IrAggregate>();
        if (aggregate == nullptr) {
            return entry;
        }

        switch (aggregate->syntax_) {
        case S::TYPE_SPECIFIER:
        case S::TYPE_PARAMETERS:
        case S::PRECISION_DECLARATION:
        case S::QUALIFIER_DECLARATION:
        case S::FUNCTION_DECLARATION:
        case S::INTERFACE_BLOCK:
        case S::DIRECTIVE:
        case S::ATTRIBUTE:             return nullptr;
        case S::CONSTRUCTOR:
        case S::CALL:
        case S::DECLARATOR:            return entry == nullptr ? nullptr : entry->GetSibling();
        default:                       return entry;
        }
    }

    /**
     * @brief Checks expression and declaration rules represented by an executable AST node.
     * @param node Resolved node from the traversal.
     * @param return_type Enclosing function's return type, or null outside a function.
     * @return Node-specific error, if any.
     */
    Error Inspect(const IrNode& node, const IrType* return_type) {
        if (const auto* symbol = node.As<IrSymbol>(); symbol != nullptr) {
            if (symbol->id_ == 0 && symbol->type_.basic_type_ == B::EbtVoid) {
                return Report(
                    program_, Code::UNKNOWN_SYMBOL, symbol, "Undeclared identifier", symbol->name_);
            }
            if (linking_ && program_.GetStage() == Stage::EShLangFragment) {
                if (symbol->name_ == "gl_FragColor") {
                    fragment_outputs_ |= 1;
                } else if (symbol->name_ == "gl_FragData") {
                    fragment_outputs_ |= 2;
                } else if (
                    symbol->type_.qualifier_.storage_ == Q::EvqVaryingOut &&
                    !symbol->name_.starts_with("gl_")) {
                    fragment_outputs_ |= 4;
                }
                if ((fragment_outputs_ & (fragment_outputs_ - 1)) != 0) {
                    return Report(
                        program_,
                        Code::INTERFACE_MISMATCH,
                        symbol,
                        "Conflicting fragment color outputs");
                }
            }
            if (preceding_ != nullptr && symbol->type_.qualifier_.storage_ == Q::EvqVaryingIn &&
                symbol->type_.qualifier_.built_in_ == IrBuiltInVariable::EbvNone &&
                symbol->name_.compare(0, 3, "gl_") != 0) {
                events_.push_back(symbol);
            }
        } else if (const auto* aggregate = node.As<IrAggregate>(); aggregate != nullptr) {
            return InspectAggregate(*aggregate);
        } else if (const auto* binary = node.As<IrBinary>(); binary != nullptr) {
            const auto* left  = node.GetChildTarget(R::LEFT);
            const auto* right = node.GetChildTarget(R::RIGHT);
            if (binary->op_ >= O::EOpAssign && binary->op_ <= O::EOpRightShiftAssign) {
                if (!IsWritable(left)) {
                    return Report(
                        program_, Code::NOT_WRITABLE, left, "Assignment target is not writable");
                }
                if (binary->op_ == O::EOpAssign) {
                    return CheckValue(
                        TypeOf(left), right, "Assignment value has an incompatible type");
                }
            }
            const auto* a = TypeOf(left);
            const auto* b = TypeOf(right);
            if (a && right &&
                (binary->op_ == O::EOpIndexDirect || binary->op_ == O::EOpIndexIndirect) &&
                !IndexFits(*a, *right)) {
                return Report(
                    program_,
                    Code::TYPE_MISMATCH,
                    &node,
                    "Invalid index or out-of-range subscript");
            }
            if (a && b && !Compatible(binary->op_, *a, *b)) {
                return Report(program_, Code::TYPE_MISMATCH, &node, "Incompatible binary operands");
            }
        } else if (const auto* unary = node.As<IrUnary>(); unary != nullptr) {
            const auto* input = TypeOf(node.GetChildTarget(R::OPERAND));
            if (input &&
                ((unary->op_ == O::EOpLogicalNot && !IsScalar(input, B::EbtBool)) ||
                 (unary->op_ == O::EOpBitwiseNot && !Integer(input->basic_type_)) ||
                 (unary->op_ == O::EOpNegative && (input->basic_type_ == B::EbtBool ||
                                                   input->structure_ || input->array_sizes_)))) {
                return Report(program_, Code::TYPE_MISMATCH, &node, "Invalid unary operand");
            }
            if (unary->op_ >= O::EOpPostIncrement && unary->op_ <= O::EOpPreDecrement) {
                const auto* operand = node.GetChildTarget(R::OPERAND);
                if (!IsWritable(operand)) {
                    return Report(
                        program_,
                        Code::NOT_WRITABLE,
                        operand,
                        "Increment or decrement requires a writable operand");
                }
            }
        } else if (
            node.As<IrSelection>() != nullptr || node.As<IrLoop>() != nullptr ||
            node.As<IrSwitch>() != nullptr) {
            const auto* test = node.GetChildTarget(R::CONDITION);
            if (test != nullptr) {
                const auto* type      = TypeOf(test);
                const bool  is_switch = node.As<IrSwitch>() != nullptr;
                if (!(is_switch ? IsScalar(type, B::EbtInt) || IsScalar(type, B::EbtUint)
                                : IsScalar(type, B::EbtBool))) {
                    return Report(
                        program_,
                        Code::TYPE_MISMATCH,
                        test,
                        is_switch ? "Switch selector must be a scalar int or uint"
                                  : "Condition must be a scalar bool");
                }
            }
        } else if (const auto* flow = node.As<IrBranch>();
                   flow &&
                   (flow->flow_op_ == O::EOpKill || flow->flow_op_ == O::EOpTerminateInvocation) &&
                   program_.GetStage() != Stage::EShLangFragment) {
            return Report(
                program_,
                Code::INVALID_STAGE_SET,
                &node,
                "Fragment termination outside a fragment shader");
        } else if (const auto* branch = node.As<IrBranch>(); branch != nullptr &&
                                                             branch->flow_op_ == O::EOpReturn &&
                                                             return_type != nullptr) {
            const auto* value = node.GetChildTarget(R::EXPRESSION);
            if (value != nullptr && return_type->basic_type_ != B::EbtVoid) {
                return CheckValue(return_type, value, "Return value has an incompatible type");
            }
            if ((value == nullptr) != (return_type->basic_type_ == B::EbtVoid)) {
                return Report(
                    program_,
                    Code::TYPE_MISMATCH,
                    &node,
                    "Return does not match the function type");
            }
        }
        return {};
    }

    /**
     * @brief Checks an expression after the parser has inserted permitted implicit conversions.
     * @param expected Destination type, if available.
     * @param value Assigned, initialized or returned value.
     * @param message Diagnostic to use when the types disagree.
     * @return Type error, if any.
     */
    Error CheckValue(const IrType* expected, const IrNode* value, std::string_view message) const {
        const auto* actual = TypeOf(value);
        if (actual == nullptr || expected == nullptr || IrSameValueType(*expected, *actual)) {
            return {};
        }
        if (actual->basic_type_ == B::EbtVoid) {
            const auto* symbol = value->As<IrSymbol>();
            const auto* call   = value->As<IrAggregate>();
            if ((symbol != nullptr && symbol->id_ == 0) ||
                (call != nullptr && call->op_ == O::EOpFunctionCall &&
                 call->resolved_function_ == nullptr)) {
                // The expression traversal reports the missing binding with its source name.
                return {};
            }
        }
        return Report(program_, Code::TYPE_MISMATCH, value, message);
    }

    /**
     * @brief Checks initializers and calls while keeping syntax-only names outside traversal.
     * @param node Aggregate from an executable subtree.
     * @return First error associated with the aggregate, if any.
     */
    Error InspectAggregate(const IrAggregate& node) {
        if ((node.syntax_ == S::CONSTRUCTOR || node.syntax_ == S::INITIALIZER_LIST ||
             node.syntax_ == S::IMPLICIT_CONSTRUCTOR) &&
            !ConstructorFits(node.type_, FirstExecutableChild(node))) {
            return Report(program_, Code::TYPE_MISMATCH, &node, "Invalid constructor arguments");
        }
        if (node.syntax_ == S::DECLARATOR) {
            const auto* symbol = node.GetChild();
            const auto* last   = symbol;
            while (last != nullptr && last->GetSibling() != nullptr) {
                last = last->GetSibling();
            }
            if (last != nullptr && last != symbol) {
                const auto* value = last->GetTarget();
                const auto* part  = value == nullptr ? nullptr : value->As<IrAggregate>();
                if (part == nullptr || part->syntax_ != S::ARRAY_DIMENSION) {
                    return CheckValue(
                        TypeOf(symbol->GetTarget()), value, "Initializer has an incompatible type");
                }
            }
        } else if (node.syntax_ == S::CALL) {
            if (node.op_ == O::EOpFunctionCall && node.resolved_function_ == nullptr) {
                return Report(
                    program_, Code::UNRESOLVED_CALL, &node, "No matching function for", node.name_);
            }
            auto* argument = FirstExecutableChild(node);
            if (node.resolved_function_ != nullptr && node.op_ == O::EOpFunctionCall) {
                if (linking_) {
                    events_.push_back(&node);
                }
                auto* parameter = FirstParameter(*node.resolved_function_);
                while (parameter != nullptr && argument != nullptr) {
                    const auto* type = TypeOf(parameter->GetTarget());
                    if (auto error = CheckValue(
                            type, argument->GetTarget(), "Argument has an incompatible type")) {
                        return error;
                    }
                    if ((type->qualifier_.storage_ == Q::EvqOut ||
                         type->qualifier_.storage_ == Q::EvqInOut) &&
                        !IsWritable(argument->GetTarget())) {
                        return Report(
                            program_,
                            Code::NOT_WRITABLE,
                            argument->GetTarget(),
                            "Output argument requires a writable value in",
                            node.name_);
                    }
                    parameter = parameter->GetSibling();
                    argument  = argument->GetSibling();
                }
                if (parameter != nullptr || argument != nullptr) {
                    return Report(
                        program_,
                        Code::UNRESOLVED_CALL,
                        &node,
                        "Argument count does not match the selected function",
                        node.name_);
                }
            } else if (node.op_ >= O::EOpAtomicAdd && node.op_ <= O::EOpAtomicCompSwap) {
                if (!argument || !AtomicStorage(argument->GetTarget())) {
                    return Report(
                        program_,
                        Code::NOT_WRITABLE,
                        &node,
                        "Atomic operation requires writable buffer or shared storage");
                }
            } else if (node.builtin_output_argument_ != IrAggregate::NO_BUILTIN_OUTPUT) {
                for (unsigned i = 0; argument != nullptr && i < node.builtin_output_argument_;
                     ++i) {
                    argument = argument->GetSibling();
                }
                if (argument != nullptr && !IsWritable(argument->GetTarget())) {
                    return Report(
                        program_,
                        Code::NOT_WRITABLE,
                        argument->GetTarget(),
                        "Output argument requires a writable value in",
                        node.name_);
                }
            }
        }
        return {};
    }

    /**
     * @brief Checks main and follows live calls before searching dead functions for cycles.
     * @param globals_end End of the executable global initializer events.
     * @return Entry point, missing body or recursion error, if any.
     */
    Error CheckEntryAndCalls(std::size_t globals_end) {
        std::size_t main = kNoFunction;
        for (std::size_t i = 0; i < functions_.size(); ++i) {
            const auto  declaration = functions_[i].declaration_;
            const auto* node        = declaration.GetNode();
            if (declaration.GetName() != "main") {
                continue;
            }
            if (!IsScalar(declaration.GetType(), B::EbtVoid) || FirstParameter(*node) != nullptr) {
                return Report(
                    program_, Code::INVALID_ENTRY_POINT, node, "Entry point must be void main()");
            }
            if (declaration.GetKind() == K::FUNCTION) {
                main = i;
            }
        }

        if (main == kNoFunction) {
            return Report(
                program_, Code::INVALID_ENTRY_POINT, nullptr, "Missing definition of void main()");
        }

        call_stack_.push_back({kNoFunction, 0, globals_end});
        if (auto error = TraceCalls(true)) {
            return error;
        }

        if (functions_[main].visit_ == FunctionRecord::Visit::UNSEEN) {
            PushFunction(main);
            if (auto error = TraceCalls(true)) {
                return error;
            }
        }

        for (std::size_t i = 0; i < functions_.size(); ++i) {
            if (functions_[i].visit_ == FunctionRecord::Visit::UNSEEN &&
                functions_[i].declaration_.GetKind() == K::FUNCTION) {
                PushFunction(i);
                if (auto error = TraceCalls(false)) {
                    return error;
                }
            }
        }
        return {};
    }

    /**
     * @brief Starts visiting a function whose definition is present.
     * @param index Index of the function overload.
     */
    void PushFunction(std::size_t index) {
        auto& function  = functions_[index];
        function.visit_ = FunctionRecord::Visit::ACTIVE;
        call_stack_.push_back({index, function.first_, function.end_});
    }

    /**
     * @brief Visits each reachable body once and detects back edges on the active path.
     * @param live Whether this traversal started at the entry point or a global initializer.
     * @return First call graph error, if any.
     */
    Error TraceCalls(bool live) {
        using Visit = FunctionRecord::Visit;
        while (!call_stack_.empty()) {
            auto& frame = call_stack_.back();
            if (frame.next_ == frame.end_) {
                if (frame.function_ != kNoFunction) {
                    functions_[frame.function_].visit_ = Visit::DONE;
                }
                call_stack_.pop_back();
                continue;
            }

            const auto* event = events_[frame.next_++];
            if (const auto* use = event->As<IrSymbol>(); use != nullptr) {
                if (live && use->type_.qualifier_.built_in_ == IrBuiltInVariable::EbvNone) {
                    live_inputs_.try_emplace(use->id_, use);
                }
                continue;
            }

            const auto* call  = event->As<IrAggregate>();
            const auto  index = FindOverload(*call->resolved_function_);
            if (index == kNoFunction || functions_[index].declaration_.GetKind() != K::FUNCTION) {
                if (live) {
                    return Report(
                        program_,
                        Code::MISSING_FUNCTION_DEFINITION,
                        call,
                        "No definition for called function",
                        call->name_);
                }
            } else if (functions_[index].visit_ == Visit::ACTIVE) {
                return Report(
                    program_, Code::RECURSIVE_CALL, call, "Recursive call reaches", call->name_);
            } else if (functions_[index].visit_ == Visit::UNSEEN) {
                PushFunction(index);
            }
        }
        return {};
    }

    /**
     * @brief Validates declared types and checks that live inputs have a producer.
     * @param preceding Shader that feeds this stage.
     * @return First interface error, if any.
     */
    Error CheckInterface(const Program& preceding) {
        std::pmr::unordered_map<std::string_view, const IrType*> names(&scratch_);
        std::pmr::unordered_map<unsigned, const IrType*>         locations(&scratch_);
        for (const auto declaration : preceding) {
            const auto* output = declaration.GetSymbol();
            if (output != nullptr && output->type_.qualifier_.storage_ == Q::EvqVaryingOut &&
                declaration.GetName().substr(0, 3) != "gl_") {
                const auto& type = output->type_;
                names.try_emplace(declaration.GetName(), &type);
                if (type.qualifier_.layout_location_ != kNoLocation) {
                    locations.try_emplace(InterfaceLocation(type.qualifier_), &type);
                }
            }
        }

        for (const auto declaration : program_) {
            const auto* input = declaration.GetSymbol();
            if (input == nullptr || input->type_.qualifier_.storage_ != Q::EvqVaryingIn ||
                declaration.GetName().substr(0, 3) == "gl_") {
                continue;
            }

            const auto&   in     = input->type_;
            const auto&   iq     = in.qualifier_;
            const IrType* output = nullptr;
            if (iq.layout_location_ != kNoLocation) {
                if (const auto found = locations.find(InterfaceLocation(iq));
                    found != locations.end()) {
                    output = found->second;
                }
            }
            if (output == nullptr) {
                const auto named = names.find(declaration.GetName());
                if (named != names.end() &&
                    (iq.layout_location_ == kNoLocation ||
                     named->second->qualifier_.layout_location_ == kNoLocation)) {
                    output = named->second;
                }
            }

            if (output != nullptr) {
                const auto& oq = output->qualifier_;
                if (!SameInterfaceType(
                        *output,
                        in,
                        StageArrayRank(preceding.GetStage(), oq),
                        StageArrayRank(program_.GetStage(), iq)) ||
                    iq.patch_ != oq.patch_) {
                    return Report(
                        program_,
                        Code::INTERFACE_MISMATCH,
                        input,
                        "Stage input has a different type or patch qualifier from output",
                        declaration.GetName());
                }
            } else if (const auto use = live_inputs_.find(input->id_); use != live_inputs_.end()) {
                return Report(
                    program_,
                    Code::MISSING_STAGE_OUTPUT,
                    use->second,
                    "Previous stage does not provide input",
                    declaration.GetName());
            }
        }
        return {};
    }

    /**
     * @brief Stage being validated.
     */
    const Program& program_;

    /**
     * @brief Stage that provides inputs to this unit, if linked across a stage boundary.
     */
    const Program* preceding_;

    /**
     * @brief Enables collection of call and input-use events.
     */
    bool linking_;

    /**
     * @brief Small shaders fit in local storage, with larger allocations reclaimed on return.
     */
    alignas(std::max_align_t) std::byte buffer_[4096];
    std::pmr::monotonic_buffer_resource scratch_{buffer_, sizeof(buffer_)};

    /**
     * @brief Declared specialization identifiers in the current stage.
     */
    std::pmr::vector<unsigned> spec_ids_{&scratch_};

    /**
     * @brief User block names partitioned by the storage interface.
     */
    std::pmr::vector<std::pair<Q, std::string_view>> blocks_{&scratch_};

    /**
     * @brief Tracks use of legacy color, legacy data and user fragment outputs.
     */
    unsigned fragment_outputs_ = 0;

    /**
     * @brief Interface space, first location, exclusive end and even/odd masks.
     */
    std::pmr::vector<std::array<unsigned, 5>> slots_{&scratch_};

    /**
     * @brief Overloads indexed by source spelling, with canonical records in source order.
     */
    std::pmr::unordered_multimap<std::string_view, std::size_t> overloads_{&scratch_};
    std::pmr::vector<FunctionRecord>                            functions_{&scratch_};

    /**
     * @brief Iterative AST traversal state, reused between function bodies.
     */
    std::pmr::vector<const IrNode*> pending_{&scratch_};

    /**
     * @brief Executable calls and interface references, grouped in traversal order by body.
     */
    std::pmr::vector<const IrNode*> events_{&scratch_};

    /**
     * @brief Iterative call graph stack and first live read of each input.
     */
    std::pmr::vector<CallFrame>                         call_stack_{&scratch_};
    std::pmr::unordered_map<long long, const IrSymbol*> live_inputs_{&scratch_};
};

}

/**
 * @brief Runs semantic validation without linking the shader.
 * @param program Shader AST to inspect.
 * @return First semantic diagnostic, if any.
 */
Error ProgramSemanticChecker::CheckSemantics(const Program& program) {
    return CheckState(program, false, nullptr).Run();
}

/**
 * @brief Runs semantic and link checks in pipeline stage order.
 * @param programs Borrowed array with one parsed translation unit per stage.
 * @param count Number of program views.
 * @return First error, if any.
 */
Error ProgramSemanticChecker::CheckLink(const Program* programs, std::size_t count) {
    constexpr auto stage_count = static_cast<std::size_t>(Stage::EShLangCount);
    if (programs == nullptr || count == 0 || count > stage_count) {
        return Report(
            {}, Code::INVALID_STAGE_SET, nullptr, "Expected a nonempty set of shader stages");
    }

    std::array<const Program*, stage_count> stages = {};
    for (std::size_t i = 0; i < count; ++i) {
        const auto stage = static_cast<std::size_t>(programs[i].GetStage());
        if (stage >= stage_count || stages[stage] != nullptr) {
            return Report(
                programs[i],
                Code::INVALID_STAGE_SET,
                nullptr,
                "Linking requires distinct, known shader stages");
        }
        if (count > 1 && programs[i].GetStage() > Stage::EShLangFragment) {
            return Report(
                programs[i],
                Code::INVALID_STAGE_SET,
                nullptr,
                "Multi-stage validation requires a vertex, tessellation, geometry or fragment "
                "pipeline");
        }
        stages[stage] = &programs[i];
    }

    const Program* preceding = nullptr;
    for (const auto* program : stages) {
        if (program != nullptr) {
            if (auto error = CheckState(*program, true, preceding).Run()) {
                return error;
            }
            preceding = program;
        }
    }
    return {};
}

}
