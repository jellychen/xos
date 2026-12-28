/**
 * @file shared-signals.cc
 * @brief Schedule common subexpressions once across the active roots of a material.
 */

#include "shared-signals.h"
#include "closure-set.h"
#include "opcode.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Preserve exact literal bits, source identity, clamping and texture view identity.
 * @details A pipeline layout key deliberately ignores literals and cannot establish equality.
 */
using SignalKey = std::array<std::uint32_t, 4>;

/**
 * @brief Each nonzero entry represents one plus the placement scalar index.
 */
using SignalSources = std::array<unsigned, 3>;

/**
 * @brief Mix the control word, placement tags and all three operands.
 * @param key Exact instruction without the physical destination.
 * @return Bucket hash used alongside full key comparison.
 */
constexpr auto kHashSignal = [](const SignalKey& key) noexcept {
    std::size_t hash = key[0];
    for (unsigned i = 1; i < key.size(); ++i) {
        hash ^= key[i] + 0x9e3779b9u + (hash << 6) + (hash >> 2);
    }
    return hash;
};

/**
 * @brief Per-component liveness. Zero means that a fetched channel was unused.
 */
struct SignalValue {
    /**
     * @brief Last reader in one-based program order, or the sentinel for a retained result.
     */
    unsigned last_{};

    /**
     * @brief Physical lane after allocation.
     */
    unsigned lane_{};
};

/**
 * @brief Original instruction index and virtual red component of a scattered image read.
 */
using ImageSplit = std::pair<unsigned, unsigned>;

/**
 * @brief Extract identical expressions from independent compact register programs.
 * @details Virtual numbers address scalar values, even for a four-channel image read.
 * Output roots are pinned until all lighting branches have consumed the program.
 */
class SignalCompiler {
public:

    /**
     * @brief Link every live root, leaving the source programs unchanged on failure.
     * @param leaves Material branches in traversal order.
     * @param forward Select camera-only programs, preserving all events for a path otherwise.
     * @return Shared program if it reduces evaluated work and fits the register file.
     * @throws std::bad_alloc On allocation failure.
     */
    std::shared_ptr<const SharedSignals> Build(
        std::span<const SurfaceClosure> leaves,
        bool                            forward);

private:

    /**
     * @brief Read one program using a new local-to-virtual register map.
     * @param source Executable single-output program.
     * @param perturbed Reject implicit angle reads from a leaf-specific normal.
     * @param result Destination for three scalar root numbers.
     * @return False if the program cannot safely join the shared evaluation.
     */
    bool Import(const ShaderProgram& source, bool perturbed, glm::uvec3& result);

    /**
     * @brief Share one operation, including equivalent reads of different image channels.
     * @param row Virtual sources and the control flags without a destination.
     * @param sources Tagged placement operands, zero for registers and constants.
     * @return Virtual scalar number of the requested channel.
     */
    unsigned Intern(glm::vec4 row, SignalSources sources);

    /**
     * @brief Use last reads to allocate one physical register file for all roots.
     * @return False if no safe assignment fits the register and instruction budgets.
     * @throws std::bad_alloc When one or more image reads require separate channels.
     */
    bool Allocate();

    /**
     * @brief Expand only scattered reads after allocating every live output.
     * @param splits Reads in original instruction order with assigned scalar lanes.
     * @param length Total number of instructions after expansion.
     * @throws std::bad_alloc When allocating the expanded rows or placement bindings.
     */
    void ExpandImages(std::span<const ImageSplit> splits, std::size_t length);

    /**
     * @brief Number of independently executed rows before joining the programs.
     */
    std::size_t original_{};

    /**
     * @brief Program under construction. Only a completed schedule can be published.
     */
    SharedSignals plan_;

    /**
     * @brief Exact instruction to first result. RGBA results occupy four adjacent numbers.
     */
    std::unordered_map<SignalKey, unsigned, decltype(kHashSignal)> numbers_;

    /**
     * @brief Last readers and allocated lanes indexed by virtual result number.
     */
    std::vector<SignalValue> values_;
};

/**
 * @brief Intern a row after replacing each physical source with its defining value.
 * @param row Normalized control flags followed by three operands.
 * @param sources Tagged placement operands for this instruction.
 * @return Component index associated with the new or reused operation.
 */
