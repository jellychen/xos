/**
 * @file atomic-rejections.cc
 * @brief Check Warp CPU view restrictions independently of successful numerical programs.
 */

#include <parallix/core/ir/kernel.h>
#include <parallix/core/nodes/fabric.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/warp.h>

#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Concrete one-dimensional index types in Warp registration order.
 */
constexpr std::array kIndices{
    IntegerType::I16,
    IntegerType::I32,
    IntegerType::I64,
    IntegerType::I8,
    IntegerType::U16,
    IntegerType::U32,
    IntegerType::U64,
    IntegerType::U8};

/**
 * @brief Array type names used by the native overload resolver.
 */
constexpr std::array kViews{"indexedarray", "fabricarray", "indexedfabricarray"};

/**
 * @brief Require the expected rejection after separately checking valid control operands.
 * @param reason Specific recording failure associated with this view.
 * @param run Invalid call expected to fail.
 * @throws std::runtime_error When the operation was incorrectly accepted.
 * @throws std::logic_error For an unrelated recording failure.
 */
void Reject(std::string_view reason, const auto& run) {
    try {
        run();
    } catch (const std::invalid_argument& error) {
        if (reason == error.what()) {
            return;
        }
        throw;
    }
    throw std::runtime_error("Unexpectedly accepted a restricted Warp atomic");
}

/**
 * @brief Reject the missing three- and four-axis Fabric atomic accessors.
 * @param family Ordinary or indexed Fabric view.
 * @param rank Number of supplied coordinates.
 * @param name Warp operation spelling.
 * @throws std::exception For a missing, unrelated or premature rejection.
 */
void FabricRank(unsigned family, unsigned rank, std::string_view name) {
    (void)Kernel([=] {
        /*
         * Fabric storage supports at most a ragged row and column. Record
         * the valid two-axis form before testing an extra coordinate.
         */
        const auto rows       = FabricRows(AtomicBuffer("storage", 8), Table("layout"));
        const auto view       = family == 1 ? rows : IndexedFabricArray(rows, Table("order"));
        const auto coordinate = Integer(IntegerType::I32, 0);
        const auto record     = [&](unsigned dimensions) {
            std::vector<Value> args{view};
            args.insert(args.end(), dimensions, coordinate);
            if (name == "atomic_cas") {
                args.push_back(UInt(0));
            }
            args.push_back(UInt(1));
            (void)Warp::Apply(name, args);
        };
        record(2);
        Reject("Fabric index rank or type mismatch", [&] { record(rank); });
    });
}

/**
 * @brief Check view extrema against a valid forward update and a legal additive adjoint.
 * @param family Index into the three view constructors.
 * @param rank Number of integer coordinates.
 * @param type Concrete coordinate type, including i32 for generic selections.
 * @param op Minimum or maximum.
 * @throws std::exception For a missing, unrelated or premature rejection.
 */
void Extremum(unsigned family, unsigned rank, IntegerType type, AtomicOp op) {
    (void)Kernel([=] {
        /*
         * Match the operand format and mapping of the Warp CPU probe.
         * Never dereference data when testing a failed recording.
         */
        const auto view = [&] {
            if (family == 0) {
                const auto data = AtomicBuffer("storage", ArrayShape(rank, 2), ScalarType::F32);
                return IndexedAtomic(data, Table("order"));
            }
            const auto data = AtomicBuffer("storage", 8), layout = Table("layout");
            const auto a = rank == 1 ? FabricArray(data, layout, ScalarType::F32)
                                     : FabricRows(data, layout, ScalarType::F32);
            return family == 1 ? a : IndexedFabricArray(a, Table("order"));
        }();
        const std::vector<Value> indices(rank, Integer(type, 0));
        const auto               value = Constant(2), seed = Constant(5);
        (void)AtomicUpdate(op, view, indices, value);
        (void)AtomicGrad(AtomicOp::ADD, view, indices, value, seed);
        Reject("AtomicGrad only supports ADD and SUB on views", [&] {
            (void)AtomicGrad(op, view, indices, value, seed);
        });
    });
}

/**
 * @brief Enumerate the 36 missing forward forms and 64 unsupported adjoints.
 * @throws std::exception For a recording failure outside the expected operation.
 */
void CheckRejections() {
    for (unsigned family : {1u, 2u}) {
        for (unsigned rank : {3u, 4u}) {
            for (auto name :
                 {"atomic_add",
                  "atomic_and",
                  "atomic_cas",
                  "atomic_exch",
                  "atomic_max",
                  "atomic_min",
                  "atomic_or",
                  "atomic_sub",
                  "atomic_xor"}) {
                FabricRank(family, rank, name);
                std::cout << "PARALLIX_REJECT,rank," << name << ',' << 12 * (family + 1) + 7 + rank
                          << ',' << kViews[family] << ',' << rank << '\n';
            }
        }
    }

    /*
     * Slot eight denotes the generic integer overload. The same i32
     * expression is also covered by a distinct concrete registration.
     */
    for (unsigned family = 0; family < kViews.size(); ++family) {
        for (const auto op : {AtomicOp::MIN, AtomicOp::MAX}) {
            for (unsigned i = 0; i < (family == 0 ? 12u : 10u); ++i) {
                const auto rank = i < 8 ? 1u : i - 7;
                const auto type = i < 8 ? kIndices[i] : IntegerType::I32;
                Extremum(family, rank, type, op);
                const auto name = op == AtomicOp::MIN ? "atomic_min" : "atomic_max";
                std::cout << "PARALLIX_REJECT,adjoint," << name << ',' << 12 * (family + 1) + i
                          << ',' << kViews[family] << ',' << rank << '\n';
            }
        }
    }
    std::cout << "Atomic rejection checks passed\n";
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run graph-construction probes without enumerating devices.
 * @return Zero for the complete rejection set, one on mismatch.
 */
int main() {
    try {
        XOS::Parallix::CheckRejections();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Atomic rejection check failed " << error.what() << '\n';
        return 1;
    }
}
