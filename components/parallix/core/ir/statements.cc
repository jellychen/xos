/**
 * @file statements.cc
 * @brief Preserve graph evaluation order in scalar source targets.
 */

#include "statements.h"

#include "../dispatch.h"
#include "../host-angle.h"
#include "../nodes/atomic.h"
#include "../view-layout.h"

#include <array>
#include <csignal>
#include <stdexcept>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Emit a native binary64 expression in an LLVM host translation unit.
 * @param operation Checked math operation with its optional paired angle flag.
 * @param args One to three unpacked double expressions, in call order.
 * @return A C++ expression using native arithmetic and binary64 library calls.
 * @throws std::invalid_argument For an operation without a native implementation.
 */
std::string DoubleExpression(std::size_t operation, const std::array<std::string, 3>& args) {
    const auto& [x, y, z] = args;
    const auto op         = static_cast<Op>(operation & ~kPairedDoubleAngle);
#if defined(__APPLE__)
    if (operation & kPairedDoubleAngle) {
        return "__sincos_stret(" + x + (op == Op::COS ? ").cosine_" : ").sine_");
    }
#endif
    switch (op) {
    case Op::ADD:     return x + " + " + y;
    case Op::SUB:     return x + " - " + y;
    case Op::MUL:     return x + " * " + y;
    case Op::DIV:     return x + " / " + y;
    case Op::FMA:     return "__builtin_fma(" + x + ", " + y + ", " + z + ")";
    case Op::REM:     return "__builtin_fmod(" + x + ", " + y + ")";
    case Op::SQRT:    return "__builtin_sqrt(" + x + ")";
    case Op::ATAN2:   return "__builtin_atan2(" + x + ", " + y + ")";
    case Op::POW:     return "__builtin_pow(" + x + ", " + y + ")";
    case Op::ACOS:    return "__builtin_acos(unit64(" + x + "))";
    case Op::ASIN:    return "__builtin_asin(unit64(" + x + "))";
    case Op::ERFINV:  return "inverse_error64(" + x + ", false)";
    case Op::ERFCINV: return "inverse_error64(" + x + ", true)";
    case Op::SIN:     return "sin(" + x + ")";
    case Op::COS:     return "cos(" + x + ")";
    case Op::ATAN:    return "__builtin_atan(" + x + ")";
    case Op::CBRT:    return "__builtin_cbrt(" + x + ")";
    case Op::COSH:    return "__builtin_cosh(" + x + ")";
    case Op::ERF:     return "__builtin_erf(" + x + ")";
    case Op::ERFC:    return "__builtin_erfc(" + x + ")";
    case Op::EXP:     return "__builtin_exp(" + x + ")";
    case Op::LOG:     return "__builtin_log(" + x + ")";
    case Op::LOG10:   return "__builtin_log10(" + x + ")";
    case Op::LOG2:    return "__builtin_log2(" + x + ")";
    case Op::SINH:    return "__builtin_sinh(" + x + ")";
    case Op::TAN:     return "__builtin_tan(" + x + ")";
    case Op::TANH:    return "__builtin_tanh(" + x + ")";
    default:          throw std::invalid_argument("Unsupported LLVM binary64 function");
    }
}

}  // namespace

/**
 * @brief Lower scalar expressions and ordered blocks to a target function body.
 * @param kernel Validated graph without extension operations.
 * @param syntax Target-owned type and intrinsic spelling.
 * @return Numbered statements.
 * @throws std::invalid_argument For an unlowered extension.
 */