unsigned SignalCompiler::Intern(glm::vec4 row, SignalSources sources) {
    const auto     flags = unsigned(row.x);
    const unsigned op    = flags & kSvmOpMask;
    const bool     image = op >= unsigned(SvmOp::IMAGE_RED) && op <= unsigned(SvmOp::IMAGE_ALPHA) &&
                       !(flags & kSvmSaturate);
    if (image) {
        row.x = float((flags & ~kSvmOpMask) | SharedSignals::kImageRgba);
    }

    /*
     * Key-only bits above the control word distinguish object operands
     * from literal zero and equal-valued but independent object fields.
     * Neither the tags nor the source indices reach the device.
     */
    auto key = std::bit_cast<SignalKey>(row);
    key[0]   = unsigned(row.x);
    for (unsigned i = 0; i < 3; ++i) {
        if (sources[i]) {
            key[0] |= 1u << (kSvmDestinationShift + i);
            key[i + 1] = sources[i] - 1;
        }
    }
    const auto [entry, inserted] = numbers_.try_emplace(key, unsigned(values_.size()));
    if (inserted) {
        const auto offset = 4u * unsigned(plan_.code_.size());
        plan_.code_.push_back(row);
        for (unsigned i = 0; i < 3; ++i) {
            if (sources[i]) {
                plan_.object_inputs_.emplace_back(offset + 1 + i, sources[i] - 1);
            }
            if (flags & (kSvmFirst << i)) {
                auto& last = values_[unsigned(row[1 + i])].last_;
                last       = std::max(last, unsigned(plan_.code_.size()));
            }
        }
        values_.resize(values_.size() + (image ? 4 : 1));
    }
    return entry->second + (image ? op - unsigned(SvmOp::IMAGE_RED) : 0);
}

/**
 * @brief Restore independent source numbering before combining identical arithmetic.
 * @param source One existing weight, tint or scalar input program.
 * @param perturbed Whether an implicit incidence read would need the leaf normal.
 * @param result Three terminal scalar values, including replicated scalar outputs.
 * @return True for a complete compatible program.
 */
bool SignalCompiler::Import(const ShaderProgram& source, bool perturbed, glm::uvec3& result) {
    if (source.Rows().empty()) {
        return false;
    }
    /*
     * Uniforms arrive sorted by physical component offset. Preserve
     * their provenance through CSE, including a direct RGB terminal.
     */
    auto     inputs = source.ObjectInputs();
    unsigned end    = 0;
    original_ += source.Rows().size();
    std::array<unsigned, ShaderProgram::kLanes> registers{};
    for (auto row : source.Rows()) {
        SignalSources sources{};
        end += 4;
        while (!inputs.empty() && inputs.front().first < end) {
            const auto [offset, field] = inputs.front();
            sources[offset % 4 - 1]    = field + 1;
            inputs                     = inputs.subspan(1);
        }
        const unsigned flags = unsigned(row.x);
        const auto     op    = SvmOp(flags & kSvmOpMask);
        /*
         * The two scratch writes of a query are not scalar expressions.
         * Retain the original program so interning cannot remove a write.
         */
        if (op == SvmOp::RAYCAST || (perturbed && op == SvmOp::INCIDENCE)) {
            return false;
        }
        /*
         * Sources may alias this instruction's destination. Resolve them
         * before publishing its new value, including repeated operands.
         */
        for (unsigned i = 0; i < 3; ++i) {
            if (flags & (kSvmFirst << i)) {
                row[i + 1] = float(registers[unsigned(row[i + 1])]);
            }
        }
        if (op == SvmOp::RGB) {
            /*
             * RGB is a return in the original interpreter. Move literal
             * components to pinned lanes while keeping register inputs free
             * of any extra arithmetic.
             */
            for (unsigned i = 0; i < 3; ++i) {
                result[i] =
                    flags & (kSvmFirst << i)
                        ? unsigned(row[i + 1])
                        : Intern(
                              {float(SvmOp::MULTIPLY), row[i + 1], 1.f, 0.f}, {sources[i], 0, 0});
            }
            break;
        }
        row.x            = float(flags & ((1u << kSvmDestinationShift) - 1));
        const auto value = Intern(row, sources);
        registers[flags >> kSvmDestinationShift] = value;
        result                                   = glm::uvec3{value};
        if (plan_.code_.size() > ShaderProgram::kLimit) {
            return false;
        }
    }
    for (unsigned i = 0; i < 3; ++i) {
        values_[result[i]].last_ = ShaderProgram::kLimit + 1;
    }
    return true;
}

