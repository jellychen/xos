/**
 * @file spirv.cc
 * @brief Emit SPIR-V 1.3 words directly for a Vulkan 1.1 compute pipeline.
 */

#include "spirv.h"

#include "../../core/nodes/atomic.h"
#include "../../core/view-layout.h"

#include <bit>
#include <initializer_list>
#include <stdexcept>

namespace XOS::Parallix::Vulkan {

namespace {
/**
 * @brief One SPIR-V word or module-local ID.
 */
using Word = std::uint32_t;

/**
 * @brief Ordered words of one logical module section.
 */
using Words = std::vector<Word>;

/**
 * @brief SPIR-V 1.3 instruction numbers used during expression and block lowering.
 */
enum Instruction : Word {
    /**
     * @brief Encode OpExtInst.
     */
    EXTINST = 12,

    /**
     * @brief Encode OpLoad.
     */
    LOAD = 61,

    /**
     * @brief Encode OpStore.
     */
    STORE = 62,

    /**
     * @brief Encode OpAccessChain.
     */
    ACCESSCHAIN = 65,

    /**
     * @brief Encode OpConvertFToU.
     */
    CONVERTFTOU = 109,

    /**
     * @brief Encode OpConvertUToF.
     */
    CONVERTUTOF = 112,

    /**
     * @brief Encode OpBitcast.
     */
    BITCAST = 124,

    /**
     * @brief Encode OpFNegate.
     */
    FNEGATE = 127,

    /**
     * @brief Encode OpIAdd.
     */
    IADD = 128,

    /**
     * @brief Encode OpFAdd.
     */
    FADD = 129,

    /**
     * @brief Encode OpFSub.
     */
    FSUB = 131,

    /**
     * @brief Encode OpFMul.
     */
    FMUL = 133,

    /**
     * @brief Encode OpFDiv.
     */
    FDIV = 136,

    /**
     * @brief Encode OpSelect.
     */
    SELECT = 169,

    /**
     * @brief Encode OpULessThan.
     */
    ULESSTHAN = 176,

    /**
     * @brief Encode OpFOrdLessThan.
     */
    FORDLESSTHAN = 184,

    /**
     * @brief Encode OpFOrdLessThanEqual.
     */
    FORDLESSTHANEQUAL = 188,

    /**
     * @brief Encode OpLoopMerge.
     */
    LOOPMERGE = 246,

    /**
     * @brief Encode OpSelectionMerge.
     */
    SELECTIONMERGE = 247,

    /**
     * @brief Encode OpLabel.
     */
    LABEL = 248,

    /**
     * @brief Encode OpBranch.
     */
    BRANCH = 249,

    /**
     * @brief Encode OpBranchConditional.
     */
    BRANCHCONDITIONAL = 250,
};

/**
 * @brief Write the instruction word count followed by operands in specification order.
 * @param section Module section receiving the instruction.
 * @param opcode SPIR-V opcode.
 * @param operands Instruction-specific operands excluding the header.
 */
void Emit(Words& section, Word opcode, std::initializer_list<Word> operands) {
    section.push_back((static_cast<Word>(operands.size() + 1) << 16) | opcode);
    section.insert(section.end(), operands);
}

}

/**
 * @brief Emit SPIR-V 1.3 words directly for a Vulkan 1.1 compute pipeline.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned module with entry main and storage descriptors in set zero.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
std::vector<std::uint32_t> Generate(const Kernel& kernel) {
    CheckSupport(kernel, "Vulkan");

    /*
     * Reserve low IDs for types and global variables. The logical layout places
     * annotations before types, constants and variables, followed by functions.
     */
    constexpr Word kVoid = 1, kBool = 2, kUint = 3, kFloat = 4, kVector = 5, kInput = 6,
                   kGlobal = 7;
    constexpr Word kFloats = 8, kUints = 9, kArray = 10, kMeta = 11, kBufferPtr = 12, kMetaPtr = 13;
    constexpr Word kFloatPtr = 14, kUintPtr = 15, kFunction = 16, kEntry = 17, kExt = 18,
                   kArgs       = 19;
    constexpr Word kLocalFloat = 20, kLocalUint = 21, kZero = 22, kOne = 23;
    Word           next = 24;
    Words          module{0x07230203, 0x00010300, 0, 0, 0};
    Words          declarations, body;

