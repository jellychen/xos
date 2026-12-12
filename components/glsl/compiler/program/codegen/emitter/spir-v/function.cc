/**
 * @file function.cc
 * @brief Lowers function definitions, initializers and structured control flow.
 */

#include "function.h"
#include "../../literals.h"
#include "expression.h"
#include "variables.h"

#include <utility>

namespace XOS::Glsl::Detail {

/**
 * @brief Branches only from a block that has not yet terminated.
 * @param module Translation state.
 * @param target Target label ID.
 */
static void Jump(Module& module, Word target) {
    if (module.label_) {
        Emit(module.body_, kOpBranch, {target});
        module.label_ = 0;
    }
}

/**
 * @brief Allocates a local or initializes an existing global in declaration order.
 * @param module Translation state.
 * @param node Variable declarator.
 * @param global Whether storage was allocated at module scope.
 */
static void Initialize(Module& module, const IrAggregate& node, bool global) {
    const auto* first  = node.GetChild();
    const auto* symbol = first && first->GetTarget() ? first->GetTarget()->As<IrSymbol>() : nullptr;
    if (!symbol) {
        Reject(node, Message::kDeclaredSymbol);
    }
    if (global && symbol->type_.qualifier_.spec_constant_) {
        return;
    }
    const Word id =
        global ? Lookup(module, *symbol).id_
               : Variable(module, *symbol, TypeId(module, symbol->type_, node), kStorageFunction);

    /*
     * Skip declarator metadata and evaluate the initializer exactly once.
     */
    for (auto* entry = first->GetSibling(); entry; entry = entry->GetSibling()) {
        const auto* value = entry->GetTarget();
        if (!value) {
            continue;
        }
        const auto* group = value->As<IrAggregate>();
        if (group && (group->syntax_ == Syntax::ARRAY_DIMENSION ||
                      group->syntax_ == Syntax::TYPE_SPECIFIER)) {
            continue;
        }
        Emit(module.body_, kOpStore, {id, Expression(module, *value)});
        break;
    }
}

/**
 * @brief Closes the current block with a return, discard or loop transfer.
 * @param module Translation state.
 * @param node Branch statement.
 * @throws Codegen::Diagnostic For an unsupported branch.
 */
static void Branch(Module& module, const IrBranch& node) {
    const auto* value = node.GetChildTarget(Role::EXPRESSION);
    switch (node.flow_op_) {
    case Op::EOpReturn:
        if (value) {
            Emit(module.body_, kOpReturnValue, {Expression(module, *value)});
        } else {
            Emit(module.body_, kOpReturn, {});
        }
        break;
    case Op::EOpDemote:
        module.demote_ = true;
        Emit(module.body_, kOpDemoteToHelperInvocation, {});
        return;
    case Op::EOpTerminateInvocation:
        module.terminate_ = true;
        Emit(module.body_, kOpTerminateInvocation, {});
        break;
    case Op::EOpKill:                  Emit(module.body_, kOpKill, {}); break;
    case Op::EOpTerminateRayKHR:       Emit(module.body_, kOpTerminateRayKHR, {}); break;
    case Op::EOpIgnoreIntersectionKHR: Emit(module.body_, kOpIgnoreIntersectionKHR, {}); break;
    case Op::EOpBreak:
    case Op::EOpContinue:              {
        const Word target = node.flow_op_ == Op::EOpBreak ? module.break_ : module.continue_;
        if (!target) {
            Reject(node, Message::kLoopTarget);
        }
        Jump(module, target);
        break;
    }
    default: Reject(node, Message::kBranch);
    }
    module.label_ = 0;
}

/**
 * @brief Lowers one statement and tracks whether the current path still falls through.
 * @param module Translation state.
 * @param node Statement or null for an empty arm.
 * @throws Codegen::Diagnostic For unsupported statements.
 */
static void Statement(Module& module, const IrNode* node) {
    if (!node || !module.label_) {
        return;
    }
    if (const auto* group = node->As<IrAggregate>()) {
        switch (group->syntax_) {
        case Syntax::COMPOUND_STATEMENT:
        case Syntax::VARIABLE_DECLARATION:
        case Syntax::FOR_STATEMENT:
        case Syntax::EXPRESSION_STATEMENT:

            /*
             * A return or terminating shader instruction ends the sibling walk.
             */
            for (auto* entry = node->GetChild(); entry && module.label_;
                 entry       = entry->GetSibling()) {
                Statement(module, entry->GetTarget());
            }
            return;
        case Syntax::DECLARATOR:            Initialize(module, *group, false); return;
        case Syntax::TYPE_SPECIFIER:
        case Syntax::EMPTY_STATEMENT:
        case Syntax::PRECISION_DECLARATION: return;
        default:                            break;
        }
    }
    if (const auto* branch = node->As<IrBranch>()) {
        Branch(module, *branch);
        return;
    }
    if (const auto* select = node->As<IrSelection>();
        select && select->type_.basic_type_ == Basic::EbtVoid) {
        /*
         * Each arm may exit independently, so only live arms branch to the merge.
         */
        const Word condition = Expression(module, Child(*node, Role::CONDITION));
        const Word yes       = module.next_++;
        const Word no        = module.next_++;
        const Word merge     = module.next_++;
        Emit(module.body_, kOpSelectionMerge, {merge, 0});
        Emit(module.body_, kOpBranchConditional, {condition, yes, no});
        Label(module, yes);
        Statement(module, node->GetChildTarget(Role::TRUE_BLOCK));
        Jump(module, merge);
        Label(module, no);
        Statement(module, node->GetChildTarget(Role::FALSE_BLOCK));
        Jump(module, merge);
        Label(module, merge);
        return;
    }
    if (node->As<IrSwitch>()) {
        /*
         * Build the jump table before lowering bodies. Each label retains its
         * source position so adjacent cases and intentional fallthrough work.
         */
        const Word  selector = Expression(module, Child(*node, Role::CONDITION));
        const Word  merge    = module.next_++;
        const auto* first    = Child(*node, Role::BODY).GetChild();
        Words       table({selector, merge}, module.arena_);
        Words       labels{module.arena_};
        for (auto* entry = first; entry; entry = entry->GetSibling()) {
            const auto* target = entry->GetTarget();
            const auto* branch = target ? target->As<IrBranch>() : nullptr;
            if (!branch ||
                (branch->flow_op_ != Op::EOpCase && branch->flow_op_ != Op::EOpDefault)) {
                continue;
            }
            const Word label = module.next_++;
            labels.push_back(label);
            if (branch->flow_op_ == Op::EOpDefault) {
                table[1] = label;
                continue;
            }
            const auto& expression = Child(*branch, Role::EXPRESSION);
            const auto* literal    = expression.As<IrConstantUnion>();
            if (!literal || literal->const_array_.Size() != 1) {
                Reject(expression, Message::kCaseValue);
            }
            const auto* signedValue = std::get_if<int>(&literal->const_array_[0].GetValue());
            table.push_back(signedValue ? Word(*signedValue) : Index(expression));
            table.push_back(label);
        }
        Emit(module.body_, kOpSelectionMerge, {merge, 0});
        Append(module.body_, kOpSwitch, {}, table);
        module.label_ = 0;

        /*
         * A switch shadows break but leaves the enclosing loop's continue target.
         */
        const Word  outer = std::exchange(module.break_, merge);
        std::size_t index = 0;
        for (auto* entry = first; entry; entry = entry->GetSibling()) {
            const auto* target = entry->GetTarget();
            const auto* branch = target ? target->As<IrBranch>() : nullptr;
            if (branch && (branch->flow_op_ == Op::EOpCase || branch->flow_op_ == Op::EOpDefault)) {
                Jump(module, labels[index]);
                Label(module, labels[index++]);
            } else {
                Statement(module, target);
            }
        }
        module.break_ = outer;
        Jump(module, merge);
        Label(module, merge);
        return;
    }
    if (const auto* loop = node->As<IrLoop>()) {
        /*
         * The loop header must branch immediately after LoopMerge, even for a lazy test.
         */
        const Word  header    = module.next_++;
        const Word  test      = module.next_++;
        const Word  body      = module.next_++;
        const Word  next      = module.next_++;
        const Word  merge     = module.next_++;
        const auto* condition = node->GetChildTarget(Role::CONDITION);
        Jump(module, header);
        Label(module, header);
        Emit(module.body_, kOpLoopMerge, {merge, next, 0});
        if (loop->first_ && condition) {
            Jump(module, test);
            Label(module, test);
            Emit(module.body_, kOpBranchConditional, {Expression(module, *condition), body, merge});
        } else {
            Jump(module, body);
        }
        Label(module, body);

        /*
         * Restore the outer targets after translating a nested body.
         */
        const Word outerBreak    = std::exchange(module.break_, merge);
        const Word outerContinue = std::exchange(module.continue_, next);
        Statement(module, node->GetChildTarget(Role::BODY));
        module.break_    = outerBreak;
        module.continue_ = outerContinue;
        Jump(module, next);
        Label(module, next);
        if (const auto* terminal = node->GetChildTarget(Role::TERMINAL)) {
            Expression(module, *terminal);
        }
        if (!loop->first_ && condition) {
            Emit(
                module.body_,
                kOpBranchConditional,
                {Expression(module, *condition), header, merge});
        } else {
            Jump(module, header);
        }
        Label(module, merge);
        return;
    }
    Expression(module, *node);
}

/**
 * @brief Finds a parameter symbol under its declarator.
 * @param node Parameter subtree.
 * @return Borrowed parameter symbol or null.
 */
static const IrSymbol* Parameter(const IrNode& node) {
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* target = entry->GetTarget();
        if (!target) {
            continue;
        }
        if (const auto* symbol = target->As<IrSymbol>()) {
            return symbol;
        }
        if (const auto* group = target->As<IrAggregate>();
            group && group->syntax_ == Syntax::DECLARATOR) {
            return Parameter(*group);
        }
    }
    return nullptr;
}