std::string EmitStatements(const Kernel& kernel, const Syntax& syntax) {
    /*
     * Generated identifiers depend only on instruction order. User binding
     * names never become target language tokens. OpenCL and Level Zero
     * both use OpenCL C scalar conversions and storage atomics.
     */
    const bool openCl =
        syntax.backend_ == Backend::OPENCL || syntax.backend_ == Backend::LEVEL_ZERO;
    std::string source;
    std::size_t depth = 1;
    const auto  nodes = kernel.Nodes();
    const auto  name  = [](std::size_t id) { return "v" + std::to_string(id); };
    const auto  emit  = [&](const std::string& line) {
        source.append(depth * 4, ' ');
        source += line + "\n";
    };

    /*
     * Function storage is private to the invocation. The LLVM outer loop
     * supplies its own worker storage across the lowered group phases.
     */
    if (kernel.ScratchWords() && syntax.backend_ != Backend::CPP_JIT_LLVM) {
        const auto size = std::to_string(kernel.ScratchWords());
        emit(
            syntax.inferred_ ? "var scratch: array<u32, " + size + ">;"
                             : std::string(syntax.index_) + " scratch[" + size + "];");
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node   = nodes[i];
        const auto& args   = node.inputs_;
        const auto  ref    = [&](std::size_t j) { return name(args[j]); };
        const auto  buffer = [&] {
            return "b" + std::to_string(nodes[args[0]].data_) + "[" + ref(1) + "]";
        };
        const auto call = [&](std::string_view op) { return std::string(op) + "(" + ref(0) + ")"; };

        /*
         * Most targets overload their scalar intrinsics. CUDA requires the
         * single-precision suffix for unary and binary math functions.
         */
        const auto intrinsic = [&](std::string_view operation) {
            /*
             * Retain independent rounding for scalar nodes. Only angular
             * sampling explicitly requests Darwin's paired reduction.
             */
            if (syntax.backend_ == Backend::CPP_JIT_LLVM && kernel.Math() == MathMode::WARP_CPU &&
                (operation == "sin" || operation == "cos")) {
#if defined(__APPLE__)
                if (node.data_ == kPairedAngle) {
                    return call("__sincosf_stret") + (operation == "sin" ? ".sine_" : ".cosine_");
                }
#endif
                return call(operation == "sin" ? "sinf" : "cosf");
            }
            std::string text = syntax.backend_ == Backend::CPP_JIT_LLVM ? "__builtin_" : "";
            text += std::string(operation) + std::string(syntax.suffix_) + "(" + ref(0);
            for (std::size_t j = 1; j < args.size(); ++j) {
                text += ", " + ref(j);
            }
            return text + ")";
        };
        const auto word = [&](std::size_t j) -> std::string {
            switch (syntax.backend_) {
            case Backend::LEVEL_ZERO:
            case Backend::OPENCL:       return "as_uint(" + ref(j) + ")";
            case Backend::HIP:
            case Backend::CUDA:         return "__float_as_uint(" + ref(j) + ")";
            case Backend::METAL:        return "as_type<uint>(" + ref(j) + ")";
            case Backend::WEBGPU:       return "bitcast<u32>(" + ref(j) + ")";
            case Backend::DIRECTX_12:   return "asuint(" + ref(j) + ")";
            case Backend::CPP_JIT_LLVM: return "__builtin_bit_cast(unsigned int, " + ref(j) + ")";
            default:                    throw std::invalid_argument("Unsupported bit cast target");
            }
        };
        const auto  self = name(i);
        std::string rhs;
        switch (node.op_) {
        case Op::BREAKPOINT:
            if (syntax.backend_ == Backend::CUDA) {
                emit("__brkpt();");
            } else if (syntax.backend_ == Backend::CPP_JIT_LLVM) {
#if defined(SIGTRAP)
                emit("raise(" + std::to_string(SIGTRAP) + ");");
#else
                emit("__builtin_debugtrap();");
#endif
            } else {
                throw std::invalid_argument("Device debugger breakpoint unavailable");
            }
            continue;
        case Op::INPUT:
        case Op::BUFFER:       continue;
        case Op::TABLE:        continue;
        case Op::UINT:         rhs = std::to_string(node.data_) + "u"; break;
        case Op::ARRAY_FIELD:
        case Op::ARRAY_EXTENT: {
            const auto field = node.op_ == Op::ARRAY_EXTENT ? kViewExtent + node.data_ : node.data_;
            const auto slot  = ViewOffset(kernel, nodes[args[0]].data_, field);
            rhs              = "launch_args[" + std::to_string(slot) + "]";
            break;
        }
        case Op::PADDED_EXTENT:
        case Op::EXTENT:        rhs = "launch_args[" + std::to_string(1 + node.data_) + "]"; break;
        case Op::TO_UINT:
            if (openCl) {
                rhs = call("convert_uint_rtz");
                break;
            }
            rhs =
                call(syntax.index_ == "unsigned int" ? "static_cast<unsigned int>" : syntax.index_);
            break;
        case Op::AS_UINT:     rhs = word(0); break;
        case Op::ATOMIC_LOAD: {
            const auto target = "a" + std::to_string(nodes[args[0]].data_) + "[" + ref(1) + "]";
            switch (syntax.backend_) {
            case Backend::LEVEL_ZERO:
            case Backend::OPENCL:     rhs = "atomic_add(&" + target + ", 0u)"; break;
            case Backend::HIP:
            case Backend::CUDA:       rhs = "atomicAdd(&" + target + ", 0u)"; break;
            case Backend::DIRECTX_12:
                emit("uint " + self + ";");
                emit("InterlockedAdd(" + target + ", 0u, " + self + ");");
                continue;
            case Backend::METAL:
                rhs = "atomic_load_explicit(&" + target + ", memory_order_relaxed)";
                break;
            case Backend::WEBGPU: rhs = "atomicLoad(&" + target + ")"; break;
            case Backend::CPP_JIT_LLVM:
                rhs = "__atomic_load_n(&" + target + ", __ATOMIC_RELAXED)";
                break;
            default: throw std::invalid_argument("Unsupported storage load target");
            }
            break;
        }
        case Op::AS_FLOAT:   rhs = call(syntax.bits_); break;
        case Op::TABLE_SIZE:
        case Op::READ_WORD:  {
            /*
             * Metadata descriptors contain a base word and a length. The final
             * sentinel handles invalid addresses without an out-of-bounds load.
             */
            const auto slot   = 5 + kernel.Parameters().size() + 2 * node.data_;
            const auto length = "launch_args[" + std::to_string(slot + 1) + "]";
            rhs               = length;
            if (node.op_ == Op::READ_WORD) {
                const auto base   = "launch_args[" + std::to_string(slot) + "]";
                const auto offset = syntax.inferred_ ? "min(" + ref(1) + ", " + length + ")"
                                                     : "(" + ref(1) + " < " + length + " ? " +
                                                           ref(1) + " : " + length + ")";
                rhs               = "launch_args[" + base + " + " + offset + "]";
            }
            break;
        }
        case Op::BIT_AND:       rhs = ref(0) + " & " + ref(1); break;
        case Op::BIT_OR:        rhs = ref(0) + " | " + ref(1); break;
        case Op::BIT_XOR:       rhs = ref(0) + " ^ " + ref(1); break;
        case Op::SHL:           rhs = ref(0) + " << (" + ref(1) + " & 31u)"; break;
        case Op::SHR:           rhs = ref(0) + " >> (" + ref(1) + " & 31u)"; break;
        case Op::ATOMIC_BUFFER: continue;
        case Op::ATOMIC:        {
            /*
             * Keep failed weak CAS attempts invisible to the kernel. Stop retrying
             * only on success or when another value has actually been observed.
             */
            const auto op     = static_cast<AtomicOp>(node.data_);
            const auto target = "a" + std::to_string(nodes[args[0]].data_) + "[" + ref(1) + "]";
            constexpr std::string_view kNames[] = {
                "Add", "Sub", "Min", "Max", "And", "Or", "Xor", "Exchange", "CompareExchange"};
            constexpr std::string_view kMetal[] = {
                "fetch_add",
                "fetch_sub",
                "fetch_min",
                "fetch_max",
                "fetch_and",
                "fetch_or",
                "fetch_xor",
                "exchange"};
            const auto action = std::string(kNames[node.data_]);
            if (syntax.backend_ == Backend::DIRECTX_12) {
                const auto command = op == AtomicOp::SUB ? "Add" : action;
                const auto value   = op == AtomicOp::SUB ? "0u - " + ref(2) : ref(2);
                emit("uint " + self + ";");
                emit(
                    "Interlocked" + command + "(" + target + ", " + value +
                    (op == AtomicOp::CAS ? ", " + ref(3) : "") + ", " + self + ");");
                continue;
            }
            if (syntax.backend_ == Backend::CPP_JIT_LLVM) {
                /*
                 * Clang atomics work directly on aligned unsigned storage.
                 * Compare-exchange leaves the observed word in its expected operand.
                 */
                if (op == AtomicOp::CAS) {
                    emit("unsigned int " + self + " = " + ref(2) + ";");
                    emit(
                        "__atomic_compare_exchange_n(&" + target + ", &" + self + ", " + ref(3) +
                        ", false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);");
                    continue;
                }
                constexpr std::string_view kAtomic[] = {
                    "fetch_add",
                    "fetch_sub",
                    "fetch_min",
                    "fetch_max",
                    "fetch_and",
                    "fetch_or",
                    "fetch_xor",
                    "exchange_n"};
                rhs = "__atomic_" + std::string(kAtomic[node.data_]) + "(&" + target + ", " +
                      ref(2) + ", __ATOMIC_RELAXED)";
                break;
            }
            if (openCl) {
                constexpr std::string_view kOpenCl[] = {
                    "add", "sub", "min", "max", "and", "or", "xor", "xchg", "cmpxchg"};
                rhs = "atomic_" + std::string(kOpenCl[node.data_]) + "(&" + target + ", " + ref(2) +
                      (op == AtomicOp::CAS ? ", " + ref(3) : "") + ")";
                break;
            }
            if (syntax.backend_ == Backend::CUDA || syntax.backend_ == Backend::HIP) {
                const auto command = op == AtomicOp::EXCHANGE ? "Exch"
                                     : op == AtomicOp::CAS    ? "CAS"
                                                              : action;
                rhs                = "atomic" + command + "(&" + target + ", " + ref(2) +
                                     (op == AtomicOp::CAS ? ", " + ref(3) : "") + ")";
                break;
            }
            if (syntax.backend_ == Backend::METAL) {
                if (op == AtomicOp::CAS) {
                    emit("uint " + self + " = " + ref(2) + ";");
                    emit(
                        "while (!atomic_compare_exchange_weak_explicit(&" + target + ", &" + self +
                        ", " + ref(3) + ", memory_order_relaxed, memory_order_relaxed) && " + self +
                        " == " + ref(2) + ") {}");
                    continue;
                }
                rhs = "atomic_" + std::string(kMetal[node.data_]) + "_explicit(&" + target + ", " +
                      ref(2) + ", memory_order_relaxed)";
                break;
            }
            if (op == AtomicOp::CAS) {
                emit("var " + self + " = " + ref(2) + ";");
                emit("loop {");
                ++depth;
                emit(
                    "let attempt = atomicCompareExchangeWeak(&" + target + ", " + ref(2) + ", " +
                    ref(3) + ");");
                emit(self + " = attempt.old_value;");
                emit("if (attempt.exchanged || " + self + " != " + ref(2) + ") { break; }");
                --depth;
                emit("}");
                continue;
            }
            rhs = "atomic" + action + "(&" + target + ", " + ref(2) + ")";
            break;
        }
        case Op::GROUP_STORE:   emit("group_words[" + ref(0) + "] = " + ref(1) + ";"); continue;
        case Op::GROUP_LOAD:    rhs = "group_words[" + ref(0) + "]"; break;
        case Op::GROUP_BARRIER:
        case Op::EXCHANGE:      {
            std::string barrier;
            switch (syntax.backend_) {
            case Backend::WEBGPU:     barrier = "workgroupBarrier();"; break;
            case Backend::LEVEL_ZERO:
            case Backend::OPENCL:     barrier = "barrier(CLK_LOCAL_MEM_FENCE);"; break;
            case Backend::HIP:
            case Backend::CUDA:       barrier = "__syncthreads();"; break;
            case Backend::METAL:
                barrier = "threadgroup_barrier(mem_flags::mem_threadgroup);";
                break;
            case Backend::DIRECTX_12: barrier = "GroupMemoryBarrierWithGroupSync();"; break;
            default:                  throw std::logic_error("CPU exchange requires group lowering");
            }
            if (node.op_ == Op::GROUP_BARRIER) {
                emit(barrier);
                continue;
            }
            const auto mask = std::to_string(kGroupSize - 1) + "u";
            emit("group_words[lane & " + mask + "] = " + ref(0) + ";");
            emit(barrier);
            const auto prefix = syntax.inferred_ ? "let" : std::string(syntax.index_);
            emit(prefix + " " + self + " = group_words[" + ref(1) + "];");
            emit(barrier);
            continue;
        }
        case Op::RELOAD:
            rhs = "scratch[" + std::to_string(node.data_) + "u + " + ref(0) + "]";
            break;
        case Op::SPILL:
            emit("scratch[" + std::to_string(node.data_) + "u + " + ref(0) + "] = " + ref(1) + ";");
            continue;
        case Op::TID:   rhs = "lane"; break;
        case Op::COUNT: rhs = "launch_args[0]"; break;
        case Op::CAST:  rhs = call(openCl ? "convert_float_rte" : syntax.scalar_); break;
        case Op::PARAM:
            rhs =
                std::string(syntax.bits_) + "(launch_args[" + std::to_string(node.data_ + 5) + "])";
            break;
        case Op::LITERAL:
            rhs = std::string(syntax.bits_) + "(" + std::to_string(node.data_) + "u)";
            break;
        case Op::LOAD:  rhs = buffer(); break;
        case Op::STORE: emit(buffer() + " = " + ref(2) + ";"); continue;
        case Op::GET:
        case Op::LOCAL: rhs = ref(0); break;
        case Op::SET:   emit(ref(0) + " = " + ref(1) + ";"); continue;
        case Op::ADD:   rhs = ref(0) + " + " + ref(1); break;
        case Op::SUB:   rhs = ref(0) + " - " + ref(1); break;
        case Op::MUL:   rhs = ref(0) + " * " + ref(1); break;
        case Op::FMA:
            rhs = intrinsic(syntax.backend_ == Backend::DIRECTX_12 ? "mad" : "fma");
            break;
        case Op::DIV:
        case Op::REM: {
            if (node.type_ == "f32") {
                rhs = ref(0) + " / " + ref(1);
                break;
            }
            const auto symbol = node.op_ == Op::DIV ? " / " : " % ";
            rhs = syntax.inferred_
                      ? "select(0u, " + ref(0) + symbol + "max(1u, " + ref(1) + "), " + ref(1) +
                            " != 0u)"
                      : "(" + ref(1) + " == 0u ? 0u : " + ref(0) + symbol + ref(1) + ")";
            break;
        }
        case Op::LT:
        case Op::LE:
            /*
             * Shared integer operands compare exactly. Retain floating
             * comparisons because an unordered NaN is not equal to itself.
             */
            if (args[0] == args[1] && nodes[args[0]].type_ == "u32") {
                rhs = node.op_ == Op::LE ? "true" : "false";
            } else {
                rhs = ref(0) + (node.op_ == Op::LE ? " <= " : " < ") + ref(1);
            }
            break;
        case Op::NEG: rhs = "-" + ref(0); break;
        case Op::ABS: rhs = call(syntax.absolute_); break;
        case Op::SIN: rhs = intrinsic("sin"); break;
        case Op::COS: rhs = intrinsic("cos"); break;
        case Op::SQRT:
            rhs = intrinsic(syntax.backend_ == Backend::WEBGPU ? "rounded_sqrt" : "sqrt");
            break;
        case Op::TRUNC: rhs = intrinsic("trunc"); break;
        case Op::FLOOR: rhs = intrinsic("floor"); break;
        case Op::CEIL:  rhs = intrinsic("ceil"); break;
        case Op::TAN:   rhs = intrinsic("tan"); break;
        case Op::ASIN:  rhs = intrinsic("asin"); break;
        case Op::ACOS:  rhs = intrinsic("acos"); break;
        case Op::ATAN:  rhs = intrinsic("atan"); break;
        case Op::SINH:  rhs = intrinsic("sinh"); break;
        case Op::COSH:  rhs = intrinsic("cosh"); break;
        case Op::TANH:  rhs = intrinsic("tanh"); break;
        case Op::ATAN2: rhs = intrinsic("atan2"); break;
        case Op::LOG10: rhs = intrinsic("log10"); break;
        case Op::ERF:   rhs = intrinsic("erf"); break;
        case Op::ERFC:  rhs = intrinsic("erfc"); break;
        case Op::ERFINV:
        case Op::ERFCINV:
            /*
             * The native entry receives this function pointer at launch.
             * No process addresses are embedded in generated source.
             */
            rhs = "inverse_error(" + ref(0) + (node.op_ == Op::ERFCINV ? ",true)" : ",false)");
            break;
        case Op::CBRT: throw std::logic_error("Unlowered math operation");
        case Op::POW:  rhs = intrinsic("pow"); break;
        case Op::EXP:  rhs = intrinsic("exp"); break;
        case Op::LOG:  rhs = intrinsic("log"); break;
        case Op::LOG2: rhs = intrinsic("log2"); break;
        case Op::MIN:
        case Op::MAX:
            rhs = std::string(node.op_ == Op::MIN ? syntax.minimum_ : syntax.maximum_) + "(" +
                  ref(0) + ", " + ref(1) + ")";
            break;
        case Op::SELECT:
            rhs = syntax.inferred_ ? "select(" + ref(2) + ", " + ref(1) + ", " + ref(0) + ")"
                                   : ref(0) + " ? " + ref(1) + " : " + ref(2);
            break;
        case Op::IF:
            emit("if (" + ref(0) + ") {");
            ++depth;
            continue;
        case Op::WHILE:
            emit(
                syntax.backend_ == Backend::DIRECTX_12 ? "[loop] while (true) {"
                                                       : "while (true) {");
            ++depth;
            continue;
        case Op::TEST: emit("if (!" + ref(0) + ") { break; }"); continue;
        case Op::LOOP:
            emit(
                "for (" + (syntax.inferred_ ? "var" : std::string(syntax.index_)) + " " + self +
                " = 0u; " + self + " < launch_args[0]; " + self + "++) {");
            ++depth;
            continue;
        case Op::END:
            --depth;
            emit("}");
            continue;
        case Op::CALL: {
            if (syntax.backend_ != Backend::CPP_JIT_LLVM || node.type_ != "f64" ||
                kernel.Math() != MathMode::WARP_CPU) {
                throw std::invalid_argument("Unsupported native binary64 call");
            }

            /*
             * Record exactly one evaluation. Adjacent word projections
             * can be folded away by LLVM across binary64 dependencies.
             */
            std::array<std::string, 3> operands;
            for (std::size_t j = 0; j < args.size(); j += 2) {
                operands.at(j / 2) = "unpack64(" + ref(j) + ", " + ref(j + 1) + ")";
            }
            const auto expression = DoubleExpression(node.data_, operands);
            emit(
                "const auto " + self + " = __builtin_bit_cast(unsigned long long, " + expression +
                ");");
            emit(
                "const unsigned int " + name(i + 1) + " = static_cast<unsigned int>(" + self +
                ");");
            emit(
                "const unsigned int " + name(i + 2) + " = static_cast<unsigned int>(" + self +
                " >> 32);");
            i += 2;
            continue;
        }
        case Op::RESOURCE:
        case Op::BLOCK_DIM:
        case Op::RESULT:    throw std::invalid_argument("Unlowered operation in source generator");
        }

        /*
         * Prefer signaling NaNs, breaking ties by operand order. Quiet without a floating
         * conversion. Materialize only one final result per operation.
         *
         * Also protect subtractions introduced by portable math lowering.
         * On Dawn the driver can otherwise simplify (a+b)-a to b, losing
         * the low-order correction even with strict shader math enabled.
         * Keep the rounded operand bits observable through the same NaN
         * selection used for user arithmetic.
         */
        const auto preserve =
            syntax.backend_ == Backend::WEBGPU && node.op_ == Op::SUB && node.type_ == "f32"
                ? 3u
                : node.nan_inputs_;
        if (preserve) {
            for (int j = 1; j >= 0; --j) {
                if (preserve & (1u << j)) {
                    const auto raw  = word(j);
                    auto       test = "((" + raw + " & 2147483647u) > 2139095040u)";
                    if (j == 0 && node.nan_inputs_ == 3) {
                        const auto other = word(1);
                        test = "(" + test + " && ((" + raw + " & 2147483647u) < 2143289344u || ((" +
                               other + " & 2147483647u) - 2139095041u) >= 4194303u))";
                    }
                    const auto quiet = std::string(syntax.bits_) + "(" + raw + " | 4194304u)";
                    rhs = syntax.inferred_ ? "select(" + rhs + ", " + quiet + ", " + test + ")"
                                           : "(" + test + " ? " + quiet + " : " + rhs + ")";
                }
            }
        }
        /*
         * Snapshot every read and intermediate before dependent stores. Only
         * explicitly declared locals may be reassigned inside a nested region.
         */
        const auto type =
            node.type_ == "bool"
                ? std::string_view("bool")
                : ((node.type_ == "u32" || node.type_ == "local<u32>") ? syntax.index_
                                                                       : syntax.scalar_);
        const auto prefix = syntax.inferred_ ? (node.op_ == Op::LOCAL ? "var" : "let") : type;
        emit(std::string(prefix) + " " + self + " = " + rhs + ";");
    }
    return source;
}

}  // namespace XOS::Parallix::Detail