    /*
     * Shader capability, GLSL.std.450 import, Logical GLSL450 memory model,
     * GLCompute entry named main and its local workgroup size.
     */
    Emit(module, 17, {1});
    Emit(module, 11, {kExt, 0x4c534c47, 0x6474732e, 0x3035342e, 0});
    Emit(module, 14, {0, 1});
    Emit(module, 15, {5, kEntry, 0x6e69616d, 0, kGlobal});
    Emit(module, 16, {kEntry, 17, kernel.BlockSize(), 1, 1});

    /*
     * GlobalInvocationId and two std430 runtime-array block layouts. The
     * unsigned metadata block occupies the slot immediately after the arrays.
     */
    Emit(module, 71, {kGlobal, 11, 28});
    for (auto type : {kFloats, kUints}) {
        Emit(module, 71, {type, 6, 4});
    }
    for (auto type : {kArray, kMeta}) {
        Emit(module, 71, {type, 2});
        Emit(module, 72, {type, 0, 35, 0});
    }
    const auto bind = [&](Word id, Word slot, bool readOnly) {
        Emit(module, 71, {id, 34, 0});
        Emit(module, 71, {id, 33, slot});
        if (readOnly) {
            Emit(module, 71, {id, 24});
        }
    };
    bind(kArgs, static_cast<Word>(kernel.Buffers().size() + kernel.AtomicSlots()), true);

    /*
     * Type and constant declarations. StorageBuffer uses storage class 12,
     * function scratch uses 7, and the built-in input uses 1.
     */
    Emit(declarations, 19, {kVoid});
    Emit(declarations, 20, {kBool});
    Emit(declarations, 21, {kUint, 32, 0});
    Emit(declarations, 22, {kFloat, 32});
    Emit(declarations, 23, {kVector, kUint, 3});
    Emit(declarations, 32, {kInput, 1, kVector});
    Emit(declarations, 29, {kFloats, kFloat});
    Emit(declarations, 29, {kUints, kUint});
    Emit(declarations, 30, {kArray, kFloats});
    Emit(declarations, 30, {kMeta, kUints});
    Emit(declarations, 32, {kBufferPtr, 12, kArray});
    Emit(declarations, 32, {kMetaPtr, 12, kMeta});
    Emit(declarations, 32, {kFloatPtr, 12, kFloat});
    Emit(declarations, 32, {kUintPtr, 12, kUint});
    Emit(declarations, 32, {kLocalFloat, 7, kFloat});
    Emit(declarations, 32, {kLocalUint, 7, kUint});
    Emit(declarations, 33, {kFunction, kVoid});
    Emit(declarations, 43, {kUint, kZero, 0});
    Emit(declarations, 43, {kUint, kOne, 1});
    const Word magnitudeMask = next++, infinity = next++, quietBit = next++, signMask = next++;
    Emit(declarations, 43, {kUint, signMask, 0x80000000u});
    Emit(declarations, 43, {kUint, magnitudeMask, 0x7fffffffu});
    Emit(declarations, 43, {kUint, infinity, 0x7f800000u});
    Emit(declarations, 43, {kUint, quietBit, 0x00400000u});
    /*
     * Delimit the signaling NaN interval on magnitude bits.
     */
    const Word firstSignal = next++, signalCount = next++, lastSignal = next++;
    Emit(declarations, 43, {kUint, firstSignal, 0x7f800001u});
    Emit(declarations, 43, {kUint, signalCount, 0x003fffffu});
    Emit(declarations, 43, {kUint, lastSignal, 0x7fbfffffu});
    /*
     * The split-word conversion uses exactly representable powers of two.
     * Share its constants across all conversion sites in the module.
     */
    const Word halfBits = next++, halfMask = next++, halfScale = next++;
    Emit(declarations, 43, {kUint, halfBits, 16});
    Emit(declarations, 43, {kUint, halfMask, 65535});
    Emit(declarations, 43, {kFloat, halfScale, std::bit_cast<Word>(65536.0f)});
    Emit(declarations, 59, {kInput, kGlobal, 1});
    Emit(declarations, 59, {kMetaPtr, kArgs, 12});
    /*
     * A single workgroup array is reused after both sides of each exchange
     * have completed. AcquireRelease and WorkgroupMemory are 0x8 and 0x100.
     */
    const Word shared = next++, sharedWord = next++, scope = next++, semantics = next++,
               mask = next++;
    if (kernel.HasCollectives()) {
        const Word length = next++, array = next++, pointer = next++;
        Emit(declarations, 43, {kUint, length, kernel.GroupWords()});
        Emit(declarations, 43, {kUint, mask, kGroupSize - 1});
        Emit(declarations, 43, {kUint, scope, 2});
        Emit(declarations, 43, {kUint, semantics, 0x108});
        Emit(declarations, 28, {array, kUint, length});
        Emit(declarations, 32, {pointer, 4, array});
        Emit(declarations, 32, {sharedWord, 4, kUint});
        Emit(declarations, 59, {pointer, shared, 4});
    }
    Emit(body, 54, {kVoid, kEntry, 0, kFunction});
    Emit(body, LABEL, {next++});

