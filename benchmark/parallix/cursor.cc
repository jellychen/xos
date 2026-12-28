/**
 * @file cursor.cc
 * @brief Verify spatial cursor snapshots and runtime selection against Warp CPU.
 */

#include <parallix/core/bvh.h>
#include <parallix/core/computer.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/query.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Record all per-lane iterator operations inside a single dispatch.
 * @param kind Fixture program index.
 * @param named Use Warp function names in place of typed calls.
 * @param lanes Number of independent walks.
 * @param options Common optimizer settings.
 * @param tree Device build plan, or null for a host table.
 * @return A graph producing a mask, visit count and contract violation count.
 * @throws std::logic_error For incompatible graph operands.
 */
Kernel Probe(unsigned kind, bool named, unsigned lanes, KernelOptions options, const auto* tree) {
    return Kernel(
        [&] {
            const auto    table = tree ? tree->Bind() : Table("tree"), data = Input("samples"),
                          out  = AtomicBuffer("results", lanes * 3);
            const auto    read = [&](unsigned j) { return data[Tid() * UInt(8) + UInt(j)]; };
            const Vector3 p{read(0), read(1), read(2)}, d{read(3), read(4), read(5)};
            const auto    radius = read(6), limit = read(7);
            const Vector3 h{radius, radius, radius};
            const auto    low = p - h, high = p + h;
            const auto    id = Local(UInt(29)), previous = Local(UInt(29)), mask = Local(UInt(0)),
                          count = Local(UInt(0)), errors = Local(UInt(0)), ended = Local(UInt(0));
            const bool    modern = kind == 1 || kind == 3;
            const auto    walk   = [&](const auto& query) {
                /*
                 * Continue for two misses to detect accidental restarts or changed
                 * indices. Stop at one more than the maximum possible hit count.
                 */
                const auto next = [&] {
                    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(query)>, Value>) {
                        if (!kind) {
                            return Warp::Apply("bvh_query_next", std::array{query, id, limit});
                        }
                        return Warp::Apply(
                            modern ? "mesh_query_next" : "mesh_query_aabb_next",
                            std::array{query, id});
                    } else {
                        if (!kind) {
                            return BvhQueryNext(query, id, limit);
                        }
                        return modern ? MeshQueryNext(query, id) : MeshQueryAabbNext(query, id);
                    }
                };
                While(
                    [&] {
                        return UInt(0) < Select(
                                             ended.Get() < UInt(2),
                                             Select(count.Get() < UInt(20), UInt(1), UInt(0)),
                                             UInt(0));
                    },
                    [&] {
                        const auto hit = next(), index = id.Get();
                        const auto changed =
                            Select((index ^ previous.Get()) < UInt(1), UInt(0), UInt(1));
                        errors.Set(errors.Get() + Select(hit, ended.Get(), changed));
                        previous.Set(index);
                        mask.Set(mask.Get() + Select(hit, UInt(1) << (index & UInt(31)), UInt(0)));
                        count.Set(count.Get() + Select(hit, UInt(1), UInt(0)));
                        ended.Set(ended.Get() + Select(hit, UInt(0), UInt(1)));
                    });
            };
            /*
             * Use the same branch tree for typed nodes and retained Warp handles.
             * The final two programs exercise the alternate static iterator names.
             */
            const auto branch = Tid() % UInt(kind ? 2 : 4);
            const auto choose = [&](Value test, const auto& yes, const auto& no) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(yes)>, Value>) {
                    return Warp::Apply("where", std::array{test, yes, no});
                } else {
                    return Select(test, yes, no);
                }
            };
            const auto run =
                [&](const auto& box, const auto& sphere, const auto& ray, const auto& capsule) {
                    if (kind == 3) {
                        return walk(box());
                    }
                    if (kind == 4) {
                        return walk(sphere());
                    }
                    const auto near = choose(branch < UInt(1), box(), sphere());
                    if (kind) {
                        return walk(near);
                    }
                    const auto far = choose(branch < UInt(3), ray(), capsule());
                    walk(choose(branch < UInt(2), near, far));
                };
            if (named) {
                run(
                    [&] {
                        return Warp::Apply(
                            kind ? "mesh_query_aabb" : "bvh_query_aabb",
                            std::array{table, low.x_, low.y_, low.z_, high.x_, high.y_, high.z_});
                    },
                    [&] {
                        return Warp::Apply(
                            kind ? "mesh_query_sphere" : "bvh_query_sphere",
                            std::array{table, p.x_, p.y_, p.z_, radius});
                    },
                    [&] {
                        return Warp::Apply(
                            "bvh_query_ray", std::array{table, p.x_, p.y_, p.z_, d.x_, d.y_, d.z_});
                    },
                    [&] {
                        return Warp::Apply(
                            "bvh_query_capsule",
                            std::array{table, p.x_, p.y_, p.z_, d.x_, d.y_, d.z_, radius});
                    });
            } else {
                run(
                    [&] {
                        return kind ? MeshQueryAabb(table, low, high)
                                    : BvhQueryAabb(table, low, high);
                    },
                    [&] {
                        return kind ? MeshQuerySphere(table, p, radius)
                                    : BvhQuerySphere(table, p, radius);
                    },
                    [&] { return BvhQueryRay(table, p, d); },
                    [&] { return BvhQueryCapsule(table, p, d, radius); });
            }
            const auto base = Tid() * UInt(3);
            (void)AtomicExchange(out, base, mask.Get());
            (void)AtomicExchange(out, base + UInt(1), count.Get());
            (void)AtomicExchange(out, base + UInt(2), errors.Get());
        },
        options);
}

