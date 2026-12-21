/**
 * @file compiler.cc
 * @brief Select scalar instructions and recycle registers in dependency order.
 */

#include "compiler.h"
#include "scalar-math.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Fold literal arithmetic and encode the remaining typed dependencies.
 * @param op Device instruction.
 * @param a First input.
 * @param b Second input.
 * @param c Third input.
 * @param clamp Apply saturation to this operation alone.
 * @return Literal or virtual reference to the appended row.
 * @throws std::domain_error For nonfinite constant results or exhausted addresses.
 */
SvmValue SvmCompiler::Emit(SvmOp op, SvmValue a, SvmValue b, SvmValue c, bool clamp) {
    /*
     * Angular, path and distance sources have implicit hit inputs. A color return
     * must also survive literal folding when a split component is constant.
     */
    if (op >= SvmOp::ADD && op != SvmOp::INCIDENCE && op < SvmOp::RGB && !a.index() && !b.index() &&
        !c.index()) {
        const auto result =
            EvaluateScalarMath(op, std::get<float>(a), std::get<float>(b), std::get<float>(c));
        if (!std::isfinite(result)) {
            throw std::domain_error("nonfinite constant in material program");
        }
        return clamp ? std::clamp(result, 0.f, 1.f) : result;
    }
    if (code_.size() >= (1u << 24)) {
        throw std::domain_error("material program exceeds the exact float address range");
    }
    unsigned   flags  = static_cast<unsigned>(op) | (clamp ? kSvmSaturate : 0u);
    const auto encode = [&](SvmValue operand, unsigned mask) {
        if (const auto* index = std::get_if<unsigned>(&operand)) {
            flags |= mask;
            return static_cast<float>(*index);
        }
        return std::get<float>(operand);
    };
    const auto x = encode(a, kSvmFirst);
    const auto y = encode(b, kSvmSecond);
    const auto z = encode(c, kSvmThird);
    code_.emplace_back(static_cast<float>(flags), x, y, z);
    return static_cast<unsigned>(code_.size() - 1);
}

/**
 * @brief Reuse terminal inputs directly when combining surface closures.
 * @param root Virtual terminal of the preceding material layer.
 * @return Three references or literals without an intermediate RGB return.
 */
SvmChannels SvmCompiler::Components(unsigned root) const noexcept {
    const auto row   = code_[root];
    const auto flags = static_cast<unsigned>(row.x);
    if ((flags & kSvmOpMask) != static_cast<unsigned>(SvmOp::RGB)) {
        return {root, root, root};
    }

    /*
     * Preserve the distinction between register zero and literal zero.
     */
    const auto operand = [flags](unsigned mask, float value) -> SvmValue {
        return (flags & mask) ? SvmValue{static_cast<unsigned>(value)} : SvmValue{value};
    };
    return {operand(kSvmFirst, row.y), operand(kSvmSecond, row.z), operand(kSvmThird, row.w)};
}

/**
 * @brief Select the scalar fast path or join three independent outputs.
 * @param channels RGB components or repeated scalar.
 * @return Final virtual row for liveness analysis.
 * @throws std::domain_error When no more virtual rows are available.
 */
unsigned SvmCompiler::Terminal(const SvmChannels& channels) {
    if (channels[0] == channels[1] && channels[0] == channels[2]) {
        if (const auto* address = std::get_if<unsigned>(&channels[0])) {
            return *address;
        }
        /*
         * A split may select a constant channel from an otherwise varying
         * source. Preserve the scalar return type for later endpoint mapping.
         */
        if (code_.size() >= (1u << 24)) {
            throw std::domain_error("material program exceeds the exact float address range");
        }
        code_.emplace_back(float(SvmOp::ADD), std::get<float>(channels[0]), 0.f, 0.f);
        return static_cast<unsigned>(code_.size() - 1);
    }
    return std::get<unsigned>(Emit(SvmOp::RGB, channels[0], channels[1], channels[2]));
}

/**
 * @brief Emit only the selected output's dependencies and reuse lanes after their final reads.
 * @param root Virtual instruction producing the requested value.
 * @return Validated program for CPU and GPU execution.
 * @throws std::domain_error If the live set or the instruction count exceeds device limits.
 */