    /*
     * Function variables must precede all executable instructions. Allocate
     * induction registers in the entry block even for nested loops.
     */
    const Word scratch = next++;
    if (kernel.ScratchWords()) {
        const Word length = next++, array = next++, pointer = next++;
        Emit(declarations, 43, {kUint, length, static_cast<Word>(kernel.ScratchWords())});
        Emit(declarations, 28, {array, kUint, length});
        Emit(declarations, 32, {pointer, 7, array});
        Emit(body, 59, {pointer, scratch, 7});
    }
    const auto nodes = kernel.Nodes();
    Words      ids(nodes.size()), locals(nodes.size()), merge(nodes.size()), step(nodes.size()),
        header(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto op = nodes[i].op_;
        if (op == Op::LOCAL || op == Op::LOOP) {
            locals[i] = next++;
            Emit(
                body,
                59,
                {op == Op::LOOP || nodes[i].type_ == "local<u32>" ? kLocalUint : kLocalFloat,
                 locals[i],
                 7});
        }
    }

    /*
     * Read exact integer coordinates and mask padded lanes before any array
     * access. A guarded region rejoins at a single function return.
     */
    const Word gid = next++, lane = next++, count = next++, valid = next++, start = next++,
               exit     = next++;
    const auto metadata = [&](Word offset, Word result) {
        const auto address = next++;
        Emit(body, ACCESSCHAIN, {kUintPtr, address, kArgs, kZero, offset});
        Emit(body, LOAD, {kUint, result, address});
    };
    Emit(body, LOAD, {kVector, gid, kGlobal});
    Emit(body, 81, {kUint, lane, gid, 0});
    metadata(kZero, count);
    if (!kernel.HasCollectives()) {
        Emit(body, ULESSTHAN, {kBool, valid, lane, count});
        Emit(body, SELECTIONMERGE, {exit, 0});
        Emit(body, BRANCHCONDITIONAL, {valid, start, exit});
        Emit(body, LABEL, {start});
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        const auto  op   = node.op_;
        const auto  data = static_cast<Word>(node.data_);
        const auto  arg  = [&](std::size_t index) { return ids[node.inputs_[index]]; };
        const auto  id   = next++;
        ids[i]           = id;

        /*
         * Reuse the same typed registers for numeric, local and select results.
         */
        const bool integer       = node.type_ == "u32";
        const Word resultType    = integer ? kUint : kFloat;
        const bool unsignedInput = !node.inputs_.empty() && nodes[node.inputs_[0]].type_ == "u32";
        /*
         * NoContraction keeps separately recorded arithmetic distinct across
         * drivers. On MoltenVK, marking the multiply itself can lower it to
         * fma(a,b,+0), losing negative zero. Protect the consuming add/sub.
         */
        if (!integer && (op == Op::ADD || op == Op::SUB || op == Op::DIV
#if !defined(__APPLE__)
                         || op == Op::MUL
#endif
                         )) {
            Emit(module, 71, {id, 42});
        }
        switch (op) {
        case Op::BREAKPOINT: throw std::invalid_argument("Vulkan debugger breakpoint unavailable");
        case Op::BUFFER:
        case Op::INPUT:
            bind(id, data, op == Op::INPUT);
            Emit(declarations, 59, {kBufferPtr, id, 12});
            break;
        case Op::TABLE:       break;
        case Op::TO_UINT:     Emit(body, CONVERTFTOU, {kUint, id, arg(0)}); break;
        case Op::AS_UINT:     Emit(body, BITCAST, {kUint, id, arg(0)}); break;
        case Op::ATOMIC_LOAD: {
            const auto pointer = next++;
            Emit(body, ACCESSCHAIN, {kUintPtr, pointer, arg(0), kZero, arg(1)});
            Emit(body, 227, {kUint, id, pointer, kOne, kZero});
            break;
        }
        case Op::AS_FLOAT:     Emit(body, BITCAST, {kFloat, id, arg(0)}); break;
        case Op::UINT:         Emit(declarations, 43, {kUint, id, data}); break;
        case Op::ARRAY_FIELD:
        case Op::ARRAY_EXTENT: {
            const auto field  = op == Op::ARRAY_EXTENT ? Detail::kViewExtent + data : data;
            const auto offset = next++;
            const auto slot   = nodes[node.inputs_[0]].data_;
            Emit(declarations, 43, {kUint, offset, Detail::ViewOffset(kernel, slot, field)});
            metadata(offset, id);
            break;
        }
        case Op::EXTENT:
        case Op::PADDED_EXTENT:
        case Op::TABLE_SIZE:
        case Op::READ_WORD:     {
            const auto descriptor = 5u + static_cast<Word>(kernel.Parameters().size()) + data * 2;
            const auto offset     = next++;
            if (op == Op::EXTENT || op == Op::PADDED_EXTENT) {
                Emit(declarations, 43, {kUint, offset, data + 1});
                metadata(offset, id);
            } else {
                Emit(declarations, 43, {kUint, offset, descriptor + 1});
                if (op == Op::TABLE_SIZE) {
                    metadata(offset, id);
                    break;
                }
                const Word length = next++, baseOffset = next++, base = next++, safe = next++,
                           address = next++;
                metadata(offset, length);
                Emit(declarations, 43, {kUint, baseOffset, descriptor});
                metadata(baseOffset, base);
                Emit(body, EXTINST, {kUint, safe, kExt, 38, arg(1), length});
                Emit(body, IADD, {kUint, address, base, safe});
                metadata(address, id);
            }
            break;
        }
        case Op::SHL:
        case Op::SHR: {
            const Word mask = next++, shift = next++;
            Emit(declarations, 43, {kUint, mask, 31});
            Emit(body, 199, {kUint, shift, arg(1), mask});
            Emit(body, op == Op::SHL ? 196u : 194u, {kUint, id, arg(0), shift});
            break;
        }
        case Op::BIT_AND: Emit(body, 199, {kUint, id, arg(0), arg(1)}); break;
        case Op::BIT_OR:  Emit(body, 197, {kUint, id, arg(0), arg(1)}); break;
        case Op::BIT_XOR: Emit(body, 198, {kUint, id, arg(0), arg(1)}); break;
        case Op::ATOMIC_BUFFER:
            bind(id, static_cast<Word>(kernel.Buffers().size()) + data, false);
            Emit(declarations, 59, {kMetaPtr, id, 12});
            break;
        case Op::ATOMIC: {
            /*
             * Device scope is one and relaxed semantics are zero. SPIR-V orders the
             * replacement before the comparator for OpAtomicCompareExchange.
             */
            constexpr Word kOpcodes[] = {234, 235, 237, 239, 240, 241, 242, 229, 230};
            const auto     pointer    = next++;
            Emit(body, ACCESSCHAIN, {kUintPtr, pointer, arg(0), kZero, arg(1)});
            if (static_cast<AtomicOp>(data) == AtomicOp::CAS) {
                Emit(
                    body, kOpcodes[data], {kUint, id, pointer, kOne, kZero, kZero, arg(3), arg(2)});
            } else {
                Emit(body, kOpcodes[data], {kUint, id, pointer, kOne, kZero, arg(2)});
            }
            break;
        }
        case Op::GROUP_BARRIER: Emit(body, 224, {scope, scope, semantics}); break;
        case Op::GROUP_STORE:
        case Op::GROUP_LOAD:    {
            const Word pointer = next++;
            Emit(body, ACCESSCHAIN, {sharedWord, pointer, shared, arg(0)});
            if (op == Op::GROUP_LOAD) {
                Emit(body, LOAD, {kUint, id, pointer});
            } else {
                Emit(body, STORE, {pointer, arg(1)});
            }
            break;
        }
        case Op::EXCHANGE: {
            const Word local = next++, dst = next++, src = next++;
            Emit(body, 199, {kUint, local, lane, mask});
            Emit(body, ACCESSCHAIN, {sharedWord, dst, shared, local});
            Emit(body, STORE, {dst, arg(0)});
            Emit(body, 224, {scope, scope, semantics});
            Emit(body, ACCESSCHAIN, {sharedWord, src, shared, arg(1)});
            Emit(body, LOAD, {kUint, id, src});
            Emit(body, 224, {scope, scope, semantics});
            break;
        }
        case Op::RELOAD:
        case Op::SPILL:  {
            /*
             * The array lives in Function storage. A private word address
             * combines a checked dynamic index with a static allocation base.
             */
            Word index = arg(0);
            if (data) {
                const Word offset = next++;
                index             = next++;
                Emit(declarations, 43, {kUint, offset, data});
                Emit(body, IADD, {kUint, index, offset, arg(0)});
            }
            const Word address = next++;
            Emit(body, ACCESSCHAIN, {kLocalUint, address, scratch, index});
            if (op == Op::RELOAD) {
                Emit(body, LOAD, {kUint, id, address});
            } else {
                Emit(body, STORE, {address, arg(1)});
            }
            break;
        }
        case Op::TID:     ids[i] = lane; break;
        case Op::COUNT:   ids[i] = count; break;
        case Op::LITERAL: Emit(declarations, 43, {kFloat, id, data}); break;
        case Op::PARAM:   {
            const Word offset = next++, bits = next++;
            Emit(declarations, 43, {kUint, offset, data + 5});
            metadata(offset, bits);
            Emit(body, BITCAST, {kFloat, id, bits});
            break;
        }
        case Op::LOAD:
        case Op::STORE: {
            const auto pointer = next++;
            Emit(body, ACCESSCHAIN, {kFloatPtr, pointer, arg(0), kZero, arg(1)});
            if (op == Op::LOAD) {
                Emit(body, LOAD, {kFloat, id, pointer});
            } else {
                Emit(body, STORE, {pointer, arg(2)});
            }
            break;
        }
        case Op::CAST: {
            /*
             * A native OpConvertUToF can round twice on high-bit inputs
             * (SwiftShader, 0xded5248f). Both halves and the scaled upper
             * half are exact binary32 values. Only the final sum rounds.
             */
            const Word lo = next++, hi = next++, low = next++, high = next++, scaled = next++;
            Emit(body, 199, {kUint, lo, arg(0), halfMask});
            Emit(body, 194, {kUint, hi, arg(0), halfBits});
            Emit(body, CONVERTUTOF, {kFloat, low, lo});
            Emit(body, CONVERTUTOF, {kFloat, high, hi});
            Emit(body, FMUL, {kFloat, scaled, high, halfScale});
            Emit(body, FADD, {kFloat, id, scaled, low});
            break;
        }
        case Op::NEG: Emit(body, FNEGATE, {kFloat, id, arg(0)}); break;
        case Op::ADD: Emit(body, integer ? IADD : FADD, {resultType, id, arg(0), arg(1)}); break;
        case Op::SUB: Emit(body, integer ? 130u : FSUB, {resultType, id, arg(0), arg(1)}); break;
        case Op::MUL: Emit(body, integer ? 132u : FMUL, {resultType, id, arg(0), arg(1)}); break;
        case Op::FMA:
            /*
             * GLSL.std.450 Fma is explicit even when contraction of
             * ordinary multiply and add instructions is disabled.
             */
            Emit(body, EXTINST, {kFloat, id, kExt, 50, arg(0), arg(1), arg(2)});
            break;
        case Op::DIV:
        case Op::REM: {
            if (!integer) {
                Emit(body, FDIV, {kFloat, id, arg(0), arg(1)});
                break;
            }

            /*
             * Workgroup coordinates commonly split a lane by a power of two.
             * Emit a shift or mask directly, without a guarded integer divide.
             */
            const auto& divisor = nodes[node.inputs_[1]];
            const auto  width   = static_cast<Word>(divisor.data_);
            if (divisor.op_ == Op::UINT && std::has_single_bit(width)) {
                const auto literal = next++;
                const auto operand =
                    op == Op::DIV ? static_cast<Word>(std::countr_zero(width)) : width - 1;
                Emit(declarations, 43, {kUint, literal, operand});
                Emit(body, op == Op::DIV ? 194u : 199u, {kUint, id, arg(0), literal});
                break;
            }

            /*
             * Do not execute a division with zero even on the discarded arm of OpSelect.
             */
            const Word zero = next++, safe = next++, result = next++;
            Emit(body, 170, {kBool, zero, arg(1), kZero});
            Emit(body, SELECT, {kUint, safe, zero, kOne, arg(1)});
            Emit(body, op == Op::DIV ? 134u : 137u, {kUint, result, arg(0), safe});
            Emit(body, SELECT, {kUint, id, zero, kZero, result});
            break;
        }
        case Op::LT:
            Emit(body, unsignedInput ? ULESSTHAN : FORDLESSTHAN, {kBool, id, arg(0), arg(1)});
            break;
        case Op::LE:
            Emit(body, unsignedInput ? 178u : FORDLESSTHANEQUAL, {kBool, id, arg(0), arg(1)});
            break;
        case Op::SELECT:  Emit(body, SELECT, {resultType, id, arg(0), arg(1), arg(2)}); break;
        case Op::ABS:     Emit(body, EXTINST, {kFloat, id, kExt, 4, arg(0)}); break;
        case Op::SIN:     Emit(body, EXTINST, {kFloat, id, kExt, 13, arg(0)}); break;
        case Op::COS:     Emit(body, EXTINST, {kFloat, id, kExt, 14, arg(0)}); break;
        case Op::SQRT:    Emit(body, EXTINST, {kFloat, id, kExt, 31, arg(0)}); break;
        case Op::TRUNC:   Emit(body, EXTINST, {kFloat, id, kExt, 3, arg(0)}); break;
        case Op::FLOOR:   Emit(body, EXTINST, {kFloat, id, kExt, 8, arg(0)}); break;
        case Op::CEIL:    Emit(body, EXTINST, {kFloat, id, kExt, 9, arg(0)}); break;
        case Op::TAN:     Emit(body, EXTINST, {kFloat, id, kExt, 15, arg(0)}); break;
        case Op::ASIN:    Emit(body, EXTINST, {kFloat, id, kExt, 16, arg(0)}); break;
        case Op::ACOS:    Emit(body, EXTINST, {kFloat, id, kExt, 17, arg(0)}); break;
        case Op::ATAN:    Emit(body, EXTINST, {kFloat, id, kExt, 18, arg(0)}); break;
        case Op::SINH:    Emit(body, EXTINST, {kFloat, id, kExt, 19, arg(0)}); break;
        case Op::COSH:    Emit(body, EXTINST, {kFloat, id, kExt, 20, arg(0)}); break;
        case Op::TANH:    Emit(body, EXTINST, {kFloat, id, kExt, 21, arg(0)}); break;
        case Op::ATAN2:   Emit(body, EXTINST, {kFloat, id, kExt, 25, arg(0), arg(1)}); break;
        case Op::LOG10:
        case Op::ERF:
        case Op::ERFC:
        case Op::ERFINV:
        case Op::ERFCINV:
        case Op::CBRT:    throw std::logic_error("Unlowered math operation");
        case Op::POW:     Emit(body, EXTINST, {kFloat, id, kExt, 26, arg(0), arg(1)}); break;
        case Op::EXP:     Emit(body, EXTINST, {kFloat, id, kExt, 27, arg(0)}); break;
        case Op::LOG:     Emit(body, EXTINST, {kFloat, id, kExt, 28, arg(0)}); break;
        case Op::LOG2:    Emit(body, EXTINST, {kFloat, id, kExt, 30, arg(0)}); break;
        case Op::MIN:     Emit(body, EXTINST, {kFloat, id, kExt, 37, arg(0), arg(1)}); break;
        case Op::MAX:     Emit(body, EXTINST, {kFloat, id, kExt, 40, arg(0), arg(1)}); break;
        case Op::LOCAL:
            ids[i] = locals[i];
            Emit(body, STORE, {locals[i], arg(0)});
            break;
        case Op::GET: Emit(body, LOAD, {resultType, id, arg(0)}); break;
        case Op::SET: Emit(body, STORE, {arg(0), arg(1)}); break;
        case Op::IF:
            merge[i] = next++;
            Emit(body, SELECTIONMERGE, {merge[i], 0});
            Emit(body, BRANCHCONDITIONAL, {arg(0), id, merge[i]});
            Emit(body, LABEL, {id});
            break;
        case Op::WHILE:

            /*
             * Condition builders may contain nested selection regions. Keep
             * those regions between the loop header and the predicate branch.
             */
            header[i] = next++;
            step[i]   = next++;
            merge[i]  = next++;
            Emit(body, BRANCH, {header[i]});
            Emit(body, LABEL, {header[i]});
            Emit(body, LOOPMERGE, {merge[i], step[i], 0});
            Emit(body, BRANCH, {id});
            Emit(body, LABEL, {id});
            break;
        case Op::TEST:
            Emit(body, BRANCHCONDITIONAL, {arg(0), id, merge[data]});
            Emit(body, LABEL, {id});
            break;
        case Op::LOOP: {
            /*
             * Keep the condition in the loop header so the index dominates
             * both the body and the continue target.
             */
            const Word test = next++, enter = next++;
            header[i] = next++;
            step[i]   = next++;
            merge[i]  = next++;
            Emit(body, STORE, {locals[i], kZero});
            Emit(body, BRANCH, {header[i]});
            Emit(body, LABEL, {header[i]});
            Emit(body, LOAD, {kUint, id, locals[i]});
            Emit(body, ULESSTHAN, {kBool, test, id, count});
            Emit(body, LOOPMERGE, {merge[i], step[i], 0});
            Emit(body, BRANCHCONDITIONAL, {test, enter, merge[i]});
            Emit(body, LABEL, {enter});
            break;
        }
        case Op::END:
            if (nodes[data].op_ == Op::WHILE) {
                Emit(body, BRANCH, {step[data]});
                Emit(body, LABEL, {step[data]});
                Emit(body, BRANCH, {header[data]});
            } else if (nodes[data].op_ == Op::LOOP) {
                Emit(body, BRANCH, {step[data]});
                Emit(body, LABEL, {step[data]});
                Emit(body, IADD, {kUint, id, ids[data], kOne});
                Emit(body, STORE, {locals[data], id});
                Emit(body, BRANCH, {header[data]});
            } else {
                Emit(body, BRANCH, {merge[data]});
            }
            Emit(body, LABEL, {merge[data]});
            break;
        case Op::RESOURCE:
        case Op::CALL:
        case Op::BLOCK_DIM:
        case Op::RESULT:    throw std::invalid_argument("Unlowered SPIR-V operation");
        }
        /*
         * Some Vulkan compilers fold a literal zero times a finite value
         * to positive zero. Preserve the XOR of the operand signs, even
         * inside axis-aligned rotations. Leave 0 * infinity and NaNs to
         * the native operation and the payload rule below.
         */
        if (op == Op::MUL && !integer) {
            for (unsigned j = 0; j < 2; ++j) {
                const auto& literal = nodes[node.inputs_[j]];
                if (literal.op_ != Op::LITERAL || (literal.data_ & 0x7fffffffu)) {
                    continue;
                }
                const Word raw = next++, magnitude = next++, finite = next++;
                Emit(body, BITCAST, {kUint, raw, arg(1 - j)});
                Emit(body, 199, {kUint, magnitude, raw, magnitudeMask});
                Emit(body, ULESSTHAN, {kBool, finite, magnitude, infinity});
                Word sign = next++;
                Emit(body, 199, {kUint, sign, raw, signMask});
                if (literal.data_) {
                    const auto flipped = next++;
                    Emit(body, 198, {kUint, flipped, sign, signMask});
                    sign = flipped;
                }
                const Word zero = next++, selected = next++;
                Emit(body, BITCAST, {kFloat, zero, sign});
                Emit(body, SELECT, {kFloat, selected, finite, zero, id});
                ids[i] = selected;
                break;
            }
        }
        /*
         * A native result may have canonicalized the NaN. Restore the
         * sign and payload before any subsequent node reads its ID.
         */
        if (node.nan_inputs_) {
            Word rightMagnitude = 0, rightPayload = 0;
            for (int j = 1; j >= 0; --j) {
                if (node.nan_inputs_ & (1u << j)) {
                    const Word raw = next++, magnitude = next++, nan = next++, quiet = next++,
                               input = next++, selected = next++;
                    Emit(body, BITCAST, {kUint, raw, arg(j)});
                    Emit(body, 199, {kUint, magnitude, raw, magnitudeMask});
                    Emit(body, ULESSTHAN, {kBool, nan, infinity, magnitude});
                    Emit(body, 197, {kUint, quiet, raw, quietBit});
                    Emit(body, BITCAST, {kFloat, input, quiet});
                    Emit(body, SELECT, {kFloat, selected, nan, input, ids[i]});
                    ids[i] = selected;
                    /*
                     * Choose the second signaling payload over a first
                     * quiet one, matching the scalar interpreter.
                     */
                    if (j == 1) {
                        rightMagnitude = magnitude;
                        rightPayload   = input;
                    } else if (rightMagnitude) {
                        const Word delta = next++, signal = next++, firstQuiet = next++;
                        const Word priority = next++, result = next++;
                        Emit(body, 130, {kUint, delta, rightMagnitude, firstSignal});
                        Emit(body, ULESSTHAN, {kBool, signal, delta, signalCount});
                        Emit(body, ULESSTHAN, {kBool, firstQuiet, lastSignal, magnitude});
                        Emit(body, 167, {kBool, priority, firstQuiet, signal});
                        Emit(body, SELECT, {kFloat, result, priority, rightPayload, selected});
                        ids[i] = result;
                    }
                }
            }
        }
    }

    /*
     * Close the launch guard, patch the ID bound and concatenate sections.
     */
    Emit(body, BRANCH, {exit});
    Emit(body, LABEL, {exit});
    Emit(body, 253, {});
    Emit(body, 56, {});
    module[3] = next;
    module.insert(module.end(), declarations.begin(), declarations.end());
    module.insert(module.end(), body.begin(), body.end());
    return module;
}

}  // namespace XOS::Parallix::Vulkan
