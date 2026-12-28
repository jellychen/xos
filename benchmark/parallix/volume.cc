/**
 * @file volume.cc
 * @brief Compare scalar, integer and vector volume expressions with complete NanoVDB leaves.
 */

#include "volume.h"
#include "comparison.h"

#include <parallix/core/task-graph.h>
#include <parallix/core/volume.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/scalar.h>
#include <parallix/core/nodes/volume.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Describe each launch by its first output name, output width and optional input.
 * The first two launches each pack several independent single-result operations.
 */
struct Probe {
    /**
     * @brief Operation label and Warp name for single-operation kernels.
     */
    std::string_view name_;

    /**
     * @brief Number of consecutive output columns consumed by this launch.
     */
    unsigned width_;

    /**
     * @brief Whether a second input supplies separate values in linear voxel order.
     */
    bool indexed_ = false;
};

/**
 * @brief Split the reference into launches with at most seven data arrays.
 */
constexpr Probe kProbes[] = {
    {"volume_lookup_f", 4},
    {"volume_sample_f", 3, true},
    {"volume_sample_grad_f", 4},
    {"volume_sample_grad", 4},
    {"volume_sample_grad_index", 4, true},
    {"volume_index_to_world", 3},
    {"volume_world_to_index", 3},
    {"volume_index_to_world_dir", 3},
    {"volume_world_to_index_dir", 3},
    {"volume_lookup_i", 2},
    {"volume_lookup_v", 6},
};

/**
 * @brief Encode the signed integer cell of a fractional coordinate in an unsigned word.
 * @param value Index-space coordinate within the fixture range.
 * @return Two's complement representation of the floor.
 * @throws std::logic_error For invalid graph expressions.
 */
Value Cell(Value value) {
    const auto lower     = Floor(value);
    const auto magnitude = ToUInt(Abs(lower));
    return Select(lower < 0.0f, UInt(0) - magnitude, magnitude);
}

/**
 * @brief Require invalid storage and coordinate systems to fail at construction.
 * @throws std::runtime_error For accepted invalid data.
 */
void CheckVolumeInputs() {
    const std::array<float, 1> single{1};
    const auto                 reject = [](const auto& make) {
        try {
            make();
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Invalid volume accepted");
    };
    reject([&] { (void)Volume({1, 0, 1}, single); });
    reject([&] { (void)Volume({1, 1, 2}, single); });
    reject([&] { (void)Volume({1, 1, 1}, single, 0, {}); });
    reject([&] {
        const auto                  inf = std::numeric_limits<float>::infinity();
        const std::array<Point3, 3> matrix{
            {{1, 0, 0}, {0, inf, 0}, {0, 0, 1}}
        };
        (void)Volume({1, 1, 1}, single, 0, matrix);
    });
}

}  // namespace

/**
 * @brief Record the programs used for both execution and shader validation.
 * @param names Optional inventory of all Warp names exercised by the probes.
 * @return Programs ordered by columns of the Warp reference.
 * @throws std::logic_error For invalid graph operations or component counts.
 */