/**
 * @brief Keep the linked arithmetic and replace fragmented image writes with scalar reads.
 * @param splits Scattered reads ordered by the original instruction index.
 * @param length Checked row count after emitting one instruction per live channel.
 * @throws std::bad_alloc When allocating the expanded rows or placement bindings.
 */
void SignalCompiler::ExpandImages(std::span<const ImageSplit> splits, std::size_t length) {
    /*
     * Operands already refer to physical lanes. Copy the original UV bindings
     * to every scalar read and relocate later bindings to their new rows.
     */
    std::vector<glm::vec4>         code;
    decltype(plan_.object_inputs_) bindings;
    code.reserve(length);
    bindings.reserve(plan_.object_inputs_.size());
    auto inputs = std::span{std::as_const(plan_.object_inputs_)};
    for (unsigned i = 0; i < plan_.code_.size(); ++i) {
        const auto row   = plan_.code_[i];
        unsigned   count = 0;
        while (count < inputs.size() && inputs[count].first / 4 == i) {
            ++count;
        }
        const auto append = [&](glm::vec4 instruction) {
            const auto offset = 4u * unsigned(code.size());
            for (const auto& [index, field] : inputs.first(count)) {
                bindings.emplace_back(offset + index % 4, field);
            }
            code.push_back(instruction);
        };
        if (!splits.empty() && splits.front().first == i) {
            /*
             * Lane assignment and execution both follow RGBA order. Only
             * the final channel may overwrite a register holding a coordinate.
             */
            const auto flags = unsigned(row.x) & ~kSvmOpMask;
            const auto red   = splits.front().second;
            for (unsigned j = 0; j < 4; ++j) {
                const auto& value = values_[red + j];
                if (value.last_) {
                    const auto op      = unsigned(SvmOp::IMAGE_RED) + j;
                    const auto control = flags | op | (value.lane_ << kSvmDestinationShift);
                    append({float(control), row.y, row.z, row.w});
                }
            }
            splits = splits.subspan(1);
        } else {
            append(row);
        }
        inputs = inputs.subspan(count);
    }
    plan_.code_          = std::move(code);
    plan_.object_inputs_ = std::move(bindings);
}

/**
 * @brief Rewrite virtual operands after checking their complete live intervals.
 * @return True when the entire program fits in the existing register file.
 * @throws std::bad_alloc When a scattered image needs additional rows.
 */
bool SignalCompiler::Allocate() {
    static_assert(ShaderProgram::kLanes == 16);
    std::vector<ImageSplit> splits;
    auto                    length = plan_.code_.size();
    unsigned                free   = (1u << ShaderProgram::kLanes) - 1;
    unsigned                first  = 0;
    for (unsigned i = 0; i < plan_.code_.size(); ++i) {
        auto&    row      = plan_.code_[i];
        unsigned flags    = unsigned(row.x);
        unsigned released = 0;
        for (unsigned j = 0; j < 3; ++j) {
            if (!(flags & (kSvmFirst << j))) {
                continue;
            }
            const auto& source = values_[unsigned(row[1 + j])];
            row[1 + j]         = float(source.lane_);
            if (source.last_ == i + 1) {
                released |= 1u << source.lane_;
            }
        }
        free |= released;

        /*
         * Coalesced reads write four consecutive lanes. Dead channels
         * are immediately available to the next instruction. A single
         * consumed component only needs the original scalar opcode.
         */
        const bool image = (flags & kSvmOpMask) == SharedSignals::kImageRgba;
        unsigned   mask  = 1;
        if (image) {
            mask = 0;
            for (unsigned j = 0; j < 4; ++j) {
                if (values_[first + j].last_) {
                    mask |= 1u << j;
                }
            }
        }
        if (!free || !mask) {
            return false;
        }
        unsigned lane = std::countr_zero(free);
        if (std::has_single_bit(mask)) {
            const auto component = std::countr_zero(mask);
            if (image) {
                flags = (flags & ~kSvmOpMask) | (unsigned(SvmOp::IMAGE_RED) + component);
            }
            values_[first + component].lane_ = lane;
            free &= ~(1u << lane);
        } else {
            const unsigned starts = free & (free >> 1) & (free >> 2) & (free >> 3);
            if (!starts) {
                /*
                 * Earlier RGBA writes can leave holes between retained results.
                 * Preserve their layout and use the holes for this read alone.
                 * Keep the original row numbers until the last-use walk finishes.
                 */
                length += std::popcount(mask) - 1;
                if (length >= original_ || length > ShaderProgram::kLimit) {
                    return false;
                }
                for (auto pending = mask; pending; pending &= pending - 1) {
                    const auto writable = std::has_single_bit(pending) ? free : free & ~released;
                    if (!writable) {
                        return false;
                    }
                    const auto target                                = std::countr_zero(writable);
                    values_[first + std::countr_zero(pending)].lane_ = target;
                    free &= ~(1u << target);
                }
                splits.push_back({i, first});
                first += 4;
                continue;
            }
            lane = std::countr_zero(starts);
            for (unsigned j = 0; j < 4; ++j) {
                values_[first + j].lane_ = lane + j;
            }
            free &= ~(mask << lane);
        }
        first += image ? 4 : 1;
        row.x = float(flags | (lane << kSvmDestinationShift));
    }
    if (!splits.empty()) {
        ExpandImages(splits, length);
    }
    for (auto& output : plan_.outputs_) {
        if (output.weight_ >= 0) {
            output.weight_ = int(values_[output.weight_].lane_);
        }
        for (auto& channel : output.channels_) {
            for (unsigned i = 0; i < 3; ++i) {
                channel[i] = values_[channel[i]].lane_;
            }
        }
    }
    return true;
}

