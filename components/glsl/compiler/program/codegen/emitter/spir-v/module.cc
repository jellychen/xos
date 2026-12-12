/**
 * @file module.cc
 * @brief Assembles independent SPIR-V sections and interns typed declarations.
 */

#include "module.h"
#include "../../literals.h"
#include "stage.h"

#include <algorithm>
#include <bit>

namespace XOS::Glsl::Detail {

/**
 * @brief Stops emission at a source location.
 * @param node Offending semantic node.
 * @param message Reason for rejecting this construct.
 * @throws Codegen::Diagnostic Always, with owned source coordinates.
 */
[[noreturn]] void Reject(const IrNode& node, const std::string& message) {
    /*
     * Copy mapped names while the frontend still owns the source strings.
     */
    const auto& loc = node.location_;
    throw Codegen::Diagnostic{
        message,
        loc.name_ ? *loc.name_ : Text::kEmpty,
        loc.string_,
        loc.line_,
        loc.column_,
        node.span_};
}

/**
 * @brief Reads a required semantic edge, resolving shared occurrences.
 * @param node Parent node.
 * @param role Required edge.
 * @return Borrowed operand.
 * @throws Codegen::Diagnostic If the edge is absent.
 */
const IrNode& Child(const IrNode& node, Role role) {
    if (const auto* child = node.GetChildTarget(role)) {
        return *child;
    }
    Reject(node, Message::kOperand);
}

/**
 * @brief Reads a resolved expression type.
 * @param node Expression node.
 * @return Borrowed type.
 * @throws Codegen::Diagnostic For an untyped statement.
 */
const IrType& Type(const IrNode& node) {
    if (!node.IsTyped()) {
        Reject(node, Message::kTypedExpression);
    }
    return static_cast<const IrTyped&>(node).type_;
}

/**
 * @brief Encodes a variable-length instruction in logical word order.
 * @param section Destination section.
 * @param opcode Core instruction number.
 * @param prefix Fixed prefix operands.
 * @param tail Remaining operands.
 * @throws Codegen::Diagnostic If the word count overflows its field.
 */
void Append(
    Words&                      section,
    Word                        opcode,
    std::initializer_list<Word> prefix,
    std::span<const Word>       tail) {
    /*
     * The count includes the instruction header itself.
     */
    const auto count = 1 + prefix.size() + tail.size();
    if (count > 0xffff) {
        throw Codegen::Diagnostic{Message::kInstructionLength, {}, 0, 0, 0, {}};
    }
    section.push_back((Word(count) << 16) | opcode);
    for (Word operand : prefix) {
        section.push_back(operand);
    }
    for (Word operand : tail) {
        section.push_back(operand);
    }
}

/**
 * @brief Appends an instruction with a fixed operand list.
 * @param section Destination section.
 * @param opcode Core instruction number.
 * @param operands Operands in specification order.
 */
void Emit(Words& section, Word opcode, std::initializer_list<Word> operands) {
    Append(section, opcode, operands, {});
}

/**
 * @brief Doubles the declaration table without moving any encoded instructions.
 * @param module Translation state with an empty or nearly full index.
 * @throws std::bad_alloc If the translation arena cannot grow.
 */
static void GrowDeclarations(Module& module) {
    constexpr std::size_t kInitialSlots = 64;
    const auto            size =
        module.declarations_.empty() ? kInitialSlots : module.declarations_.size() * 2;
    decltype(module.declarations_) slots(size, module.arena_);
    for (const auto& entry : module.declarations_) {
        if (!entry.second) {
            continue;
        }
        auto slot = entry.first & (size - 1);
        while (slots[slot].second) {
            slot = (slot + 1) & (size - 1);
        }
        slots[slot] = entry;
    }
    module.declarations_.swap(slots);
}

/**
 * @brief Interns a type or constant by its instruction and operands.
 * @param module Translation state.
 * @param opcode Type or constant opcode.
 * @param type Zero for types, otherwise the constant type ID.
 * @param operands Type parameters or constant payload.
 * @return Unique result ID.
 */
Word Intern(Module& module, Word opcode, Word type, std::span<const Word> operands) {
    /*
     * Keep the result type in the key so equal bit patterns never alias across types.
     */
    Word hash = opcode * 16777619u + type;
    for (const Word operand : operands) {
        hash = (hash ^ operand) * 16777619u;
    }
    /*
     * Fold high bits into the bucket index so literals separated by powers of two
     * do not all probe the same chain. A fingerprint never substitutes for equality.
     */
    hash ^= hash >> 16;
    auto& slots = module.declarations_;
    if (module.declaration_count_ * 4 >= slots.size() * 3) {
        GrowDeclarations(module);
    }
    const auto& words  = module.definitions_;
    const Word  prefix = type ? 3 : 2;
    const Word  header = (Word(prefix + operands.size()) << 16) | opcode;
    const auto  mask   = slots.size() - 1;
    auto        slot   = hash & mask;
    while (slots[slot].second) {
        const auto offset = slots[slot].second - 1;
        if (slots[slot].first == hash && words[offset] == header &&
            (!type || words[offset + 1] == type) &&
            std::equal(operands.begin(), operands.end(), words.begin() + offset + prefix)) {
            return words[offset + prefix - 1];
        }
        slot = (slot + 1) & mask;
    }
    if (words.size() >= UINT32_MAX) {
        Reject(*module.program_.GetRoot(), Message::kDefinitionSize);
    }
    slots[slot] = {hash, Word(words.size() + 1)};
    ++module.declaration_count_;
    const Word id = module.next_++;
    if (type) {
        Append(module.definitions_, opcode, {type, id}, operands);
    } else {
        Append(module.definitions_, opcode, {id}, operands);
    }
    return id;
}

/**
 * @brief Interns a fixed-arity type declaration.
 * @param module Translation state.
 * @param opcode Type instruction.
 * @param operands Type parameters.
 * @return Shared type ID.
 */
Word Declare(Module& module, Word opcode, std::initializer_list<Word> operands) {
    return Intern(module, opcode, 0, operands);
}

/**
 * @brief Writes a typed instruction into the current basic block.
 * @param module Translation state.
 * @param opcode Instruction opcode.
 * @param type Result type ID.
 * @param operands Value IDs or immediate operands.
 * @return Fresh result ID.
 */
Word Result(Module& module, Word opcode, Word type, std::span<const Word> operands) {
    /*
     * Each executable result has one definition even when operands repeat.
     */
    const Word id = module.next_++;
    Append(module.body_, opcode, {type, id}, operands);
    return id;
}

/**
 * @brief Emits a fixed-arity value operation.
 * @param module Translation state.
 * @param opcode Core opcode.
 * @param type Result type ID.
 * @param operands Instruction operands.
 * @return Fresh result ID.
 */
Word Value(Module& module, Word opcode, Word type, std::initializer_list<Word> operands) {
    return Result(module, opcode, type, operands);
}

/**
 * @brief Packs a null-terminated literal string with low bytes first.
 * @param module Translation workspace.
 * @param name ASCII name without the terminator.
 * @return Owned padded words.
 */
Words StringWords(const Module& module, std::string_view name) {
    /*
     * The final zero byte also needs storage for names divisible by four.
     */
    Words words(name.size() / 4 + 1, 0, module.arena_);
    for (std::size_t i = 0; i < name.size(); ++i) {
        words[i / 4] |= Word(name[i]) << ((i % 4) * 8);
    }
    return words;
}

/**
 * @brief Assembles a Vulkan SPIR-V module in logical layout order.
 * @param module Finished translation state.
 * @param output Caller storage reused after all fallible encoding steps.
 */
void Assemble(const Module& module, std::vector<Word>& output) {
    /*
     * Generator zero denotes an unregistered producer. The schema field is reserved.
     */
    Words words({0x07230203, module.version_, 0, module.next_, 0}, module.arena_);
    words.reserve(32 + module.interfaces_.size());
    Emit(words, kOpCapability, {kCapabilityShader});
    for (auto mask = module.capabilities_; mask; mask &= mask - 1) {
        Emit(words, kOpCapability, {Word(std::countr_zero(mask))});
    }
    for (auto mask = module.storage16_; mask; mask &= mask - 1) {
        Emit(words, kOpCapability, {kCapabilityStorageBuffer16 + Word(std::countr_zero(mask))});
    }
    /*
     * All capabilities must precede the first extension in logical layout.
     */
    const auto capability = [&](bool used, Word value) {
        if (used) {
            Emit(words, kOpCapability, {value});
        }
    };
    for (auto mask = module.storage8_; mask; mask &= mask - 1) {
        Emit(words, kOpCapability, {kCapabilityStorageBuffer8 + Word(std::countr_zero(mask))});
    }
    capability(module.draw_index_, kCapabilityDrawParameters);
    capability(module.view_index_, kCapabilityMultiView);
    capability(module.shading_rate_, kCapabilityFragmentShadingRateKHR);
    capability(module.viewport_mask_, kCapabilityShaderViewportMaskNV);
    capability(module.query_position_, kCapabilityRayQueryPositionFetchKHR);
    capability(module.ray_motion_, kCapabilityRayTracingMotionBlurNV);
    capability(module.ray_position_, kCapabilityRayTracingPositionFetchKHR);
    capability(module.ray_cull_, kCapabilityRayCullMaskKHR);
    capability(module.ray_query_, kCapabilityRayQueryKHR);
    capability(module.primitive_culling_, kCapabilityRayTraversalPrimitiveCullingKHR);
    capability(module.demote_, kCapabilityDemoteToHelperInvocation);
    const Word model     = Model(module, words);
    const auto extension = [&](bool used, std::string_view name) {
        if (used) {
            Append(words, kOpExtension, {}, StringWords(module, name));
        }
    };
    extension(module.ray_motion_, Text::kRayMotionExtension);
    extension(module.shading_rate_, Text::kFragmentRateExtension);
    extension(module.viewport_mask_, Text::kViewportMaskExtension);
    extension(module.storage8_ != 0, Text::kStorage8Extension);
    extension(module.ray_position_ || module.query_position_, Text::kRayPositionExtension);
    extension(module.ray_cull_, Text::kRayCullExtension);
    extension(module.ray_query_, Text::kRayQueryExtension);
    extension(module.demote_, Text::kDemoteExtension);
    extension(module.terminate_, Text::kTerminateExtension);
    if (module.storage16_ && module.version_ < kSpirv13) {
        Append(words, kOpExtension, {}, StringWords(module, Text::kStorage16Extension));
    }
    if (module.math_) {
        Append(words, kOpExtInstImport, {module.math_}, StringWords(module, Text::kGlslStd450));
    }
    Emit(words, kOpMemoryModel, {kAddressingLogical, kMemoryGLSL450});

    /*
     * Append the interface IDs after the padded entry name.
     */
    auto entry = StringWords(module, Text::kMain);
    entry.insert(entry.end(), module.interfaces_.begin(), module.interfaces_.end());
    Append(words, kOpEntryPoint, {model, module.main_}, entry);

    /*
     * Reserve once before replacing the caller's previous result.
     */
    const Words* sections[] = {
        &words,
        &module.modes_,
        &module.annotations_,
        &module.definitions_,
        &module.globals_,
        &module.functions_,
        &module.locals_,
        &module.body_};
    std::size_t count = 0;
    for (const auto* section : sections) {
        count += section->size();
    }
    output.reserve(count);
    output.clear();
    for (const auto* section : sections) {
        output.insert(output.end(), section->begin(), section->end());
    }
}

}
