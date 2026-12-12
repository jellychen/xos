/**
 * @file statements.cc
 * @brief Preserves declaration order, scoped control flow and entry point return semantics.
 */

#include "statements.h"
#include "../literals.h"
#include "interface.h"
#include "syntax.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Finds a declarator symbol in a local or formal parameter.
 * @param node Declarator subtree.
 * @return Borrowed resolved variable.
 * @throws Codegen::Diagnostic If the declaration lacks a symbol.
 */
static const IrSymbol& Binding(const IrNode& node) {
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        const auto* child = entry->GetTarget();
        if (!child) {
            continue;
        }
        if (const auto* symbol = child->As<IrSymbol>()) {
            return *symbol;
        }
        if (const auto* group = child->As<IrAggregate>();
            group && group->syntax_ == Syntax::DECLARATOR) {
            return Binding(*group);
        }
    }
    Fail(node, Message::kLocalSymbol);
}

/**
 * @brief Writes one return, loop transfer or fragment discard.
 * @param writer Current translation.
 * @param branch Terminal statement.
 * @throws Codegen::Diagnostic For unsupported flow.
 */
static void Branch(Writer& writer, const IrBranch& branch) {
    auto&       text       = writer.text_;
    const auto* expression = branch.GetChildTarget(Role::EXPRESSION);
    switch (branch.flow_op_) {
    case Op::EOpReturn:
        text += Text::kReturn;
        if (expression) {
            text += Text::kSpace;
            Expression(writer, *expression);
        } else if (writer.entry_ && writer.output_) {
            text += Text::kOutputValue;
        }
        break;
    case Op::EOpBreak:    text += Text::kBreak; break;
    case Op::EOpContinue: text += Text::kContinue; break;
    case Op::EOpKill:
        text += writer.target_ == Target::MSL ? Text::kMetalDiscard : Text::kDiscard;
        break;
    default: Fail(branch, Message::kBranchStatement);
    }
    text += Text::kEndStatement;
}

/**
 * @brief Emits a loop with statement-level HLSL conditions.
 * @param writer Current translation.
 * @param loop Original loop.
 * @throws Codegen::Diagnostic For unsupported loop operands.
 */
static void ConditionalLoop(Writer& writer, const IrLoop& loop);

/**
 * @brief Detects HLSL loop expressions that need statement-level evaluation.
 * @param node Optional expression subtree.
 * @return True for logical or conditional expressions and sequenced operands.
 */
