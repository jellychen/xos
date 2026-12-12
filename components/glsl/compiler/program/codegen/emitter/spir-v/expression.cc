/**
 * @file expression.cc
 * @brief Evaluates typed AST expressions in source order with explicit value and address semantics.
 */

#include "expression.h"
#include "../../literals.h"
#include "operations.h"
#include "variables.h"

#include <algorithm>
#include <array>

namespace XOS::Glsl::Detail {

/**
 * @brief Stores a computed aggregate once so dynamic indexing can address it.
 * @param module Translation state.
 * @param node Non-addressable matrix, structure or array.
 * @return Function-local pointer ID.
 */
static Word Materialize(Module& module, const IrNode& node) {
    const Word type      = TypeId(module, Type(node), node);
    const Word temporary = module.next_++;
    Emit(
        module.locals_,
        kOpVariable,
        {Declare(module, kOpTypePointer, {kStorageFunction, type}), temporary, kStorageFunction});
    Emit(module.body_, kOpStore, {temporary, Expression(module, node)});
    return temporary;
}

/**
 * @brief Resolves a writable base followed by any number of indices.
 * @param module Translation state.
 * @param node Symbol or index operation.
 * @param operands Accumulated access chain operands.
 * @return Storage class inherited from the base.
 * @throws Codegen::Diagnostic If the target has no address.
 */
static Word Path(Module& module, const IrNode& node, Words& operands) {
    if (const auto* symbol = node.As<IrSymbol>()) {
        const auto address = Lookup(module, *symbol);
        if (address.storage_ == kDirectValue) {
            Reject(node, Message::kAddressableValue);
        }
        operands.push_back(address.id_);
        return address.storage_;
    }
    const auto* binary = node.As<IrBinary>();
    if (!binary || (binary->op_ != Op::EOpIndexDirect && binary->op_ != Op::EOpIndexIndirect &&
                    binary->op_ != Op::EOpIndexDirectStruct)) {
        if (Type(node).array_sizes_ || Type(node).structure_ || Type(node).matrix_cols_) {
            operands.push_back(Materialize(module, node));
            return kStorageFunction;
        }
        Reject(node, Message::kAddressableValue);
    }

    /*
     * Evaluate the entire access path once before a compound assignment.
     */
    const auto& base = Child(node, Role::LEFT);
    if (binary->op_ == Op::EOpIndexDirectStruct && Type(base).basic_type_ == Basic::EbtBlock &&
        Index(Child(node, Role::RIGHT)) != 0) {
        const IrNode* root = &base;
        while (root->As<IrBinary>()) {
            root = &Child(*root, Role::LEFT);
        }
        const auto* symbol = root->As<IrSymbol>();
        if (symbol && (symbol->name_ == Text::kGlIn || symbol->name_ == Text::kGlOut)) {
            Reject(node, Message::kPerVertexMember);
        }
    }
    const Word storage = Path(module, base, operands);
    operands.push_back(Expression(module, Child(node, Role::RIGHT)));
    return storage;
}

/**
 * @brief Produces a single pointer to an lvalue.
 * @param module Translation state.
 * @param node Writable expression.
 * @return Pointer ID.
 */
static Word Pointer(Module& module, const IrNode& node) {
    if (const auto* symbol = node.As<IrSymbol>()) {
        const auto address = Lookup(module, *symbol);
        if (address.storage_ == kDirectValue) {
            Reject(node, Message::kAddressableValue);
        }
        return address.id_;
    }

    /*
     * Flatten the chain to avoid taking a pointer to an intermediate runtime array.
     */
    if (Type(node).array_sizes_ && node.As<IrBinary>() &&
        Type(Child(node, Role::LEFT)).basic_type_ == Basic::EbtBlock) {
        Reject(node, Message::kArrayValue);
    }
    Words      operands{module.arena_};
    const Word storage = Path(module, node, operands);
    const Word pointer =
        Declare(module, kOpTypePointer, {storage, TypeId(module, Type(node), node)});
    return Result(module, kOpAccessChain, pointer, operands);
}

/**
 * @brief Identifies a chain rooted at a uniform or shader storage block.
 * @param node Resolved member or array expression.
 * @return True if any composite pointer must preserve block decorations.
 */
static bool InBlock(const IrNode& node) {
    const auto* current = &node;
    while (const auto* access = current->As<IrBinary>()) {
        if (access->op_ != Op::EOpIndexDirectStruct && access->op_ != Op::EOpIndexDirect &&
            access->op_ != Op::EOpIndexIndirect) {
            return false;
        }
        current = &Child(*current, Role::LEFT);
    }
    const auto& type = Type(*current);
    return type.basic_type_ == Basic::EbtBlock && (type.qualifier_.storage_ == Storage::EvqBuffer ||
                                                   type.qualifier_.storage_ == Storage::EvqUniform);
}

/**
 * @brief Transfers a composite between decorated storage and a plain SSA value.
 * @param module Translation state.
 * @param node Source expression for diagnostics.
 * @param type Aggregate before consuming any dimensions.
 * @param level Number of array dimensions consumed within this field.
 * @param path Evaluated base and indexes, extended in place for each child.
 * @param id Plain result type shared by all elements at this depth.
 * @param storage Storage class of the original pointer.
 * @param value Value to store or zero for a load.
 * @param remaining Bounds the size of a single expanded transfer.
 * @return Plain value, preserving the result of an assignment expression.
 */
static Word Transfer(
    Module&       module,
    const IrNode& node,
    const IrType& type,
    unsigned      level,
    Words&        path,
    Word          id,
    Word          storage,
    Word          value,
    unsigned&     remaining) {
    const bool array = type.array_sizes_ && level < type.array_sizes_->sizes_.size();
    if (!array && !type.structure_) {
        const Word pointer = Declare(module, kOpTypePointer, {storage, id});
        const Word address = Result(module, kOpAccessChain, pointer, path);
        if (!value) {
            return Value(module, kOpLoad, id, {address});
        }
        Emit(module.body_, kOpStore, {address, value});
        return value;
    }
    const Word count =
        array ? type.array_sizes_->sizes_[level].size_ : Word(type.structure_->size());
    if (!count || count > remaining) {
        Reject(node, Message::kArrayValue);
    }
    remaining -= count;
    Words parts{module.arena_};
    if (!value) {
        parts.reserve(count);
    }
    // Resolve the element type once even for large arrays of nested structures.
    const Word element = array ? TypeId(module, type, node, level + 1) : 0;
    for (Word i = 0; i < count; ++i) {
        const auto&    field = array ? type : *(*type.structure_)[i].type_;
        const unsigned inner = array ? level + 1 : 0;
        path.push_back(Literal(module, Basic::EbtUint, i, node));
        const Word child = array ? element : TypeId(module, field, node);
        const Word item  = value ? Value(module, kOpCompositeExtract, child, {value, i}) : 0;
        const Word result =
            Transfer(module, node, field, inner, path, child, storage, item, remaining);
        path.pop_back();
        if (!value) {
            parts.push_back(result);
        }
    }
    return value ? value : Result(module, kOpCompositeConstruct, id, parts);
}

/**
 * @brief Evaluates address indexes once before the optional assignment operand.
 * @param module Translation state.
 * @param node Complete block-backed array or structure.
 * @param source Right operand, or null for a read.
 * @return Undecorated logical value.
 */
static Word BlockValue(Module& module, const IrNode& node, const IrNode* source) {
    Words      path{module.arena_};
    const Word storage   = Path(module, node, path);
    const Word value     = source ? Expression(module, *source) : 0;
    unsigned   remaining = 4096;
    return Transfer(
        module,
        node,
        Type(node),
        0,
        path,
        TypeId(module, Type(node), node),
        storage,
        value,
        remaining);
}

/**
 * @brief Emits an integer read-modify-write with GLSL's default memory semantics.
 * @param module Translation state.
 * @param call Two-operand atomic operation or three-operand compare and exchange.
 * @param first First argument, which must denote a storage or workgroup scalar.
 * @return Original value at the addressed location.
 */
static Word Atomic(Module& module, const IrAggregate& call, const IrNode* first) {
    if (!first || !first->GetTarget() || !first->GetSibling() ||
        !first->GetSibling()->GetTarget()) {
        Reject(call, Message::kBuiltinArguments);
    }
    const auto& target      = *first->GetTarget();
    const auto& type        = Type(target);
    const bool  signedValue = type.basic_type_ == Basic::EbtInt;
    if ((!signedValue && type.basic_type_ != Basic::EbtUint) || type.vector_size_ != 1 ||
        type.array_sizes_) {
        Reject(call, Message::kBuiltinArguments);
    }
    const auto* second  = first->GetSibling();
    const auto* third   = second->GetSibling();
    const bool  compare = call.op_ == Op::EOpAtomicCompSwap;
    if (compare != (third != nullptr) || (third && (!third->GetTarget() || third->GetSibling()))) {
        Reject(call, Message::kBuiltinArguments);
    }
    Word opcode = 0;
    switch (call.op_) {
    case Op::EOpAtomicAdd:      opcode = kOpAtomicIAdd; break;
    case Op::EOpAtomicMin:      opcode = signedValue ? kOpAtomicSMin : kOpAtomicUMin; break;
    case Op::EOpAtomicMax:      opcode = signedValue ? kOpAtomicSMax : kOpAtomicUMax; break;
    case Op::EOpAtomicAnd:      opcode = kOpAtomicAnd; break;
    case Op::EOpAtomicOr:       opcode = kOpAtomicOr; break;
    case Op::EOpAtomicXor:      opcode = kOpAtomicXor; break;
    case Op::EOpAtomicExchange: opcode = kOpAtomicExchange; break;
    case Op::EOpAtomicCompSwap: opcode = kOpAtomicCompareExchange; break;
    default:                    Reject(call, Message::kBuiltinArguments);
    }
    Words      path{module.arena_};
    const Word storage = Path(module, target, path);
    if (storage != kStorageWorkgroup && storage != kStorageUniform &&
        storage != kStorageStorageBuffer) {
        Reject(target, Message::kBuiltinArguments);
    }
    const Word scalar = TypeId(module, type, call);
    const Word pointer =
        path.size() == 1
            ? path.front()
            : Result(
                  module, kOpAccessChain, Declare(module, kOpTypePointer, {storage, scalar}), path);
    const Word scope = Literal(module, Basic::EbtUint, storage == kStorageWorkgroup ? 2 : 1, call);
    const Word relaxed = Literal(module, Basic::EbtUint, 0, call);
    const Word input   = Expression(module, *second->GetTarget());
    if (compare) {
        const Word replacement = Expression(module, *third->GetTarget());
        return Value(
            module, opcode, scalar, {pointer, scope, relaxed, relaxed, replacement, input});
    }
    return Value(module, opcode, scalar, {pointer, scope, relaxed, input});
}

/**
 * @brief Constructs a typed scalar, vector or matrix from evaluated arguments.
 * @param module Translation state.
 * @param node Constructor or numeric conversion.
 * @param first First physical argument.
 * @return Constructed result ID.
 * @throws Codegen::Diagnostic For incompatible argument shapes.
 */
static Word Construct(Module& module, const IrTyped& node, const IrNode* first) {
    /*
     * GLSL constructors consume lanes in order and may truncate the last argument.
     */
    const auto& target = node.type_;
    const Word  type   = TypeId(module, target, node);
    if (target.basic_type_ == Basic::EbtAccStruct && !target.array_sizes_) {
        if (!first || first->GetSibling() || !first->GetTarget()) {
            Reject(node, Message::kConstructorOperand);
        }
        const auto& source = Type(*first->GetTarget());
        if (!((source.basic_type_ == Basic::EbtUint64 && source.vector_size_ == 1) ||
              (source.basic_type_ == Basic::EbtUint && source.vector_size_ == 2))) {
            Reject(node, Message::kConstructorOperand);
        }
        return Value(
            module,
            kOpConvertUToAccelerationStructureKHR,
            type,
            {Expression(module, *first->GetTarget())});
    }
    if (target.array_sizes_ || target.structure_) {
        /*
         * Array and structure constructors consume one whole object per argument.
         */
        Words elements{module.arena_};
        for (auto* entry = first; entry; entry = entry->GetSibling()) {
            if (!entry->GetTarget()) {
                Reject(node, Message::kAggregateMember);
            }
            elements.push_back(Expression(module, *entry->GetTarget()));
        }
        return Result(module, kOpCompositeConstruct, type, elements);
    }
    const Word rows  = target.matrix_cols_ ? target.matrix_rows_ : target.vector_size_;
    const Word count = target.matrix_cols_ ? rows * target.matrix_cols_ : rows;
    Words      parts{module.arena_};
    parts.reserve(count);
    for (auto* entry = first; entry; entry = entry->GetSibling()) {
        const auto* child = entry->GetTarget();
        if (!child) {
            Reject(node, Message::kConstructorOperand);
        }
        const auto& source = Type(*child);
        const Word  value  = Expression(module, *child);
        if (source.matrix_cols_) {
            if (first == entry && !entry->GetSibling() && type == TypeId(module, source, *child)) {
                return value;
            }
            if (!target.matrix_cols_ || first != entry || entry->GetSibling()) {
                Reject(node, Message::kMatrixResize);
            }
            /*
             * Evaluate the operand once. Keep the upper-left overlap and
             * initialize uncovered rows and columns from the identity matrix.
             */
            const Word scalar = Numeric(module, source.basic_type_, 1, node);
            for (Word col = 0; col < target.matrix_cols_; ++col) {
                for (Word row = 0; row < rows; ++row) {
                    if (col < source.matrix_cols_ && row < source.matrix_rows_) {
                        const Word lane =
                            Value(module, kOpCompositeExtract, scalar, {value, col, row});
                        parts.push_back(
                            Convert(module, lane, source.basic_type_, target.basic_type_, node));
                    } else {
                        parts.push_back(Literal(
                            module,
                            target.basic_type_,
                            col == row ? OneBits(target.basic_type_) : 0,
                            node));
                    }
                }
            }
            continue;
        }
        for (Word i = 0; i < source.vector_size_ && parts.size() < count; ++i) {
            const Word lane = source.vector_size_ == 1
                                  ? value
                                  : Value(
                                        module,
                                        kOpCompositeExtract,
                                        Numeric(module, source.basic_type_, 1, node),
                                        {value, i});
            parts.push_back(Convert(module, lane, source.basic_type_, target.basic_type_, node));
        }
    }
    if (parts.size() == 1) {
        if (!target.matrix_cols_) {
            return Broadcast(module, parts.front(), type, rows);
        }

        /*
         * A single scalar initializes the diagonal, including rectangular matrices.
         */
        const Word diagonal = parts.front();
        parts.assign(count, Literal(module, target.basic_type_, 0, node));
        for (Word i = 0; i < std::min(rows, target.matrix_cols_); ++i) {
            parts[i * rows + i] = diagonal;
        }
    }
    if (parts.size() != count) {
        Reject(node, Message::kConstructorArity);
    }
    if (target.matrix_cols_) {
        /*
         * Replace each consumed column by its result ID in the same workspace.
         */
        const Word column = Numeric(module, target.basic_type_, rows, node);
        for (Word i = 0; i < target.matrix_cols_; ++i) {
            parts[i] =
                Result(module, kOpCompositeConstruct, column, {parts.data() + i * rows, rows});
        }
        parts.resize(target.matrix_cols_);
    }
    return Result(module, kOpCompositeConstruct, type, parts);
}

/**
 * @brief Lowers prefix, postfix and numeric unary operators.
 * @param module Translation state.
 * @param node Resolved unary expression.
 * @return Computed result ID.
 */
static Word Unary(Module& module, const IrUnary& node) {
    const auto& child = Child(node, Role::OPERAND);
    const auto  op    = node.op_;
    const Word  type  = TypeId(module, node.type_, node);
    const Basic basic = node.type_.basic_type_;
    if (op == Op::EOpArrayLength) {
        const auto* access = child.As<IrBinary>();
        if (!access || access->op_ != Op::EOpIndexDirectStruct || !Type(child).array_sizes_) {
            Reject(node, Message::kArraySize);
        }
        const auto& base   = Child(child, Role::LEFT);
        const auto& block  = Type(base);
        const Word  member = Index(Child(child, Role::RIGHT));
        const auto& dims   = Type(child).array_sizes_->sizes_;
        if (block.basic_type_ != Basic::EbtBlock || !block.structure_ ||
            block.qualifier_.storage_ != Storage::EvqBuffer ||
            member + 1 != block.structure_->size() || dims.empty() || dims[0].size_ ||
            dims[0].node_) {
            Reject(node, Message::kArraySize);
        }
        const Word length = Value(
            module,
            kOpArrayLength,
            Numeric(module, Basic::EbtUint, 1, node),
            {Pointer(module, base), member});
        return Value(module, kOpBitcast, type, {length});
    }
    if (op == Op::EOpConvNumeric || op == Op::EOpConvUint64ToAccStruct ||
        op == Op::EOpConvUvec2ToAccStruct) {
        return Construct(module, node, node.GetChild());
    }
    if (op >= Op::EOpPostIncrement && op <= Op::EOpPreDecrement) {
        /*
         * Postfix returns the original value even though the store happens here.
         */
        const Word address  = Pointer(module, child);
        const Word old      = Value(module, kOpLoad, type, {address});
        const bool inc      = op == Op::EOpPreIncrement || op == Op::EOpPostIncrement;
        const bool floating = Floating(basic);
        const Word one      = Literal(module, basic, OneBits(basic), node);
        const Word opcode   = inc ? (floating ? kOpFAdd : kOpIAdd) : (floating ? kOpFSub : kOpISub);
        const Word next     = Value(
            module, opcode, type, {old, Broadcast(module, one, type, node.type_.vector_size_)});
        Emit(module.body_, kOpStore, {address, next});
        return op == Op::EOpPostIncrement || op == Op::EOpPostDecrement ? old : next;
    }
    const Word value = Expression(module, child);
    switch (op) {
    case Op::EOpCopyObject: return value;
    case Op::EOpNegative:
        if (node.type_.matrix_cols_) {
            const Word column = Numeric(module, basic, node.type_.matrix_rows_, node);
            Word       parts[4];
            for (Word i = 0; i < node.type_.matrix_cols_; ++i) {
                const Word part = Value(module, kOpCompositeExtract, column, {value, i});
                parts[i]        = Value(module, kOpFNegate, column, {part});
            }
            return Result(module, kOpCompositeConstruct, type, {parts, node.type_.matrix_cols_});
        }
        return Value(module, Floating(basic) ? kOpFNegate : kOpSNegate, type, {value});
    case Op::EOpLogicalNot:
    case Op::EOpVectorLogicalNot: return Value(module, kOpLogicalNot, type, {value});
    case Op::EOpBitwiseNot:       return Value(module, kOpNot, type, {value});
    default:                      Reject(node, Message::kUnaryOperator);
    }
}

/**
 * @brief Starts a fresh block and records its label for nested phi predecessors.
 * @param module Translation state.
 * @param label Allocated label ID.
 */
void Label(Module& module, Word label) {
    Emit(module.body_, kOpLabel, {label});
    module.label_ = label;
}

/**
 * @brief Evaluates only the selected expression and merges its value.
 * @param module Translation state.
 * @param node Conditional or logical expression.
 * @param condition Boolean condition ID.
 * @param yes Then expression or null to reuse the condition.
 * @param no Else expression or null to reuse the condition.
 * @return Phi result ID.
 */
static Word
Choose(Module& module, const IrTyped& node, Word condition, const IrNode* yes, const IrNode* no) {
    /*
     * Nested conditionals can change the predecessor label on either path.
     */
    const Word pass  = module.next_++;
    const Word fail  = module.next_++;
    const Word merge = module.next_++;
    Emit(module.body_, kOpSelectionMerge, {merge, 0});
    Emit(module.body_, kOpBranchConditional, {condition, pass, fail});
    Label(module, pass);
    const Word a    = yes ? Expression(module, *yes) : condition;
    const Word left = module.label_;
    Emit(module.body_, kOpBranch, {merge});
    Label(module, fail);
    const Word b     = no ? Expression(module, *no) : condition;
    const Word right = module.label_;
    Emit(module.body_, kOpBranch, {merge});
    Label(module, merge);
    return Value(module, kOpPhi, TypeId(module, node.type_, node), {a, left, b, right});
}

/**
 * @brief Evaluates assignment, indexing, swizzles or arithmetic.
 * @param module Translation state.
 * @param node Resolved binary operation.
 * @return Computed result ID.
 */
static Word Binary(Module& module, const IrBinary& node) {
    const auto& a    = Child(node, Role::LEFT);
    const auto& b    = Child(node, Role::RIGHT);
    const auto  op   = node.op_;
    const Word  type = TypeId(module, node.type_, node);
    if (op >= Op::EOpAssign && op <= Op::EOpRightShiftAssign) {
        /*
         * Keep the pointer stable if evaluating the right side mutates an index.
         */
        if (const auto* swizzle = a.As<IrBinary>();
            swizzle && swizzle->op_ == Op::EOpVectorSwizzle) {
            /*
             * Build both shuffles from the same pointer. Reload untouched lanes
             * after the right side because it can write another component.
             */
            const auto& base     = Child(a, Role::LEFT);
            const Word  address  = Pointer(module, base);
            const Word  baseType = TypeId(module, Type(base), base);
            const Word  width    = Type(base).vector_size_;
            const Word  length   = Type(a).vector_size_;
            Word        read[6]{};
            Word        write[6] = {0, 0, 0, 1, 2, 3};
            Word        count    = 0;
            for (auto* entry = Child(a, Role::RIGHT).GetChild(); entry;
                 entry       = entry->GetSibling()) {
                if (!entry->GetTarget() || count >= 4) {
                    Reject(node, Message::kSwizzleMask);
                }
                const Word lane = Index(*entry->GetTarget());
                if (lane >= width || width > 4) {
                    Reject(node, Message::kSwizzleBounds);
                }
                read[2 + count] = lane;
                write[2 + lane] = width + count++;
            }
            if (count != length) {
                Reject(node, Message::kSwizzleCount);
            }
            Word old = 0;
            if (op != Op::EOpAssign) {
                read[0] = read[1] = Value(module, kOpLoad, baseType, {address});
                old               = Result(module, kOpVectorShuffle, type, {read, length + 2});
            }
            const Word right = Expression(module, b);
            write[1]         = old ? Arithmetic(module, node, old, right) : right;
            write[0]         = Value(module, kOpLoad, baseType, {address});
            Emit(
                module.body_,
                kOpStore,
                {address, Result(module, kOpVectorShuffle, baseType, {write, width + 2})});
            return write[1];
        }
        if (op == Op::EOpAssign && (Type(a).array_sizes_ || Type(a).structure_) && InBlock(a)) {
            return BlockValue(module, a, &b);
        }
        const Word pointer = Pointer(module, a);
        const Word old     = op == Op::EOpAssign ? 0 : Value(module, kOpLoad, type, {pointer});
        const Word right   = Expression(module, b);
        const Word result  = old ? Arithmetic(module, node, old, right) : right;
        Emit(module.body_, kOpStore, {pointer, result});
        return result;
    }
    if ((op == Op::EOpIndexDirectStruct || op == Op::EOpIndexDirect ||
         op == Op::EOpIndexIndirect) &&
        (Type(a).structure_ || Type(a).array_sizes_) && InBlock(node)) {
        if (node.type_.structure_ || node.type_.array_sizes_) {
            return BlockValue(module, node, nullptr);
        }
        return Value(module, kOpLoad, type, {Pointer(module, node)});
    }
    if (op == Op::EOpIndexDirectStruct && Type(a).basic_type_ == Basic::EbtStruct) {
        return Value(module, kOpCompositeExtract, type, {Expression(module, a), Index(b)});
    }
    if (op == Op::EOpIndexDirectStruct ||
        ((op == Op::EOpIndexDirect || op == Op::EOpIndexIndirect) && Type(a).array_sizes_)) {
        return Value(module, kOpLoad, type, {Pointer(module, node)});
    }
    if (op == Op::EOpIndexIndirect && Type(a).matrix_cols_) {
        /*
         * Matrix columns use pointer indexing. Materialize a computed matrix
         * once when no address exists, before evaluating the index expression.
         */
        if ((a.As<IrSymbol>() && !TransposedInput(Type(a))) || InBlock(a)) {
            return Value(module, kOpLoad, type, {Pointer(module, node)});
        }
        const Word temporary = Materialize(module, a);
        const Word column    = Declare(module, kOpTypePointer, {kStorageFunction, type});
        const Word address =
            Value(module, kOpAccessChain, column, {temporary, Expression(module, b)});
        return Value(module, kOpLoad, type, {address});
    }
    const Word left = Expression(module, a);
    if (op == Op::EOpLogicalAnd) {
        return Choose(module, node, left, &b, nullptr);
    }
    if (op == Op::EOpLogicalOr) {
        return Choose(module, node, left, nullptr, &b);
    }
    if (op == Op::EOpIndexDirect && b.As<IrConstantUnion>()) {
        return Value(module, kOpCompositeExtract, type, {left, Index(b)});
    }
    if (op == Op::EOpIndexIndirect || op == Op::EOpIndexDirect) {
        if (Type(a).matrix_cols_) {
            Reject(node, Message::kMatrixAddress);
        }
        return Value(module, kOpVectorExtractDynamic, type, {left, Expression(module, b)});
    }
    if (op == Op::EOpVectorSwizzle) {
        /*
         * Shuffle operands use literal component numbers rather than constant IDs.
         */
        Words operands({left, left}, module.arena_);
        for (auto* entry = b.GetChild(); entry; entry = entry->GetSibling()) {
            if (entry->GetTarget()) {
                operands.push_back(Index(*entry->GetTarget()));
            }
        }
        if (operands.size() != node.type_.vector_size_ + 2) {
            Reject(node, Message::kSwizzle);
        }
        return Result(module, kOpVectorShuffle, type, operands);
    }
    const Word right = Expression(module, b);
    return op == Op::EOpComma ? right : Arithmetic(module, node, left, right);
}

/**
 * @brief Calls a user function with separate copy-in and copy-out storage.
 * @param module Translation state.
 * @param call Resolved function call.
 * @param first First argument after the callee name.
 * @return Function result captured before writing back output arguments.
 */
static Word UserCall(Module& module, const IrAggregate& call, const IrNode* first) {
    const auto found = module.callees_.find(call.resolved_function_);
    if (found == module.callees_.end()) {
        Reject(call, Message::kFunctionDefinition + call.name_);
    }
    const IrNode* parameter = nullptr;
    for (auto* entry = call.resolved_function_->GetChild(); entry; entry = entry->GetSibling()) {
        const auto* group = entry->GetTarget() ? entry->GetTarget()->As<IrAggregate>() : nullptr;
        if (group && group->syntax_ == Syntax::PARAMETER_LIST) {
            parameter = group->GetChild();
            break;
        }
    }
    Words args{module.arena_};
    args.push_back(found->second);
    std::pmr::vector<std::array<Word, 3>> outputs{module.arena_};
    for (auto* entry = first; entry; entry = entry->GetSibling()) {
        if (!parameter || !parameter->GetTarget() || !entry->GetTarget()) {
            Reject(call, Message::kValueParameter);
        }
        const auto& formal   = Type(*parameter->GetTarget());
        const auto& argument = *entry->GetTarget();
        const auto  storage  = formal.qualifier_.storage_;
        if (storage == Storage::EvqOut || storage == Storage::EvqInOut) {
            /*
             * Even function-local arguments need independent storage. The callee
             * may also read the original variable through another binding.
             */
            if ((formal.array_sizes_ || formal.structure_) && InBlock(argument)) {
                Reject(argument, Message::kValueParameter);
            }
            const Word destination = Pointer(module, argument);
            const Word type        = TypeId(module, formal, argument);
            const Word pointer     = Declare(module, kOpTypePointer, {kStorageFunction, type});
            const Word temporary   = module.next_++;
            Emit(module.locals_, kOpVariable, {pointer, temporary, kStorageFunction});
            if (storage == Storage::EvqInOut) {
                Emit(
                    module.body_,
                    kOpStore,
                    {temporary, Value(module, kOpLoad, type, {destination})});
            }
            outputs.push_back({destination, temporary, type});
            args.push_back(temporary);
        } else {
            args.push_back(Expression(module, argument));
        }
        parameter = parameter->GetSibling();
    }
    const Word result = Result(module, kOpFunctionCall, TypeId(module, call.type_, call), args);
    for (const auto& [destination, temporary, type] : outputs) {
        Emit(module.body_, kOpStore, {destination, Value(module, kOpLoad, type, {temporary})});
    }
    return result;
}

/**
 * @brief Lowers ray query operations with a mutable pointer and a constant intersection selector.
 * @param module Translation state.
 * @param call Resolved query builtin.
 * @param first First argument following the call syntax.
 * @return Result ID or zero for operations that only update the query.
 * @throws Codegen::Diagnostic For missing operands and nonconstant selectors.
 */
static Word RayQuery(Module& module, const IrAggregate& call, const IrNode* first) {
    Word opcode = 0;
    switch (call.op_) {
    case Op::EOpRayQueryInitialize:           opcode = kOpRayQueryInitializeKHR; break;
    case Op::EOpRayQueryTerminate:            opcode = kOpRayQueryTerminateKHR; break;
    case Op::EOpRayQueryGenerateIntersection: opcode = kOpRayQueryGenerateIntersectionKHR; break;
    case Op::EOpRayQueryConfirmIntersection:  opcode = kOpRayQueryConfirmIntersectionKHR; break;
    case Op::EOpRayQueryProceed:              opcode = kOpRayQueryProceedKHR; break;
    case Op::EOpRayQueryGetIntersectionType:  opcode = kOpRayQueryGetIntersectionTypeKHR; break;
    case Op::EOpRayQueryGetRayTMin:           opcode = kOpRayQueryGetRayTMinKHR; break;
    case Op::EOpRayQueryGetRayFlags:          opcode = kOpRayQueryGetRayFlagsKHR; break;
    case Op::EOpRayQueryGetIntersectionT:     opcode = kOpRayQueryGetIntersectionTKHR; break;
    case Op::EOpRayQueryGetIntersectionInstanceCustomIndex:
        opcode = kOpRayQueryGetIntersectionInstanceCustomIndexKHR;
        break;
    case Op::EOpRayQueryGetIntersectionInstanceId:
        opcode = kOpRayQueryGetIntersectionInstanceIdKHR;
        break;
    case Op::EOpRayQueryGetIntersectionInstanceShaderBindingTableRecordOffset:
        opcode = kOpRayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetKHR;
        break;
    case Op::EOpRayQueryGetIntersectionGeometryIndex:
        opcode = kOpRayQueryGetIntersectionGeometryIndexKHR;
        break;
    case Op::EOpRayQueryGetIntersectionPrimitiveIndex:
        opcode = kOpRayQueryGetIntersectionPrimitiveIndexKHR;
        break;
    case Op::EOpRayQueryGetIntersectionBarycentrics:
        opcode = kOpRayQueryGetIntersectionBarycentricsKHR;
        break;
    case Op::EOpRayQueryGetIntersectionFrontFace:
        opcode = kOpRayQueryGetIntersectionFrontFaceKHR;
        break;
    case Op::EOpRayQueryGetIntersectionCandidateAABBOpaque:
        opcode = kOpRayQueryGetIntersectionCandidateAABBOpaqueKHR;
        break;
    case Op::EOpRayQueryGetIntersectionObjectRayDirection:
        opcode = kOpRayQueryGetIntersectionObjectRayDirectionKHR;
        break;
    case Op::EOpRayQueryGetIntersectionObjectRayOrigin:
        opcode = kOpRayQueryGetIntersectionObjectRayOriginKHR;
        break;
    case Op::EOpRayQueryGetWorldRayDirection: opcode = kOpRayQueryGetWorldRayDirectionKHR; break;
    case Op::EOpRayQueryGetWorldRayOrigin:    opcode = kOpRayQueryGetWorldRayOriginKHR; break;
    case Op::EOpRayQueryGetIntersectionObjectToWorld:
        opcode = kOpRayQueryGetIntersectionObjectToWorldKHR;
        break;
    case Op::EOpRayQueryGetIntersectionWorldToObject:
        opcode = kOpRayQueryGetIntersectionWorldToObjectKHR;
        break;
    case Op::EOpRayQueryGetIntersectionTriangleVertexPositionsEXT:
        opcode = kOpRayQueryGetIntersectionTriangleVertexPositionsKHR;
        break;
    default: Reject(call, Message::kBuiltinArguments);
    }
    if (!first || !first->GetTarget() ||
        Type(*first->GetTarget()).basic_type_ != Basic::EbtRayQuery) {
        Reject(call, Message::kBuiltinArguments);
    }
    Word          operands[8] = {Pointer(module, *first->GetTarget())};
    unsigned      count       = 1;
    const IrNode* output      = nullptr;
    for (auto* entry = first->GetSibling(); entry; entry = entry->GetSibling()) {
        const auto* argument = entry->GetTarget();
        if (!argument || count >= std::size(operands)) {
            Reject(call, Message::kBuiltinArguments);
        }
        if (count == 2 && opcode == kOpRayQueryGetIntersectionTriangleVertexPositionsKHR) {
            output = argument;
        } else if (count == 1 && Type(*argument).basic_type_ == Basic::EbtBool) {
            const auto* constant = argument->As<IrConstantUnion>();
            const auto* selected = constant && constant->const_array_.Size() == 1
                                       ? std::get_if<bool>(&constant->const_array_[0].GetValue())
                                       : nullptr;
            if (!selected) {
                Reject(call, Message::kBuiltinArguments);
            }
            operands[count++] = Literal(module, Basic::EbtInt, *selected, *argument);
        } else {
            operands[count++] = Expression(module, *argument);
        }
    }
    const std::span<const Word> args{operands, count};
    if (opcode == kOpRayQueryGetIntersectionTriangleVertexPositionsKHR) {
        if (!output) {
            Reject(call, Message::kBuiltinArguments);
        }
        module.query_position_ = true;
        const Word address     = Pointer(module, *output);
        const Word vertices = Result(module, opcode, TypeId(module, Type(*output), *output), args);
        Emit(module.body_, kOpStore, {address, vertices});
        return 0;
    }
    if (call.type_.basic_type_ == Basic::EbtVoid) {
        Append(module.body_, opcode, {}, args);
        return 0;
    }
    return Result(module, opcode, TypeId(module, call.type_, call), args);
}

/**
 * @brief Evaluates an expression without consulting source text.
 * @param module Translation state.
 * @param node Semantic expression.
 * @return Result ID, or zero for a statement-only builtin.
 * @throws Codegen::Diagnostic For unsupported expressions.
 */
Word Expression(Module& module, const IrNode& node) {
    if (const auto* symbol = node.As<IrSymbol>()) {
        const auto address = Lookup(module, *symbol);
        if (address.storage_ == kDirectValue) {
            return address.id_;
        }
        if (TransposedInput(symbol->type_)) {
            IrType physical = symbol->type_;
            std::swap(physical.matrix_cols_, physical.matrix_rows_);
            const Word value =
                Value(module, kOpLoad, TypeId(module, physical, node), {address.id_});
            return Value(module, kOpTranspose, TypeId(module, symbol->type_, node), {value});
        }
        return Value(module, kOpLoad, TypeId(module, symbol->type_, node), {address.id_});
    }
    if (const auto* constant = node.As<IrConstantUnion>()) {
        return Constant(module, *constant);
    }
    if (const auto* unary = node.As<IrUnary>()) {
        return Unary(module, *unary);
    }
    if (const auto* binary = node.As<IrBinary>()) {
        return Binary(module, *binary);
    }
    if (const auto* selection = node.As<IrSelection>()) {
        const Word condition = Expression(module, Child(node, Role::CONDITION));
        return Choose(
            module,
            *selection,
            condition,
            &Child(node, Role::TRUE_BLOCK),
            &Child(node, Role::FALSE_BLOCK));
    }
    if (const auto* call = node.As<IrAggregate>()) {
        /*
         * A written constructor or call starts with a type or name syntax node.
         */
        auto* first = node.GetChild();
        if (first && (call->syntax_ == Syntax::CONSTRUCTOR || call->syntax_ == Syntax::CALL)) {
            first = first->GetSibling();
        }
        if (call->syntax_ == Syntax::CONSTRUCTOR || call->syntax_ == Syntax::IMPLICIT_CONSTRUCTOR ||
            call->syntax_ == Syntax::INITIALIZER_LIST) {
            return Construct(module, *call, first);
        }
        if (call->syntax_ != Syntax::CALL) {
            Reject(node, Message::kAggregateExpression);
        }
        if ((call->op_ >= Op::EOpRayQueryInitialize &&
             call->op_ <= Op::EOpRayQueryGetIntersectionWorldToObject) ||
            call->op_ == Op::EOpRayQueryGetIntersectionTriangleVertexPositionsEXT) {
            return RayQuery(module, *call, first);
        }
        if (call->op_ >= Op::EOpAtomicAdd && call->op_ <= Op::EOpAtomicCompSwap) {
            return Atomic(module, *call, first);
        }
        if (call->op_ == Op::EOpModf || call->op_ == Op::EOpFrexp) {
            /*
             * Use the two-result instruction so the output can be a member,
             * array element or buffer address. Evaluate its index only once.
             */
            if (!first || !first->GetTarget() || !first->GetSibling() ||
                !first->GetSibling()->GetTarget()) {
                Reject(node, Message::kBuiltinArguments);
            }
            const auto& output   = *first->GetSibling()->GetTarget();
            const Word  input    = Expression(module, *first->GetTarget());
            const Word  pointer  = Pointer(module, output);
            const Word  fraction = TypeId(module, call->type_, node);
            const Word  whole    = TypeId(module, Type(output), output);
            const Word  pair     = Declare(module, kOpTypeStruct, {fraction, whole});
            if (!module.math_) {
                module.math_ = module.next_++;
            }
            const Word instruction = call->op_ == Op::EOpModf ? kExtModfStruct : kExtFrexpStruct;
            const Word result = Value(module, kOpExtInst, pair, {module.math_, instruction, input});
            const Word second = Value(module, kOpCompositeExtract, whole, {result, 1});
            Emit(module.body_, kOpStore, {pointer, second});
            return Value(module, kOpCompositeExtract, fraction, {result, 0});
        }
        Words args{module.arena_};
        if (call->op_ == Op::EOpTraceKHR || call->op_ == Op::EOpTraceRayMotionNV ||
            call->op_ == Op::EOpExecuteCallableKHR) {
            /*
             * GLSL names a payload by location. The SPIR-V instruction needs its
             * variable pointer, so do not load the payload or emit the location.
             */
            const bool trace  = call->op_ != Op::EOpExecuteCallableKHR;
            const bool motion = call->op_ == Op::EOpTraceRayMotionNV;
            module.ray_motion_ |= motion;
            const auto storage = trace ? Storage::EvqPayload : Storage::EvqCallableData;
            for (auto* entry = first; entry; entry = entry->GetSibling()) {
                const auto* argument = entry->GetTarget();
                if (!argument) {
                    Reject(node, Message::kRayArgument);
                }
                if (entry->GetSibling()) {
                    args.push_back(Expression(module, *argument));
                    continue;
                }
                const Word location = Index(*argument);
                for (const auto declaration : module.program_) {
                    const auto* symbol = declaration.GetSymbol();
                    if (symbol &&
                        (symbol->type_.qualifier_.storage_ == storage ||
                         symbol->type_.qualifier_.storage_ ==
                             (trace ? Storage::EvqPayloadIn : Storage::EvqCallableDataIn)) &&
                        symbol->type_.qualifier_.layout_location_ == location) {
                        args.push_back(Lookup(module, *symbol).id_);
                        Append(
                            module.body_,
                            motion  ? kOpTraceRayMotionNV
                            : trace ? kOpTraceRayKHR
                                    : kOpExecuteCallableKHR,
                            {},
                            args);
                        return 0;
                    }
                }
                Reject(node, Message::kRayDataLocation);
            }
        }
        if (call->op_ == Op::EOpFunctionCall) {
            return UserCall(module, *call, first);
        }
        for (auto* entry = first; entry; entry = entry->GetSibling()) {
            if (entry->GetTarget()) {
                args.push_back(Expression(module, *entry->GetTarget()));
            }
        }
        return Builtin(module, *call, args);
    }
    Reject(node, Message::kExpression);
}

}