/**
 * @brief Emits a function with parameters copied into writable local storage.
 * @param module Translation state.
 * @param declaration Definition with a body.
 * @throws Codegen::Diagnostic For unsupported parameter passing.
 */
void Function(Module& module, const Declaration& declaration) {
    const auto& node   = *declaration.GetNode();
    const Word  id     = module.callees_.at(&node);
    const Word  type   = TypeId(module, node.type_, node);
    const auto* params = declaration.GetParameters();
    if (!declaration.GetBody()) {
        Reject(node, Message::kFunctionBody);
    }

    /*
     * Function type operands start with the return type and continue with parameter types.
     */
    Words signature({type}, module.arena_);
    for (auto* entry = params ? params->GetChild() : nullptr; entry; entry = entry->GetSibling()) {
        const auto* param = entry->GetTarget();
        if (!param || Type(*param).basic_type_ == Basic::EbtVoid) {
            continue;
        }
        const auto& t = Type(*param);
        if (t.basic_type_ == Basic::EbtSampler &&
            (t.array_sizes_ || t.qualifier_.storage_ == Storage::EvqOut ||
             t.qualifier_.storage_ == Storage::EvqInOut)) {
            Reject(*param, Message::kValueParameter);
        }
        const bool outputParameter =
            t.qualifier_.storage_ == Storage::EvqOut || t.qualifier_.storage_ == Storage::EvqInOut;
        const Word value = TypeId(module, t, *param);
        signature.push_back(
            outputParameter ? Declare(module, kOpTypePointer, {kStorageFunction, value}) : value);
    }
    const Word functionType = Intern(module, kOpTypeFunction, 0, signature);
    auto&      output       = module.functions_;
    /*
     * Flush a completed function only when another definition follows it. The final
     * (often only) body is copied directly into the caller's output by Assemble.
     */
    if (!module.body_.empty()) {
        output.insert(output.end(), module.locals_.begin(), module.locals_.end());
        output.insert(output.end(), module.body_.begin(), module.body_.end());
    }
    Emit(output, kOpFunction, {type, id, 0, functionType});
    module.locals_.clear();
    module.body_.clear();
    Word index = 1;
    for (auto* entry = params ? params->GetChild() : nullptr; entry; entry = entry->GetSibling()) {
        const auto* param = entry->GetTarget();
        if (!param || Type(*param).basic_type_ == Basic::EbtVoid) {
            continue;
        }
        const Word value         = module.next_++;
        const Word parameterType = signature[index++];
        Emit(output, kOpFunctionParameter, {parameterType, value});
        if (const auto* symbol = Parameter(*param)) {
            if (Type(*param).basic_type_ == Basic::EbtSampler) {
                /*
                 * Sampled images are immutable SSA operands. They cannot be
                 * copied into a variable in Function storage.
                 */
                module.variables_[symbol->id_] = {value, kDirectValue};
                continue;
            }
            const auto storage = Type(*param).qualifier_.storage_;
            if (storage == Storage::EvqOut || storage == Storage::EvqInOut) {
                module.variables_[symbol->id_] = {value, kStorageFunction};
                continue;
            }
            const Word variable = Variable(module, *symbol, parameterType, kStorageFunction);
            Emit(module.body_, kOpStore, {variable, value});
        }
    }
    module.label_ = module.next_++;
    Emit(output, kOpLabel, {module.label_});
    if (id == module.main_) {
        /*
         * Global initializers execute once per invocation before the original main body.
         */
        for (const auto global : module.program_) {
            if (global.GetKind() == Declaration::Kind::VARIABLE) {
                Initialize(module, *global.GetNode(), true);
            }
        }
    }
    Statement(module, declaration.GetBody());
    if (module.label_) {
        Emit(
            module.body_,
            node.type_.basic_type_ == Basic::EbtVoid ? kOpReturn : kOpUnreachable,
            {});
    }

    Emit(module.body_, kOpFunctionEnd, {});
}

}