static bool NeedsBranch(const IrNode* node) {
    if (!node) {
        return false;
    }
    if (node->As<IrSelection>()) {
        return true;
    }
    if (const auto* binary = node->As<IrBinary>()) {
        const auto op = binary->op_;
        if (op == Op::EOpLogicalAnd || op == Op::EOpLogicalOr || op == Op::EOpComma) {
            return true;
        }
    }
    for (auto* item = node->GetChild(); item; item = item->GetSibling()) {
        if (NeedsBranch(item->GetTarget())) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Emits a complete statement with braces around control-flow bodies.
 * @param writer Current translation.
 * @param node Statement or null for an empty arm.
 * @throws Codegen::Diagnostic For unsupported statement forms.
 */
static void Statement(Writer& writer, const IrNode* node) {
    if (!node) {
        return;
    }
    auto& text        = writer.text_;
    writer.statement_ = text.size();
    if (const auto* group = node->As<IrAggregate>()) {
        switch (group->syntax_) {
        case Syntax::COMPOUND_STATEMENT:
        case Syntax::FOR_STATEMENT:
        case Syntax::VARIABLE_DECLARATION: {
            /*
             * Keep a for initializer in its own scope. The loop terminal stays in the header.
             */
            const bool scope = group->syntax_ != Syntax::VARIABLE_DECLARATION;
            if (scope) {
                Indent(writer);
                text += Text::kBeginScope;
                ++writer.depth_;
            }
            for (auto* child = node->GetChild(); child; child = child->GetSibling()) {
                Statement(writer, child->GetTarget());
            }
            if (scope) {
                --writer.depth_;
                Indent(writer);
                text += Text::kEndScope;
            }
            return;
        }
        case Syntax::DECLARATOR: {
            const auto& symbol = Binding(*node);
            Indent(writer);
            if (symbol.type_.qualifier_.storage_ == Storage::EvqConst) {
                text += Text::kConst;
            }
            WriteType(writer, symbol.type_, symbol);
            text += Text::kSpace;
            WriteName(writer, symbol);
            const auto* init = node->GetChild()->GetSibling();
            if (init && init->GetTarget()) {
                text += Text::kAssign;
                Expression(writer, *init->GetTarget());
            }
            text += Text::kEndStatement;
            return;
        }
        case Syntax::EXPRESSION_STATEMENT:
            if (node->GetChild() && node->GetChild()->GetTarget()) {
                Indent(writer);
                Expression(writer, *node->GetChild()->GetTarget());
                text += Text::kEndStatement;
            }
            return;
        case Syntax::TYPE_SPECIFIER:
        case Syntax::PRECISION_DECLARATION:
        case Syntax::EMPTY_STATEMENT:       return;
        default:                            break;
        }
    }
    Indent(writer);
    if (const auto* branch = node->As<IrBranch>()) {
        Branch(writer, *branch);
        return;
    }
    if (const auto* condition = node->As<IrSelection>();
        condition && condition->type_.basic_type_ == Basic::EbtVoid) {
        text += Text::kIf;
        Expression(writer, Operand(*node, Role::CONDITION));
        text += Text::kBeginIfBody;
        ++writer.depth_;
        Statement(writer, node->GetChildTarget(Role::TRUE_BLOCK));
        --writer.depth_;
        Indent(writer);
        text += Text::kCloseBrace;
        if (const auto* other = node->GetChildTarget(Role::FALSE_BLOCK)) {
            text += Text::kElse;
            ++writer.depth_;
            Statement(writer, other);
            --writer.depth_;
            Indent(writer);
            text += Text::kCloseBrace;
        }
        text += Text::kLineFeed;
        return;
    }
    if (const auto* loop = node->As<IrLoop>()) {
        const auto* test     = node->GetChildTarget(Role::CONDITION);
        const auto* terminal = node->GetChildTarget(Role::TERMINAL);
        if (writer.target_ == Target::HLSL && (NeedsBranch(test) || NeedsBranch(terminal))) {
            ConditionalLoop(writer, *loop);
            return;
        }
        writer.statement_  = std::string::npos;
        const auto* body   = node->GetChildTarget(Role::BODY);
        const auto* single = body ? body->As<IrAggregate>() : nullptr;
        if (IsGlsl(writer) && !loop->first_ && single &&
            single->syntax_ == Syntax::VARIABLE_DECLARATION) {
            /*
             * An unbraced declaration remains visible to the legacy do-while test.
             */
            text += Text::kDoBody;
            Statement(writer, body);
            text += Text::kWhile;
            Expression(writer, Operand(*node, Role::CONDITION));
            text += Text::kEndCondition;
            text += Text::kLineFeed;
            return;
        }
        if (loop->first_) {
            text += Text::kFor;
            if (test) {
                Expression(writer, *test);
            }
            text += Text::kNextClause;
            if (terminal) {
                Expression(writer, *terminal);
            }
            text += Text::kBeginIfBody;
        } else {
            text += Text::kDo;
        }
        ++writer.depth_;
        Statement(writer, node->GetChildTarget(Role::BODY));
        --writer.depth_;
        Indent(writer);
        text += Text::kCloseBrace;
        if (!loop->first_) {
            writer.statement_ = std::string::npos;
            text += Text::kWhile;
            Expression(writer, Operand(*node, Role::CONDITION));
            text += Text::kEndCondition;
        }
        text += Text::kLineFeed;
        return;
    }
    Expression(writer, *node);
    text += Text::kEndStatement;
}

/**
 * @brief Reevaluates a lazy HLSL loop header on normal iterations and continue paths.
 * @param writer Current translation after indentation.
 * @param loop Original loop, including terminal and test.
 * @throws Codegen::Diagnostic For unsupported loop operands.
 */
static void ConditionalLoop(Writer& writer, const IrLoop& loop) {
    /*
     * Skip the terminal on entry. A do loop also skips its first test.
     * Both fallthrough and continue reach the same generated header.
     */
    auto&      text  = writer.text_;
    const auto id    = writer.temporary_++;
    const auto first = [&] {
        text += Text::kFirstIteration;
        Number(writer, id);
    };
    text += Text::kBeginConditionalLoop;
    first();
    text += Text::kInitialIteration;
    first();
    text += Text::kNextIteration;
    ++writer.depth_;
    const auto* test     = loop.GetChildTarget(Role::CONDITION);
    const auto* terminal = loop.GetChildTarget(Role::TERMINAL);
    const auto  check    = [&] {
        writer.statement_ = text.size();
        Indent(writer);
        text += Text::kBreakUnless;
        Expression(writer, *test);
        text += Text::kEndBreakUnless;
    };
    if (terminal || !loop.first_) {
        Indent(writer);
        text += Text::kIfNot;
        first();
        text += Text::kBeginIfBody;
        ++writer.depth_;
        if (terminal) {
            writer.statement_ = text.size();
            Indent(writer);
            Expression(writer, *terminal);
            text += Text::kEndStatement;
        }
        if (!loop.first_ && test) {
            check();
        }
        --writer.depth_;
        Indent(writer);
        text += Text::kEndScope;
    }
    if (loop.first_ && test) {
        check();
    }
    Statement(writer, loop.GetChildTarget(Role::BODY));
    --writer.depth_;
    Indent(writer);
    text += Text::kEndScope;
}

/**
 * @brief Prints a native entry signature with its thread group or stage annotation.
 * @param writer Current translation.
 */
static void Entry(Writer& writer) {
    const auto stage = writer.program_.GetStage();
    auto&      text  = writer.text_;
    if (writer.target_ == Target::MSL) {
        text += stage == Stage::EShLangVertex     ? Text::kVertex
                : stage == Stage::EShLangFragment ? Text::kFragment
                                                  : Text::kKernel;
    }
    if (stage == Stage::EShLangCompute) {
        /*
         * Metal dispatch dimensions are selected by the host. Preserve the required size.
         */
        text += writer.target_ == Target::MSL ? Text::kMetalWorkgroup : Text::kHlslWorkgroup;
        for (unsigned i = 0; i < 3; ++i) {
            if (i) {
                text += Text::kSeparator;
            }
            Number(writer, writer.group_size_[i]);
        }
        text += writer.target_ == Target::MSL ? Text::kEndMetalWorkgroup : Text::kEndHlslWorkgroup;
    }
    text += writer.output_ ? Text::kOutputType : Text::kVoidReturn;
    text += writer.target_ == Target::MSL ? Text::kMetalEntry : Text::kEntry;
    Parameters(writer);
    text += Text::kCloseParen;
}

/**
 * @brief Prints ordinary functions or a GLSL main signature.
 * @param writer Current translation.
 * @param declaration Function definition or prototype.
 * @throws Codegen::Diagnostic For unsupported parameter storage.
 */
static void Signature(Writer& writer, const Declaration& declaration) {
    auto& text = writer.text_;
    if (declaration.GetNode()->spirv_inst_.id_ >= 0) {
        Fail(*declaration.GetNode(), Message::kClientFeature);
    }
    WriteType(writer, *declaration.GetType(), *declaration.GetNode());
    text += Text::kSpace;
    text += declaration.GetName();
    text += Text::kOpenParen;
    const auto* list  = declaration.GetParameters();
    bool        comma = false;
    for (auto* entry = list ? list->GetChild() : nullptr; entry; entry = entry->GetSibling()) {
        const auto* formal = entry->GetTarget();
        if (!formal || TypeOf(*formal).basic_type_ == Basic::EbtVoid) {
            continue;
        }
        if (comma) {
            text += Text::kSeparator;
        }
        const auto& variable = Binding(*formal);
        const auto  storage  = TypeOf(*formal).qualifier_.storage_;
        if (storage == Storage::EvqOut || storage == Storage::EvqInOut) {
            if (writer.target_ == Target::MSL) {
                Fail(*formal, Message::kMetalOutputParameter);
            }
            text += storage == Storage::EvqOut ? Text::kOut : Text::kInOut;
        }
        WriteType(writer, variable.type_, variable);
        text += Text::kSpace;
        WriteName(writer, variable);
        comma = true;
    }
    text += Text::kCloseParen;
}

/**
 * @brief Emits a complete prototype or definition and restores function state.
 * @param writer Current translation.
 * @param declaration Program declaration.
 * @throws Codegen::Diagnostic For a missing body.
 */
void WriteFunction(Writer& writer, const Declaration& declaration) {
    writer.entry_ = declaration.GetName() == Text::kMain;
    auto& text    = writer.text_;
    if (writer.entry_ && !IsGlsl(writer)) {
        Entry(writer);
    } else {
        Signature(writer, declaration);
    }
    if (declaration.GetKind() == Declaration::Kind::PROTOTYPE) {
        text += Text::kEndStatement;
        return;
    }
    const auto* body = declaration.GetBody();
    if (!body) {
        Fail(*declaration.GetNode(), Message::kFunctionBody);
    }
    text += Text::kBeginFunction;
    writer.depth_     = 1;
    const bool result = writer.entry_ && writer.output_;
    for (const auto& [owner, copy] : writer.copies_) {
        if (owner == declaration.GetNode()) {
            Indent(writer);
            WriteType(writer, copy->type_, *copy);
            text += Text::kSpace;
            WriteName(writer, *copy);
            text += Text::kEndStatement;
        }
    }
    if (result) {
        text += Text::kDeclareOutput;
    }
    for (auto* child = body->GetChild(); child; child = child->GetSibling()) {
        Statement(writer, child->GetTarget());
    }
    if (result) {
        text += Text::kReturnOutput;
    }
    writer.depth_ = 0;
    text += Text::kEndFunction;
}

}
