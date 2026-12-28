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
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Reindex texture reads before allocating the reachable closure programs.
 * @param roots All surviving virtual weight and material terminals.
 * @param count Number of texture views interned during graph traversal.
 * @param implicit Receives the number of views that need a default UV sample.
 * @return Original view indices in the order of the compact table.
 */
std::vector<unsigned> SvmCompiler::CompactMasks(
    std::span<const unsigned> roots,
    std::size_t               count,
    std::size_t&              implicit) {
    implicit = 0;
    if (roots.empty()) {
        return {};
    }

    /*
     * Virtual operands point strictly backwards. A single reverse pass
     * marks the union of the terminals without revisiting shared inputs.
     */
    std::vector<bool>     live(code_.size());
    std::vector<unsigned> slots(count);
    for (const auto root : roots) {
        live[root] = true;
    }
    for (auto i = code_.size(); i-- > 0;) {
        if (!live[i]) {
            continue;
        }
        const auto& row   = code_[i];
        const auto  flags = static_cast<unsigned>(row.x);
        if (ray_depth_ && (flags & kSvmOpMask) == unsigned(SvmOp::RAYCAST)) {
            slots[*ray_depth_] |= 2u;
        }
        if (ReadsImageView(flags)) {
            /*
             * A view can be used in both modes. Keep it once in the
             * prefiltered prefix whenever an implicit read survives.
             */
            slots[unsigned(row.y)] |= (flags & kSvmOpMask) == unsigned(SvmOp::MASK) ? 1u : 2u;
        }
        for (unsigned lane = 0; lane < 3; ++lane) {
            if (flags & (kSvmFirst << lane)) {
                live[unsigned(row[lane + 1])] = true;
            }
        }
    }

    /*
     * Keep stable order inside each group. Explicit-only reads bypass
     * the CPU hit prologue and share a single entry across every UV.
     */
    std::vector<unsigned> retained;
    retained.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        if (slots[i] & 1u) {
            retained.push_back(i);
        }
    }
    implicit = retained.size();
    for (unsigned i = 0; i < count; ++i) {
        if (slots[i] == 2u) {
            retained.push_back(i);
        }
    }

    /*
     * A permutation may be needed even if every view survived.
     * Remap only unpublished rows, before register allocation.
     */
    bool changed = false;
    for (unsigned i = 0; i < retained.size(); ++i) {
        slots[retained[i]] = i;
        changed |= retained[i] != i;
    }
    if (changed) {
        if (ray_depth_) {
            ray_depth_ = slots[*ray_depth_];
        }
        for (std::size_t i = 0; i < code_.size(); ++i) {
            auto& row = code_[i];
            if (live[i] && ReadsImageView(unsigned(row.x))) {
                row.y = float(slots[unsigned(row.y)]);
            }
        }
    }
    return retained;
}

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
    const bool arithmetic = op >= SvmOp::ADD && op != SvmOp::INCIDENCE && op < SvmOp::RGB;
    const bool color      = op >= SvmOp::GAMMA && op <= SvmOp::HSV_BLUE;
    if ((arithmetic || color) && !a.index() && !b.index() && !c.index()) {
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
 * @brief Keep both vector operands live through scheduling using private producer rows.
 * @param position World origin.
 * @param direction World direction, including its authored magnitude.
 * @param length Maximum ray parameter.
 * @param output Scalar component selector from zero through five.
 * @param onlyLocal Limit the search to the shading object instance.
 * @param depth Camera texture index for raster shading, absent for tracing.
 * @return Virtual address of this output component.
 * @throws std::domain_error When the instruction address range is exhausted.
 */
SvmValue SvmCompiler::Raycast(
    const SvmChannels&      position,
    const SvmChannels&      direction,
    SvmValue                length,
    unsigned                output,
    bool                    onlyLocal,
    std::optional<unsigned> depth) {
    ray_depth_ = depth;
    /*
     * Only the virtual control word uses the destination bits for metadata.
     * Keep the two vector writes private to this scalar result so a dead
     * socket eliminates the entire packet, even for nested queries.
     */
    const auto origin = Emit(SvmOp::RAYCAST, position[0], position[1], position[2], true);
    const auto axis   = Emit(SvmOp::RAYCAST, direction[0], direction[1], direction[2], true);
    code_.back().x += float(1u << kSvmDestinationShift);
    const auto result = Emit(SvmOp::RAYCAST, length, origin, axis);
    code_.back().x += float((output | (onlyLocal ? 8u : 0u)) << kSvmDestinationShift);
    return result;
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

namespace {

/**
 * @brief Enumerate the distinct register inputs of an instruction, highest pressure first.
 * @param row Instruction with virtual register references.
 * @param pressure Live subtree estimates. Zero denotes an immediate or a scheduled producer.
 * @return Up to three indices followed by a sentinel equal to the size of the input table.
 */
[[nodiscard]] std::array<unsigned, 3> OrderedInputs(
    glm::vec4                 row,
    std::span<const unsigned> pressure) noexcept {
    const auto              end = static_cast<unsigned>(pressure.size());
    std::array<unsigned, 3> sources{end, end, end};
    unsigned                count = 0;
    const auto              flags = static_cast<unsigned>(row.x);
    for (unsigned lane = 0; lane < 3; ++lane) {
        if (!(flags & (kSvmFirst << lane))) {
            continue;
        }
        const auto index = static_cast<unsigned>(row[lane + 1]);
        if (!pressure[index] || index == sources[0] || index == sources[1]) {
            continue;
        }
        /*
         * Preserve operand order on ties. Neither the immediate values
         * nor the addresses of pool nodes enter the scheduling decision.
         */
        auto slot = count++;
        while (slot > 0 && pressure[index] > pressure[sources[slot - 1]]) {
            sources[slot] = sources[slot - 1];
            --slot;
        }
        sources[slot] = index;
    }
    return sources;
}

/**
 * @brief Reorder independent branches when publishing them in pool order runs out of lanes.
 * @param code Immutable instructions in dependency order up to and including the root.
 * @param uses Downstream use counts for this terminal only.
 * @param pressure Zeroed physical lane table borrowed before allocation.
 * @return A postorder with each reachable instruction emitted once.
 */
[[nodiscard]] std::vector<unsigned> Schedule(
    std::span<const glm::vec4> code,
    std::span<const unsigned>  uses,
    std::span<unsigned>        pressure) {
    /*
     * The k-th subtree starts with k earlier results still live. Visit
     * larger subtrees first. Bound object fields consume no device lanes.
     */
    for (unsigned i = 0; i < code.size(); ++i) {
        if (!uses[i] || static_cast<unsigned>(code[i].x) == unsigned(SvmOp::OBJECT_INPUT)) {
            continue;
        }
        unsigned retained = 0;
        pressure[i]       = 1;
        for (const auto source : OrderedInputs(code[i], pressure)) {
            if (source == pressure.size()) {
                break;
            }
            pressure[i] = std::max(pressure[i], pressure[source] + retained);
            ++retained;
        }
    }

    /*
     * The instruction limit bounds the recursion depth. Shared expressions
     * keep their original virtual identities, so every later read observes
     * the same result even when several sockets reference one producer.
     */
    std::vector<unsigned> order;
    const auto            visit = [&](const auto& self, unsigned index) -> void {
        if (!pressure[index]) {
            return;
        }
        for (const auto source : OrderedInputs(code[index], pressure)) {
            if (source == pressure.size()) {
                break;
            }
            self(self, source);
        }
        pressure[index] = 0;
        order.push_back(index);
    };
    visit(visit, static_cast<unsigned>(code.size() - 1));
    return order;
}

/**
 * @brief Interleave reductions that reuse the same producers across branches.
 * @param code Dependency-ordered instructions ending at the requested output.
 * @param depth Zeroed lane table borrowed until physical allocation starts.
 * @param count Number of live instructions, bounded by the device limit.
 * @return Live instructions ordered by decreasing longest distance to the output.
 */
[[nodiscard]] std::vector<unsigned>
ScheduleLevels(std::span<const glm::vec4> code, std::span<unsigned> depth, unsigned count) {
    /*
     * Finishing one branch can pin all its inputs until another branch
     * consumes them. Propagate the longest path backwards so every producer
     * precedes all its consumers, even when several paths reach it.
     */
    std::vector<unsigned> order;
    order.reserve(count);
    depth.back() = 1;
    for (auto i = static_cast<unsigned>(code.size()); i-- > 0;) {
        const auto flags = static_cast<unsigned>(code[i].x);
        if (!depth[i] || flags == unsigned(SvmOp::OBJECT_INPUT)) {
            continue;
        }
        order.push_back(i);
        for (unsigned lane = 0; lane < 3; ++lane) {
            if (flags & (kSvmFirst << lane)) {
                const auto input = static_cast<unsigned>(code[i][lane + 1]);
                depth[input]     = std::max(depth[input], depth[i] + 1);
            }
        }
    }

    /*
     * Equal levels are independent. Break ties by original instruction
     * index so parameter edits cannot alter the register layout.
     */
    std::ranges::sort(order, [depth](unsigned a, unsigned b) {
        return depth[a] == depth[b] ? a < b : depth[a] > depth[b];
    });
    return order;
}

}

/**
 * @brief Emit only the selected output's dependencies and reuse lanes after their final reads.
 * @param root Virtual instruction producing the requested value.
 * @return Validated program for CPU and GPU execution.
 * @throws std::domain_error If the live set or the instruction count exceeds device limits.
 */
std::shared_ptr<const ShaderProgram> SvmCompiler::Finish(unsigned root) const {
    /*
     * Preserve the compact fast path and its existing pipeline keys for
     * graphs whose publication order already fits the device registers.
     */
    if (auto program = Allocate(root, Order::ORIGINAL)) {
        return program;
    }
    if (auto program = Allocate(root, Order::SUBTREES)) {
        return program;
    }
    if (auto program = Allocate(root, Order::LEVELS)) {
        return program;
    }
    throw std::domain_error("material program exceeds register budget");
}

/**
 * @brief Bind object fields and recycle lanes on the last read of each live value.
 * @param root Virtual address of the requested output.
 * @param order Order in which to assign physical lanes.
 * @return Compiled program, or null if this schedule cannot fit in the register file.
 * @throws std::domain_error For a program exceeding the instruction limit.
 */
std::shared_ptr<const ShaderProgram> SvmCompiler::Allocate(unsigned root, Order order) const {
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
    const bool            reorder   = order != Order::ORIGINAL;
    std::vector<unsigned> schedule;
    if (reorder) {
        const auto code = std::span{code_}.first(root + 1);
        schedule        = order == Order::SUBTREES ? Schedule(code, uses, lanes)
                                                   : ScheduleLevels(code, lanes, count);
        /*
         * A reordered subtree may place an inner query between two outer
         * scratch writes. Delay both writes until all seven inputs are ready.
         * The scheduled producer rows are unique to their consumer.
         */
        unsigned write = 0;
        for (const auto index : schedule) {
            const auto row  = code[index];
            const auto bits = unsigned(row.x);
            if ((bits & kSvmOpMask) == unsigned(SvmOp::RAYCAST)) {
                if (bits & kSvmSaturate) {
                    continue;
                }
                schedule[write++] = unsigned(row.z);
                schedule[write++] = unsigned(row.w);
            }
            schedule[write++] = index;
        }
    }
    const auto length = reorder ? schedule.size() : root + 1;
    for (unsigned cursor = 0; cursor < length; ++cursor) {
        const auto i = reorder ? schedule[cursor] : cursor;
        if (!uses[i] || (i != root && objectInput(i))) {
            continue;
        }
        auto row   = code_[i];
        auto flags = static_cast<unsigned>(row.x);
        /*
         * Scratch vector writes never overwrite scalar lanes. Resolve the
         * consumer's virtual links to literals before binding its length.
         */
        const bool query = (flags & kSvmOpMask) == unsigned(SvmOp::RAYCAST);
        const bool stage = query && (flags & kSvmSaturate);
        if (query && !stage) {
            const unsigned options = flags >> kSvmDestinationShift;
            if (ray_depth_) {
                /*
                 * Relocate the view in operand one like an image read.
                 * Move the length and its binding flag together.
                 */
                row.w = float(options);
                row.z = row.y;
                row.y = float(*ray_depth_);
                flags = unsigned(SvmOp::RAYCAST) | ((flags & kSvmFirst) ? kSvmSecond : 0u);
            } else {
                row.z = float(options & 7u);
                row.w = float(options >> 3u);
                flags &= kSvmOpMask | kSvmFirst;
            }
        }
        const auto bind = [&](unsigned component, unsigned index) {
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
        if (!stage) {
            if (!available) {
                return {};
            }
            lanes[i] = std::countr_zero(available);
            available &= available - 1;
        }
        const auto control = stage ? flags : flags | (lanes[i] << kSvmDestinationShift);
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