std::vector<Kernel> VolumeProbes(std::set<std::string_view>* names) {
    std::vector<Kernel> programs;
    for (const auto& probe : kProbes) {
        programs.push_back(Kernel([&] {
            /*
             * All lanes share the volume but can select different interpolation modes.
             */
            const auto table   = Table("volume");
            const auto samples = Input("samples");
            const auto data    = probe.indexed_ ? Input("attributes") : Value{};
            const auto offset  = Tid() * UInt(4);
            const auto x = samples[offset], y = samples[offset + UInt(1)],
                       z    = samples[offset + UInt(2)];
            const auto mode = ToUInt(samples[offset + UInt(3)]);
            const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
                if (names) {
                    names->insert(name);
                }
                return Exercised::Apply(name, args);
            };
            const auto apply = [&](std::string_view name, std::span<const Value> args) {
                if (names) {
                    names->insert(name);
                }
                return Exercised::ApplyComponents(name, args);
            };
            std::vector<Value> outputs;
            if (probe.name_ == "volume_lookup_f") {
                const auto i = Cell(x), j = Cell(y), k = Cell(z);
                const auto index = call("volume_lookup_index", {table, i, j, k});
                outputs          = {
                    call(probe.name_, {table, i, j, k}),
                    call("volume_lookup", {table, i, j, k}),
                    Select(index < UInt(UINT32_MAX), Float(index), Constant(-1)),
                    Float(call("volume_voxel_count", {table}))};
            } else if (probe.name_ == "volume_sample_f") {
                outputs = {
                    call(probe.name_, {table, x, y, z, mode}),
                    call("volume_sample", {table, x, y, z, mode}),
                    call("volume_sample_index", {table, x, y, z, mode, data, Constant(6.5f)})};
            } else if (probe.name_ == "volume_lookup_i") {
                /*
                 * Integer fields use nearest sampling regardless of the lane's float mode.
                 * The small signed labels in this fixture are exactly representable as floats.
                 */
                const auto signedValue = [](Value word) {
                    return Select(word < UInt(0x80000000u), Float(word), -Float(UInt(0) - word));
                };
                outputs = {
                    signedValue(call(probe.name_, {table, Cell(x), Cell(y), Cell(z)})),
                    signedValue(call("volume_sample_i", {table, x, y, z}))};
            } else if (probe.name_ == "volume_lookup_v") {
                outputs = apply(probe.name_, std::array{table, Cell(x), Cell(y), Cell(z)});
                const auto sampled = apply("volume_sample_v", std::array{table, x, y, z, mode});
                outputs.insert(outputs.end(), sampled.begin(), sampled.end());
            } else {
                std::vector<Value> args{table, x, y, z};
                if (probe.width_ == 4) {
                    args.push_back(mode);
                }
                if (probe.indexed_) {
                    args.insert(args.end(), {data, Constant(6.5f)});
                }
                outputs = apply(probe.name_, args);
            }
            if (outputs.size() != probe.width_) {
                throw std::logic_error("Unexpected volume result width");
            }
            for (unsigned j = 0; j < probe.width_; ++j) {
                Buffer("out" + std::to_string(j)).Store(Tid(), outputs[j]);
            }
        }));
    }
    /*
     * Two side lanes deliberately target z = -1 and z = 8. The flat addresses
     * would otherwise fall on valid voxels of adjacent rows.
     */
    const auto scalarWords = Volume({8, 8, 8}, std::array<float, 512>{}).WordCount();
    const auto vectorWords = Volume({8, 8, 8}, std::array<Point3, 512>{}).WordCount();
    programs.push_back(Kernel([&] {
        const auto density = AtomicBuffer("density", scalarWords);
        const auto labels  = AtomicBuffer("labels", scalarWords);
        const auto motion  = AtomicBuffer("motion", vectorWords);
        const auto store   = [&](std::string_view name, std::initializer_list<Value> args) {
            if (names) {
                names->insert(name);
            }
            if (!Exercised::ApplyComponents(name, args).empty()) {
                throw std::logic_error("Expected void volume store");
            }
        };
        const auto k = Tid() - UInt(1);
        const auto x = Float(Tid());
        store("volume_store", {density, UInt(1), UInt(2), k, x + 0.25f});
        store("volume_store_f", {density, UInt(2), UInt(3), k, x * 2.0f - 3.5f});
        store("volume_store_i", {labels, UInt(1), UInt(2), k, Tid() - UInt(4)});
        store("volume_store_v", {motion, UInt(1), UInt(2), k, x, -x, x + 0.5f});
        /*
         * All cells on row zero must be preserved. A mismatched binding
         * must not reinterpret a scalar payload as a different format.
         */
        store("volume_store_i", {density, UInt(0), UInt(0), k, UInt(42)});
        store("volume_store_f", {motion, UInt(0), UInt(0), k, x});
        store("volume_store_v", {labels, UInt(0), UInt(0), k, x, x, x});
    }));
    /*
     * Sample between neighboring lanes' writes in a second dispatch of
     * the same task graph. Keep the volume in the atomic binding throughout.
     */
    programs.push_back(Kernel([&] {
        const auto    density = AtomicBuffer("density", scalarWords);
        const Vector3 point{Constant(1), Constant(2), Float(Tid()) - 0.5f};
        Buffer("interpolated").Store(Tid(), VolumeSampleF(density, point, UInt(1)));
    }));
    programs.push_back(Kernel([] {
        const auto density = Table("density"), labels = Table("labels"), motion = Table("motion");
        const auto k    = Tid() - UInt(1);
        const auto read = [&](std::string_view name, Value table, Value i, Value j) {
            return Exercised::Apply(name, std::array{table, i, j, k});
        };
        Buffer("generic").Store(Tid(), read("volume_lookup_f", density, UInt(1), UInt(2)));
        Buffer("scalar").Store(Tid(), read("volume_lookup_f", density, UInt(2), UInt(3)));
        const auto word = read("volume_lookup_i", labels, UInt(1), UInt(2));
        Buffer("integer").Store(
            Tid(), Select(word < UInt(0x80000000u), Float(word), -Float(UInt(0) - word)));
        const auto vector =
            Exercised::ApplyComponents("volume_lookup_v", std::array{motion, UInt(1), UInt(2), k});
        for (unsigned axis = 0; axis < 3; ++axis) {
            Buffer("velocity" + std::to_string(axis)).Store(Tid(), vector.at(axis));
        }
    }));
    return programs;
}