/**
 * @brief Schedule a complete graph or keep all independent interpreters.
 * @param leaves Original material responses in branch order.
 * @param forward Select camera-only programs for the raster pass.
 * @return Immutable program or an empty pointer for a safe fallback.
 * @throws std::bad_alloc On allocation failure.
 */
std::shared_ptr<const SharedSignals> SignalCompiler::Build(
    std::span<const SurfaceClosure> leaves,
    bool                            forward) {
    /*
     * A single pass reads the first leaf's geometric frame. A flat
     * normal on only some leaves changes that frame on the native path.
     */
    if (leaves.empty() || !leaves.front().material_.Standard()) {
        return {};
    }
    const auto flat = leaves.front().material_.Standard()->flat_shaded_;
    if (!forward && flat) {
        return {};
    }
    plan_.outputs_.resize(leaves.size());
    for (unsigned i = 0; i < leaves.size(); ++i) {
        const auto& leaf    = leaves[i];
        auto&       output  = plan_.outputs_[i];
        const auto* surface = leaf.material_.Standard();
        if (!surface || flat != surface->flat_shaded_) {
            return {};
        }
        const auto& multiplier = forward ? leaf.forward_program_ : leaf.program_;
        output.channels_.fill(glm::uvec3{0});
        if (multiplier) {
            glm::uvec3 weight;
            if (!Import(*multiplier, false, weight)) {
                return {};
            }
            output.weight_ = int(weight.x);
        }
        const auto& response =
            forward && leaf.forward_response_ ? leaf.forward_response_ : surface->view_response_;
        if (!response) {
            continue;
        }
        /*
         * The shared output table only describes the four multiplier slots.
         * Preserve per-leaf normal streams and the original frame for all readers.
         */
        if (response->normal_program_) {
            return {};
        }
        /*
         * A uniformly zero weight can suppress the complete response.
         * Keep those texture reads behind the original conditional.
         */
        if (!multiplier && (forward ? leaf.forward_weight_ : leaf.weight_) == 0.f &&
            response->HasPrograms()) {
            return {};
        }
        const bool perturbed = surface->normal_map_ || surface->bump_map_;
        for (unsigned slot = 0; slot < ViewResponse::COUNT; ++slot) {
            const auto& source = response->programs_[slot];
            if (source && !Import(*source, perturbed, output.channels_[slot])) {
                return {};
            }
        }
    }
    if (plan_.code_.empty() || plan_.code_.size() >= original_ ||
        plan_.code_.size() > ShaderProgram::kLimit || !Allocate()) {
        return {};
    }
    return std::make_shared<const SharedSignals>(std::move(plan_));
}

}  // namespace

/**
 * @brief Cache one schedule per authored snapshot, including a rejected schedule.
 * @return Reference to immutable storage owned by the snapshot.
 * @throws std::bad_alloc On failure to schedule the fragment.
 */
const std::shared_ptr<const SharedSignals>& ClosureSet::SignalTemplate() const {
    std::call_once(signals_once_, [this] { signals_ = SignalCompiler{}.Build(leaves_, true); });
    return signals_;
}