/**
 * @brief Construct a cursor walk entirely from frontend instructions.
 * @param kind Reference program index.
 * @param lanes Independent sample rows.
 * @param tree Device build plan, or null for a host table.
 * @return A reusable source graph for both optimization settings.
 * @throws std::logic_error For malformed operands.
 */
IR::Builder Instructions(unsigned kind, unsigned lanes, const auto* tree) {
    IR::Builder g;

    /*
     * Each input row stores the position, direction, radius and cutoff.
     * Flatten vector arguments as expected by the shared call registry.
     */
    const auto table   = tree ? tree->Bind(g) : g.Add({Op::TABLE, {}, "tree"});
    const auto samples = g.Add({Op::INPUT, {}, "samples"});
    const auto output  = g.AtomicBuffer("results", lanes * 3);
    const auto lane    = g.Add({Op::TID});
    const auto binary  = [&](Op op, IR::Id a, IR::Id b) {
        return g.Add({
            op, {a, b}
        });
    };
    const auto choose = [&](IR::Id test, IR::Id a, IR::Id b) {
        return g.Add({
            Op::SELECT, {test, a, b}
        });
    };
    const auto zero = g.UInt(0), one = g.UInt(1), two = g.UInt(2), three = g.UInt(3);
    const auto base = binary(Op::MUL, lane, g.UInt(8));
    const auto read = [&](unsigned j) {
        return binary(Op::LOAD, samples, binary(Op::ADD, base, g.UInt(j)));
    };
    const auto x = read(0), y = read(1), z = read(2), r = read(6);
    const auto branch = binary(Op::REM, lane, kind ? two : g.UInt(4));
    const auto box    = [&] {
        return g.Call(
            kind ? "mesh_query_aabb" : "bvh_query_aabb",
            {table,
             binary(Op::SUB, x, r),
             binary(Op::SUB, y, r),
             binary(Op::SUB, z, r),
             binary(Op::ADD, x, r),
             binary(Op::ADD, y, r),
             binary(Op::ADD, z, r)});
    };
    const auto sphere = [&] {
        return g.Call(kind ? "mesh_query_sphere" : "bvh_query_sphere", {table, x, y, z, r});
    };

    /*
     * Preserve static mesh calls and runtime selection between up to four
     * different intersection predicates. Only the selected walk advances.
     */
    auto query = kind == 4 ? sphere() : box();
    if (kind < 3) {
        query = choose(binary(Op::LT, branch, one), query, sphere());
    }
    if (!kind) {
        const auto dx = read(3), dy = read(4), dz = read(5);
        const auto ray     = g.Call("bvh_query_ray", {table, x, y, z, dx, dy, dz});
        const auto capsule = g.Call("bvh_query_capsule", {table, x, y, z, dx, dy, dz, r});
        const auto far     = choose(binary(Op::LT, branch, three), ray, capsule);
        query              = choose(binary(Op::LT, branch, two), query, far);
    }

    /*
     * Preserve the previous primitive across misses. A second miss checks
     * exhaustion without allowing a broken cursor to loop indefinitely.
     */
    const auto local = [&](unsigned n) { return g.Add({Op::LOCAL, {g.UInt(n)}}); };
    const auto get   = [&](IR::Id v) { return g.Add({Op::GET, {v}}); };
    const auto add   = [&](IR::Id v, IR::Id n) { binary(Op::SET, v, binary(Op::ADD, get(v), n)); };
    const auto id = local(29), previous = local(29), mask = local(0), count = local(0),
               errors = local(0), ended = local(0);
    const auto limit = read(7);
    g.Add({Op::WHILE});
    const auto active = choose(binary(Op::LT, get(count), g.UInt(20)), one, zero);
    const auto keep   = choose(binary(Op::LT, get(ended), two), active, zero);
    g.Add({Op::TEST, {binary(Op::LT, zero, keep)}});
    const auto hit =
        !kind
            ? g.Call("bvh_query_next", {query, id, limit})
            : g.Call(
                  kind == 1 || kind == 3 ? "mesh_query_next" : "mesh_query_aabb_next", {query, id});
    const auto index = get(id);
    const auto diff  = binary(Op::BIT_XOR, index, get(previous));
    add(errors, choose(hit, get(ended), choose(binary(Op::LT, diff, one), zero, one)));
    binary(Op::SET, previous, index);
    add(mask, choose(hit, binary(Op::SHL, one, binary(Op::BIT_AND, index, g.UInt(31))), zero));
    add(count, choose(hit, one, zero));
    add(ended, choose(hit, zero, one));
    g.Add({Op::END});

    /*
     * Every lane owns its three diagnostic words.
     */
    const auto offset = binary(Op::MUL, lane, three);
    g.Call("atomic_exch", {output, offset, get(mask)});
    g.Call("atomic_exch", {output, binary(Op::ADD, offset, one), get(count)});
    g.Call("atomic_exch", {output, binary(Op::ADD, offset, two), get(errors)});
    return g;
}