/**
 * @brief Compare samples, gradients, indices and coordinate maps with a complete Warp leaf.
 * @param computer Selected adapter.
 * @throws std::runtime_error For invalid fixture data or an unexpected result.
 */
void TestVolumes(const Computer& computer) {
    CheckVolumeInputs();

    /*
     * One complete leaf gives the same xyz linear indices as the dense layout.
     * Distinct fields and backgrounds detect incorrect indexed sampling.
     */
    std::array<float, 512>        field{}, attributes{};
    std::array<std::int32_t, 512> labels{};
    std::array<Point3, 512>       velocities{};
    for (unsigned i = 0; i < field.size(); ++i) {
        const auto x = float(i / 64), y = float(i / 8 % 8), z = float(i % 8);
        field[i]      = x * y * z + 2 * x - 3 * y + 5 * z + 0.25f;
        attributes[i] = 3 * x * y - 5 * x * z + y + 2 * z - 0.5f;
        labels[i]     = static_cast<std::int32_t>(13 * x - 11 * y + 3 * z - 23);
        velocities[i] = {field[i], attributes[i], x + 3 * z - 7 * y};
    }
    const std::array<Point3, 3> matrix{
        {{0, -2, 0}, {1, 0, 0}, {0.5f, 0, 4}}
    };
    Volume volume({8, 8, 8}, field, -7.25f, matrix, {2, -1, 5});
    Volume integers({8, 8, 8}, labels, -123);
    Volume vectors({8, 8, 8}, velocities, Point3{-1, 4, -7});

    /*
     * Each reference row has xyz, mode and 39 output components.
     * Dyadic samples make the CPU oracle exactly representable in binary32.
     */
    constexpr unsigned                        kLanes = 32;
    std::array<float, 4 * kLanes>             samples{};
    std::array<std::array<float, 39>, kLanes> reference{};
    std::ifstream                             input("benchmark/parallix/volume-reference.txt");
    for (unsigned lane = 0; lane < kLanes; ++lane) {
        for (unsigned j = 0; j < 4; ++j) {
            input >> samples[4 * lane + j];
        }
        for (auto& value : reference[lane]) {
            input >> value;
        }
    }
    std::string trailing;
    if (!input || (input >> trailing)) {
        throw std::runtime_error("Invalid Warp volume reference");
    }

    const auto programs = VolumeProbes();
    unsigned   column   = 0;
    for (unsigned i = 0; i < std::size(kProbes); ++i) {
        const auto&                              probe = kProbes[i];
        std::array<std::array<float, kLanes>, 6> outputs{};
        const auto&       source = probe.name_ == "volume_lookup_i"   ? integers
                                   : probe.name_ == "volume_lookup_v" ? vectors
                                                                      : volume;
        const std::array  tables{source.Words()};
        std::vector<View> views{View(samples)};
        if (probe.indexed_) {
            views.emplace_back(attributes);
        }
        for (unsigned j = 0; j < probe.width_; ++j) {
            outputs[j].fill(std::numeric_limits<float>::quiet_NaN());
            views.emplace_back(outputs[j]);
        }
        computer.Run(programs[i], Dispatch{kLanes, {}, {}, {}, tables, {}, views});
        for (unsigned j = 0; j < probe.width_; ++j, ++column) {
            for (unsigned lane = 0; lane < kLanes; ++lane) {
                const auto actual   = outputs[j][lane];
                const auto expected = reference[lane].at(column);
                Observe(probe.name_, actual);
                if (actual != expected) {
                    throw std::runtime_error(
                        std::string(probe.name_) + " row " + std::to_string(lane) + " column " +
                        std::to_string(column) + " got " + std::to_string(actual) + " expected " +
                        std::to_string(expected));
                }
            }
        }
    }
    if (column != reference.front().size() || programs.size() != std::size(kProbes) + 3) {
        throw std::logic_error("Incomplete volume comparison");
    }

    /*
     * Submit the update and interpolation together. Read all three fields
     * back only after the graph finishes to validate every untouched word.
     */
    const TaskGraph update{programs[std::size(kProbes)], programs[std::size(kProbes) + 1]};
    std::array<std::array<float, 10>, 7> results{};
    computer.Run(
        update,
        {results[6]},
        {},
        {},
        {volume.MutableWords(), integers.MutableWords(), vectors.MutableWords()});
    computer.Run(
        programs.back(),
        {results[0], results[1], results[2], results[3], results[4], results[5]},
        {},
        {volume.Words(), integers.Words(), vectors.Words()});
    std::ifstream stored("benchmark/parallix/volume-store-reference.txt");
    for (unsigned lane = 0; lane < 10; ++lane) {
        for (const auto& values : results) {
            float expected = 0;
            Observe("volume-store", values[lane]);
            if (!(stored >> expected) || values[lane] != expected) {
                throw std::runtime_error("Volume store mismatch at lane " + std::to_string(lane));
            }
        }
    }

    if (stored >> trailing) {
        throw std::runtime_error("Unexpected extra volume store values");
    }

    /*
     * Check untouched voxels and the complete affine header as well as the
     * written rows. Incorrect flattened bounds can clobber otherwise hidden cells.
     */
    for (unsigned lane = 1; lane <= 8; ++lane) {
        const auto index                  = (1 * 8 + 2) * 8 + lane - 1;
        field[index]                      = results[0][lane];
        field[(2 * 8 + 3) * 8 + lane - 1] = results[1][lane];
        labels[index]                     = static_cast<std::int32_t>(results[2][lane]);
        velocities[index]                 = {results[3][lane], results[4][lane], results[5][lane]};
    }
    if (!std::ranges::equal(
            volume.Words(), Volume({8, 8, 8}, field, -7.25f, matrix, {2, -1, 5}).Words()) ||
        !std::ranges::equal(integers.Words(), Volume({8, 8, 8}, labels, -123).Words()) ||
        !std::ranges::equal(
            vectors.Words(), Volume({8, 8, 8}, velocities, Point3{-1, 4, -7}).Words())) {
        throw std::runtime_error("Volume store corrupted unrelated storage");
    }
}

}  // namespace XOS::Parallix