std::shared_ptr<const ShaderProgram> SvmCompiler::Finish(unsigned root) const {
    auto                  program = std::make_shared<ShaderProgram>();
    std::vector<unsigned> uses(root + 1);
    const auto            objectInput = [&](unsigned index) {
        return static_cast<unsigned>(code_[index].x) == static_cast<unsigned>(SvmOp::OBJECT_INPUT);
    };
    uses[root]     = 1;
    unsigned count = 0;
    for (auto i = root + 1; i-- > 0;) {
        if (!uses[i]) {
            continue;
        }
        if (i != root && objectInput(i)) {
            continue;
        }
        if (++count > ShaderProgram::kLimit) {
            throw std::domain_error("material program exceeds instruction budget");
        }
        const auto row   = code_[i];
        const auto flags = static_cast<unsigned>(row.x);
        if (flags & kSvmFirst) {
            ++uses[static_cast<unsigned>(row.y)];
        }
        if (flags & kSvmSecond) {
            ++uses[static_cast<unsigned>(row.z)];
        }
        if (flags & kSvmThird) {
            ++uses[static_cast<unsigned>(row.w)];
        }
    }

    /*
     * All sources are read before the destination write, including x*x+x.
     */
    program->rows_.reserve(count);
    program->layout_.reserve(4 * count);
    static_assert(ShaderProgram::kLanes <= 16);
    std::vector<unsigned> lanes(root + 1);
    unsigned              available = (1u << ShaderProgram::kLanes) - 1;
    for (unsigned i = 0; i <= root; ++i) {
        if (!uses[i] || (i != root && objectInput(i))) {
            continue;
        }
        auto       row   = code_[i];
        auto       flags = static_cast<unsigned>(row.x);
        const auto bind  = [&](unsigned component, unsigned index) {
            const auto field  = static_cast<ObjectField>(static_cast<unsigned>(code_[index].y));
            const auto offset = static_cast<unsigned>(program->rows_.size()) * 4 + component;
            const auto base =
                field == ObjectField::INSTANCE_ATTRIBUTE ? ObjectField::ATTRIBUTE : field;
            const auto source = ObjectOffset(base) + static_cast<unsigned>(code_[index].z);
            program->object_inputs_.emplace_back(offset, source);
            program->object_fields_ |= ObjectBit(field);
            row[component] = 0.f;
        };
        const auto read = [&](unsigned component, unsigned mask) {
            if (!(flags & mask)) {
                return;
            }
            const auto producer = static_cast<unsigned>(row[component]);
            if (objectInput(producer)) {
                flags &= ~mask;
                bind(component, producer);
                return;
            }
            if (--uses[producer] == 0) {
                available |= 1u << lanes[producer];
            }
            row[component] = float(lanes[producer]);
        };
        /*
         * A scalar connected directly to a terminal still needs a return
         * instruction. All other object reads occupy existing literal slots.
         */
        if (objectInput(i)) {
            flags = static_cast<unsigned>(SvmOp::ADD);
            bind(1, i);
            row.z = 0.f;
        } else {
            read(1, kSvmFirst);
            read(2, kSvmSecond);
            read(3, kSvmThird);
        }
        if (!available) {
            throw std::domain_error("material program exceeds register budget");
        }
        lanes[i] = std::countr_zero(available);
        available &= available - 1;
        const auto control = flags | (lanes[i] << kSvmDestinationShift);
        row.x              = static_cast<float>(control);
        program->rows_.push_back(row);
        if ((flags & kSvmOpMask) == static_cast<unsigned>(SvmOp::GEOMETRY) &&
            !(static_cast<unsigned>(code_[i].x) & kSvmFirst)) {
            program->geometry_fields_ |= 1u << static_cast<unsigned>(row.y);
        }

        /*
         * Register numbers select expression inputs in generated source. Uniform
         * operands are read from the row at draw time and cannot affect the key.
         */
        const unsigned first  = flags & kSvmFirst ? static_cast<unsigned>(row.y) : 0u;
        const unsigned second = flags & kSvmSecond ? static_cast<unsigned>(row.z) : 0u;
        const unsigned third  = flags & kSvmThird ? static_cast<unsigned>(row.w) : 0u;
        program->layout_.push_back(static_cast<char>(control & 255u));
        program->layout_.push_back(static_cast<char>(control >> 8));
        program->layout_.push_back(static_cast<char>(first | (second << 4)));
        program->layout_.push_back(static_cast<char>(third));
    }
    program->layout_hash_ = std::hash<std::string_view>{}(program->layout_);
    return program;
}

}