/**
 * @brief Read one bounded column of unsigned reference words.
 * @param stream Text file generated by Warp CPU.
 * @param size Expected word count.
 * @return Owned data for the duration of a synchronous dispatch.
 * @throws std::runtime_error For a short or malformed column.
 */
std::vector<std::uint32_t> Words(std::istream& stream, std::size_t size) {
    std::vector<std::uint32_t> values(size);
    for (auto& word : values) {
        std::uint64_t value = 0;
        if (!(stream >> value) || value > UINT32_MAX) {
            throw std::runtime_error("Invalid cursor reference word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return values;
}

/**
 * @brief Reject incompatible, out-of-scope or incorrectly selected cursors.
 * @throws std::runtime_error If recording accepts an invalid choice.
 */
void CheckInvalidChoices() {
    for (unsigned test = 0; test < 4; ++test) {
        try {
            (void)Kernel([&] {
                const auto table = Table("tree"), zero = Constant(0), condition = Tid() < UInt(1);
                const Vector3 p{zero, zero, zero};
                const auto    box   = BvhQueryAabb(table, p, p);
                auto          other = BvhQuerySphere(table, p, zero);
                /*
                 * Keep the result observable even if selection fails to reject
                 * an illegal pair. Each case uses a fresh recording.
                 */
                if (test == 0) {
                    other = MeshQueryAabb(table, p, p);
                }
                if (test == 1) {
                    If(condition, [&] { other = BvhQuerySphere(table, p, zero); });
                }
                const auto selected = Select(test == 2 ? zero : condition, box, other);
                const auto id       = Local(UInt(0));
                const auto hit =
                    test == 3 ? MeshQueryNext(selected, id) : BvhQueryNext(selected, id);
                Buffer("result").Store(Tid(), Select(hit, Float(id.Get()), zero));
            });
        } catch (const std::logic_error&) {
            continue;
        }
        throw std::runtime_error("Invalid cursor choice accepted: " + std::to_string(test));
    }
}

/**
 * @brief Advance a selected snapshot independently of both original cursors.
 * @param computer Execution device for two different tree bindings.
 * @throws std::runtime_error For incorrect selection or a shared position.
 */
void CheckSnapshots(const Computer& computer) {
    const std::array boxes{Bounds{{{0, 0, 0}, {1, 1, 1}}}, Bounds{{{0, 0, 3}, {1, 1, 4}}}};
    const Bvh        first(boxes), second(std::span{boxes}.first(1));
    const Kernel     probe([] {
        const auto    a = Table("a"), b = Table("b"), output = Buffer("output");
        const auto    lo = Constant(-1), hi = Constant(5);
        const Vector3 lower{lo, lo, lo}, upper{hi, hi, hi};
        const auto partial = BvhQueryAabb(a, lower, upper), other = BvhQueryAabb(b, lower, upper);
        const auto id = Local(UInt(29)), lane = Tid();
        const auto start    = BvhQueryNext(partial, id);
        const auto saved    = Select(lane < UInt(1), partial, other);
        const auto original = BvhQueryNext(partial, id), alternate = BvhQueryNext(other, id);
        const auto next = BvhQueryNext(saved, id), item = id.Get();
        const auto end = BvhQueryNext(saved, id);
        /*
         * Also select two distinct ranges in one tree. Either range contains
         * just one box, so the result is independent of traversal order.
         */
        const Vector3 low{lo, lo, Constant(2)}, high{hi, hi, Constant(2)};
        const auto    range =
            Select(lane < UInt(1), BvhQueryAabb(a, lower, high), BvhQueryAabb(a, low, upper));
        const auto found = BvhQueryNext(range, id);
        const auto fail  = [](Value hit) { return Select(hit, UInt(0), UInt(10)); };
        output.Store(
            lane,
            Float(
                fail(start) + fail(original) + fail(alternate) + fail(next) + fail(found) +
                Select(end, UInt(10), UInt(0)) + item * UInt(2) + id.Get()));
    });
    std::array       output{-1.f, -1.f};
    computer.Run(probe, {output}, {}, {first.Words(), second.Words()});
    if (output != std::array{2.f, 1.f}) {
        throw std::runtime_error("Invalid selected cursor snapshot");
    }
}

/**
 * @brief Replay all programs in fixture order and compare every raw word.
 * @param stream Data from cursor-reference.py.
 * @param devices Ordered execution targets.
 * @param resident Reuse one built tree per geometry and device across query launches.
 * @param refit Move the original geometry before executing the reference queries.
 * @throws std::runtime_error For incomplete fixtures, failed dispatches or changed results.
 */
void Replay(std::istream& stream, std::span<const Computer> devices, bool resident, bool refit) {
    /*
     * Build matching box and face hierarchies from the same raw vertex bits.
     */
    unsigned lanes = 0, seed = 0, faces = 0;
    if (!(stream >> lanes >> seed >> faces) || lanes < 64 || lanes > 1000000 || faces != 19) {
        throw std::runtime_error("Invalid cursor batch");
    }
    std::array<Triangle, 19> triangles{};
    std::array<Bounds, 19>   bounds{};
    const auto               vertices = Words(stream, 9 * faces);
    for (unsigned i = 0; i < faces; ++i) {
        auto& t = triangles[i];
        for (unsigned j = 0; j < 9; ++j) {
            t[j / 3][j % 3] = std::bit_cast<float>(vertices[i * 9 + j]);
        }
        for (unsigned j = 0; j < 3; ++j) {
            const auto pair = std::minmax({t[0][j], t[1][j], t[2][j]});
            bounds[i][0][j] = pair.first;
            bounds[i][1][j] = pair.second;
        }
    }
    const Bvh boxes(bounds), mesh(triangles);

    const DeviceBvh    deviceBoxes(bounds), deviceMesh(triangles);
    std::vector<float> input;
    for (auto word : Words(stream, lanes * 8)) {
        input.push_back(std::bit_cast<float>(word));
    }
    /*
     * Keep independent allocations across two scene types and every mode.
     * The regular path continues to test host tables and fused construction.
     */
    std::vector<ResidentBvh> retainedBoxes, retainedMesh;
    if (resident) {
        /*
         * Keep coordinates on the device after the initial upload. For
         * refits, generate the translated reversed geometry there as well.
         */
        const auto prepare = [&](const Computer& computer, const auto& primitives, unsigned width) {
            std::vector<float> packed;
            for (const auto& primitive : primitives) {
                for (const auto& point : primitive) {
                    packed.insert(packed.end(), point.begin(), point.end());
                }
            }
            const auto target = computer.Upload(packed).Reshape({faces, width});
            if (!refit) {
                return computer.Build(target);
            }
            const Kernel translate([&] {
                const auto input = Input("positions"), output = Buffer("initial");
                const auto lane = Tid(), columns = UInt(width);
                const auto row = UInt(faces - 1) - lane / columns;
                output.Store(lane, input[row * columns + lane % columns] + Constant(64));
            });
            const auto   initial = computer.Zeros(packed.size()).Reshape({faces, width});
            const auto   before  = computer.ArrayTransfers();
            computer.Run(translate, {target, initial});
            const auto tree = [&] {
                if (width == 6) {
                    return computer.Build(initial);
                }
                /*
                 * Generate the topology in the queue. Encode the original
                 * point IDs as words, preserving even the smallest indices.
                 */
                const auto   ids = computer.Zeros(3 * faces);
                const Kernel generate([] { Buffer("indices").Store(Tid(), AsFloat(Tid())); });
                computer.Run(generate, ids);
                return computer.BuildIndexed(initial.Reshape({3 * faces, 3}), ids);
            }();
            computer.Refit(tree, width == 6 ? target : target.Reshape({3 * faces, 3}));
            const auto after = computer.ArrayTransfers();
            if (after.downloaded_bytes_ != before.downloaded_bytes_ ||
                after.uploaded_bytes_ != before.uploaded_bytes_) {
                throw std::runtime_error("Unexpected geometry transfer");
            }
            return tree;
        };
        for (const auto& computer : devices) {
            retainedBoxes.push_back(prepare(computer, bounds, 6));
            retainedMesh.push_back(prepare(computer, triangles, 9));
        }
    }
    const std::array     views{View(input)};
    constexpr std::array kKinds{"boxes", "mesh", "compat", "box_mesh", "sphere_mesh"};
    unsigned             total = 0;
    for (unsigned kind = 0; kind < kKinds.size(); ++kind) {
        std::string key;
        if (!(stream >> key) || key != kKinds[kind]) {
            throw std::runtime_error("Unexpected cursor program");
        }
        const auto       expected = Words(stream, 3 * lanes);
        const std::array tables{kind ? mesh.Words() : boxes.Words()};
        /*
         * Both tree layouts must produce identical sets. Keep build storage
         * internal to the batch and retrieve only the three output fields.
         */
        const auto& plan      = kind ? deviceMesh : deviceBoxes;
        const auto  hostGraph = Instructions(kind, lanes, static_cast<const DeviceBvh*>(nullptr));
        const auto* savedPlan = resident ? &(kind ? retainedMesh : retainedBoxes).at(0) : nullptr;
        const auto  deviceGraph =
            resident ? Instructions(kind, lanes, savedPlan) : Instructions(kind, lanes, &plan);
        constexpr std::array<std::string_view, 9> kModes{
            "_direct",
            "_named",
            "_ir",
            "_raw_direct",
            "_raw_ir",
            "_device_direct",
            "_device_ir",
            "_device_raw_direct",
            "_device_raw_ir"};
        constexpr std::array<std::string_view, 4> kRetained{
            "_resident_direct", "_resident_ir", "_resident_raw_direct", "_resident_raw_ir"};
        const std::span<const std::string_view> modes =
            resident ? std::span<const std::string_view>(kRetained)
                     : std::span<const std::string_view>(kModes);
        for (const auto mode : modes) {
            const auto          name = key + (refit ? "_refit" : "") + std::string(mode);
            const auto*         tree = (resident || mode.starts_with("_device")) ? &plan : nullptr;
            const KernelOptions options{.optimize_ = mode.find("_raw") == std::string_view::npos};
            const auto kernel = mode.ends_with("_ir")
                                    ? (tree ? deviceGraph : hostGraph).Compile(options)
                                : resident ? Probe(kind, false, lanes, options, savedPlan)
                                           : Probe(kind, mode == "_named", lanes, options, tree);
            for (std::size_t index = 0; index < devices.size(); ++index) {
                const auto& computer = devices[index];
                /*
                 * Poison even zero result slots. A missing write must always fail.
                 */
                const auto& device = computer.Target();
                auto        output = expected;
                for (auto& word : output) {
                    word = ~word;
                }
                const std::array buffers{std::span(output)};
                if (resident) {
                    const auto& saved = kind ? retainedMesh[index] : retainedBoxes[index];
                    computer.Run(saved, kernel, Dispatch{lanes, {}, {}, {}, {}, buffers, views});
                } else if (tree) {
                    computer.Run(*tree, kernel, Dispatch{lanes, {}, {}, {}, {}, buffers, views});
                } else {
                    computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers, views});
                }
                unsigned errors = 0;
                for (std::size_t i = 0; i < output.size(); ++i) {
                    if (output[i] != expected[i] && ++errors <= 10) {
                        std::cerr << name << " " << Name(device.backend_) << " row " << i / 3
                                  << " field " << i % 3 << " expected " << expected[i] << " actual "
                                  << output[i] << '\n';
                    }
                }
                total += errors;
                std::cout << "PARALLIX_CURSOR," << Name(device.backend_) << ',' << device.index_
                          << ',' << name << ',' << lanes << ',' << seed << ',' << output.size()
                          << ',' << errors;
                if (lanes == 257 && seed == 1228705) {
                    for (auto word : output) {
                        std::cout << ',' << word;
                    }
                }
                std::cout << std::endl;
            }
        }
    }
    if (total || (stream >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Cursor comparison failed");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the selected set of hardware and software adapters.
 * @param argc Argument count including the program name.
 * @param argv Optional cpu or all mode, reference path and resident flag.
 * @return Zero for a complete run.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode  = argc > 1 ? argv[1] : "cpu";
        const bool             refit = argc == 4 && std::string_view(argv[3]) == "refit";
        const bool resident = refit || (argc == 4 && std::string_view(argv[3]) == "resident");
        if ((argc > 3 && !resident) || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional reference path");
        }
        std::ifstream input(argc >= 3 ? argv[2] : "benchmark/parallix/cursor-reference.txt");
        CheckInvalidChoices();
        std::vector<Computer> devices;
        devices.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& target : Devices()) {
                if (target.backend_ != Backend::CPU && !IsTensorBackend(target.backend_)) {
                    devices.emplace_back(target);
                }
            }
        }
        for (const auto& computer : devices) {
            CheckSnapshots(computer);
        }
        Replay(input, devices, resident, refit);
        std::cout << "Cursor checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