/**
 * @brief Freeze only referenced uniforms, retaining the authored layout and texture operands.
 * @param source Published unbound closure list.
 * @param values Object properties and transform rows.
 * @param attributes Draw-specific named values and geometry selectors.
 * @throws std::bad_alloc On allocation failure.
 */
void ClosureSet::BindFragmentSignals(
    const ClosureSet&      source,
    const ObjectValues&    values,
    std::span<const float> attributes) {
    /*
     * A failed schedule on the source must also stay cached on each
     * draw. Never try to optimize coincident values after substitution.
     */
    std::call_once(signals_once_, [&] {
        signals_ = source.SignalTemplate();
        if (!signals_) {
            return;
        }
        signal_operands_.reserve(signals_->object_inputs_.size());
        for (const auto& input : signals_->object_inputs_) {
            const auto field = input.second;
            signal_operands_.push_back(
                field < values.size() ? values[field] : attributes[field - values.size()]);
        }
    });
}

/**
 * @brief Exclude templates that would expose unbound placeholder values.
 * @return Borrowed schedule for this snapshot or null for independent evaluation.
 * @throws std::bad_alloc On allocation failure.
 */
const SharedSignals* ClosureSet::FragmentSignals() const {
    const auto& plan = SignalTemplate();
    return plan && plan->object_inputs_.size() == signal_operands_.size() ? plan.get() : nullptr;
}

/**
 * @brief Append the template once and resolve literals in the private device copy.
 * @param rows Destination containing the previous draws and current directory.
 * @return Borrowed schedule or null without altering the destination.
 * @throws std::bad_alloc On allocation failure.
 */
const SharedSignals* ClosureSet::AppendFragmentSignals(std::vector<glm::vec4>& rows) const {
    const auto* plan = FragmentSignals();
    if (!plan) {
        return nullptr;
    }
    const auto base = rows.size();
    rows.insert(rows.end(), plan->code_.begin(), plan->code_.end());
    for (std::size_t i = 0; i < signal_operands_.size(); ++i) {
        const auto offset                   = plan->object_inputs_[i].first;
        rows[base + offset / 4][offset % 4] = signal_operands_[i];
    }
    return plan;
}

/**
 * @brief Schedule the original transport programs once, before substituting placement values.
 * @return Retained path schedule, empty on a cached rejection.
 * @throws std::bad_alloc If the shared program cannot be allocated.
 */
const std::shared_ptr<const SharedSignals>& ClosureSet::PathTemplate() const {
    std::call_once(path_once_, [this] { path_signals_ = SignalCompiler{}.Build(leaves_, false); });
    return path_signals_;
}

/**
 * @brief Publish only fully bound transport programs to CPU workers and device packers.
 * @return Immutable schedule or null when independent evaluation is required.
 * @throws std::bad_alloc If the first compilation cannot allocate a schedule.
 */
const SharedSignals* ClosureSet::PathSignals() const {
    const auto& plan = PathTemplate();
    return plan && plan->object_inputs_.empty() ? plan.get() : nullptr;
}

/**
 * @brief Patch referenced object fields in a private copy of the shared instructions.
 * @param source Immutable authored closures.
 * @param values Per-draw object state.
 * @param attributes Named values and vertex-stream selectors for this placement.
 * @throws std::bad_alloc If template compilation or operand binding cannot allocate storage.
 */
void ClosureSet::BindPathSignals(
    const ClosureSet&      source,
    const ObjectValues&    values,
    std::span<const float> attributes) {
    std::call_once(path_once_, [&] {
        const auto& plan = source.PathTemplate();
        if (!plan || plan->object_inputs_.empty()) {
            path_signals_ = plan;
            return;
        }
        /*
         * A shading thread reads final immediates directly. Per-placement patches
         * never touch the template or put a dictionary lookup on the per-ray path.
         */
        auto bound = std::make_shared<SharedSignals>(*plan);
        for (const auto& [offset, field] : plan->object_inputs_) {
            bound->code_[offset / 4][offset % 4] =
                field < values.size() ? values[field] : attributes[field - values.size()];
        }
        bound->object_inputs_.clear();
        path_signals_ = std::move(bound);
    });
}

/**
 * @brief Select per-leaf transport on a newly constructed, private closure set.
 */
void ClosureSet::KeepIndependentPaths() {
    std::call_once(path_once_, [] {});
}

}  // namespace XOS::Nerion::Detail
