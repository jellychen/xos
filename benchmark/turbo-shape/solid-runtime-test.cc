/**
 * @file solid-runtime-test.cc
 * @brief Exercises cancellation at every import checkpoint and across worker scope boundaries.
 */

#include <solid/execution.h>
#include <solid/solid.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Keeps regression assertions enabled in optimized builds.
 * @param valid Expected condition.
 * @param message Failure diagnostic.
 * @throws std::runtime_error When an invariant fails.
 */
void Check(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Serial STEP observer that requests a stop on a chosen notification.
 */
class Probe final : public Watch {
public:

    /**
     * @brief Stop notification, callback count and progress within the current stage.
     */
    std::size_t after_ = SIZE_MAX, reports_ = 0, done_ = 0, total_ = 0;

    /**
     * @brief Whether conversion has begun and whether the trace remains consistent.
     */
    bool converting_ = false, valid_ = true;

    /**
     * @brief Checks only the completed callbacks, without spending operation polls.
     * @return True from the requested callback onward.
     */
    [[nodiscard]] bool Cancelled() const noexcept override {
        return reports_ >= after_;
    }

    /**
     * @brief Checks stage order, endpoints and monotone progress before requesting cancellation.
     * @param stage Reading or converting.
     * @param done Completed bytes or items.
     * @param total Total number of bytes or items.
     */
    void Progress(std::string_view stage, std::size_t done, std::size_t total) noexcept override {
        if (!reports_) {
            valid_ &= stage == "reading" && done == 0;
            total_ = total;
        }
        if (!converting_ && stage == "converting") {
            valid_ &= done_ == total_ && done == 0;
            converting_ = true;
            total_      = total;
            done_       = 0;
        }
        valid_ &= !Cancelled() && stage == (converting_ ? "converting" : "reading") &&
                  total == total_ && done >= done_ && done <= total;
        done_ = done;
        ++reports_;
    }
};

/**
 * @brief Rejects any visible partial assembly, surface, cloud or mesh.
 * @param result Pending document returned after cancellation.
 */
void Empty(const Geometry& result) {
    Check(
        !result && result.status_ == ReadStatus::CANCELLED &&
            result.format_ == GeometryFormat::STEP && result.bodies_.empty() &&
            result.assembly_.parts_.empty() && result.circular_sheets_.empty() &&
            result.curves_.empty() && result.surfaces_.empty() && result.mesh_.Empty() &&
            result.cloud_.Empty(),
        "published a cancelled candidate");
}

/**
 * @brief Replays the same input with a stop at every poll and callback including the last.
 * @param load Reusable file or memory reader.
 * @param items Expected number of decoded geometric roots.
 * @return Number of cancellation points actually checked.
 */
template <class Reader>
std::size_t Interrupt(const Reader& load, std::size_t items) {
    const auto  counter = CancelToken::AfterPolls(UINT64_MAX);
    const auto  probe   = std::make_shared<Probe>();
    std::string original;
    {
        const WorkScope budget(counter);
        const WorkScope observed(probe);
        const auto      baseline = load();
        Check(
            baseline && probe->valid_ && probe->converting_ && probe->done_ == items &&
                probe->total_ == items && probe->reports_ > items,
            "incomplete progress");
        Check(SaveGeometry(baseline, GeometryFormat::STEP, original), "baseline export");
    }
    const auto polls = counter.Polls().value();
    Check(polls > probe->reports_, "missing final cancellation check");
    for (std::uint64_t i = 1; i <= polls; ++i) {
        const auto      token = CancelToken::AfterPolls(i);
        const WorkScope limited(token);
        Empty(load());
        Check(token.Polls() == i, "work continued after counted stop");
    }
    for (std::size_t i = 0; i <= probe->reports_; ++i) {
        const auto watcher = std::make_shared<Probe>();
        watcher->after_    = i;
        const WorkScope observed(watcher);
        Empty(load());
        Check(watcher->reports_ == i && watcher->valid_, "observer called after stop");
    }
    std::string next;
    Check(
        SaveGeometry(load(), GeometryFormat::STEP, next) && original == next,
        "cancelled import affected next job");
    return polls + probe->reports_ + 1;
}

/**
 * @brief Covers standalone geometry, an assembly and on-disk splines in the two STEP readers.
 * @return Number of forced interruptions.
 */
std::size_t Import() {
    Geometry source;
    source.bodies_ = {Box({2, 4, 6}), Box({4, 3, 2}, {8, 2, 4})};
    source.assembly_.parts_.push_back({
        "Parts", {0, 1},
         {}
    });
    std::string bytes;
    Check(SaveGeometry(source, GeometryFormat::STEP, bytes), "assembly fixture");
    const auto  snapshot = bytes;
    std::size_t tested   = Interrupt([&] { return LoadGeometry(bytes); }, 2);
    Check(snapshot == bytes && LoadGeometry(bytes).Instances().size() == 2, "assembly changed");

    Geometry curves;
    for (unsigned i = 0; i < 129; ++i) {
        const double x = i;
        curves.curves_.push_back(Curve::Line({x, -1., 0.}, {x, 1., 2.}).value());
    }
    Check(SaveGeometry(curves, GeometryFormat::STEP, bytes), "spline fixture");
    tested += Interrupt([&] { return LoadGeometry(bytes, GeometryFormat::STEP); }, 129);
    const auto path = std::filesystem::path(TS_SOLID_FIXTURES) / "splines.step";
    const auto file = LoadGeometryFile(path);
    Check(file && file.surfaces_.size() == 2 && !file.curves_.empty(), "source file");
    tested += Interrupt(
        [&] { return LoadGeometryFile(path); }, file.curves_.size() + file.surfaces_.size());
    return tested;
}

/**
 * @brief Replays each possible stop until the first successful completion.
 * @param run Operation whose normal output is known to be nonempty.
 * @return Number of interrupted calls.
 */
template <class Operation>
std::size_t Replay(const Operation& run) {
    const auto counter = CancelToken::AfterPolls(UINT64_MAX);
    {
        const WorkScope counted(counter);
        Check(run(), "baseline operation");
    }
    const auto count = counter.Polls().value();
    Check(count >= 2 && count < 1024, "unexpected modelling poll count");
    for (std::uint64_t i = 1; i <= count; ++i) {
        const auto      token = CancelToken::AfterPolls(i);
        const WorkScope limited(token);
        Check(!run() && token.Polls() == i, "result or work after cancellation");
    }
    Check(run(), "operation did not recover");
    return count;
}

/**
 * @brief Checks real boolean calls, their retained handles, an uncapped sweep and rendering.
 * @return Number of interrupted calls.
 */
std::size_t Modelling() {
    const auto  a     = HeldKernel::Hold(Box({2., 2., 2.})).value();
    const auto  b     = HeldKernel::Hold(Box({2., 2., 2.}, {1., 0., 0.})).value();
    const auto* left  = &a.Native().Shell();
    const auto* right = &b.Native().Shell();
    std::size_t total = 0;
    for (const auto op : {BoolOp::UNION, BoolOp::INTERSECT, BoolOp::CUT}) {
        total += Replay([&] {
            const auto parts = HeldKernel::Boolean(a, b, op);
            if (parts) {
                Check(
                    parts->size() == 1 && parts->front().Native().Check() &&
                        parts->front().Native().Volume() == (op == BoolOp::UNION ? 12. : 4.),
                    "boolean shape changed");
            }
            return parts.has_value();
        });
    }
    total += Replay([&] {
        const auto empty = Boolean(a.Native(), a.Native(), BoolOp::CUT);
        Check(!empty || empty->empty(), "identity subtraction");
        return empty.has_value();
    });
    std::vector<HeldBody> operands;
    for (unsigned i = 0; i < 8; ++i) {
        operands.push_back(HeldKernel::Hold(Box({2., 2., 2.}, {double(i), 0., 0.})).value());
    }
    total += Replay([&] {
        const auto parts = HeldKernel::UnionAll(operands);
        if (parts) {
            Check(
                parts->size() == 1 && parts->front().Native().Check() &&
                    parts->front().Native().Volume() == 36.,
                "invalid merged volume");
        }
        return parts.has_value();
    });
    Check(
        left == &a.Native().Shell() && right == &b.Native().Shell() && a.Native().Volume() == 8. &&
            b.Native().Volume() == 8. && a.Native().Check() && b.Native().Check(),
        "mutated operands");

    const std::array chains{SketchChain{CircularArc{{1., 2.}, 3., 0., 2. * std::numbers::pi}}};
    const auto       make = [&] { return HeldKernel::ExtrudeSheet({}, chains, -2., 3.); };
    total += Replay([&] { return make().has_value(); });
    const auto sheet = make().value();
    total += Replay([&] {
        const auto mesh = sheet.Triangulate(.001);
        if (!mesh) {
            Check(
                mesh.status_ == MeshStatus::CANCELLED && mesh.triangles_.empty() &&
                    mesh.positions_.empty() && mesh.normals_.empty() && mesh.uvs_.empty() &&
                    mesh.weld_.empty() && mesh.triangle_faces_.empty(),
                "partial render mesh");
        }
        return bool(mesh);
    });
    return total;
}

/**
 * @brief Verifies nesting, explicit masking, exception restoration and cross-thread cancellation.
 */
void Scopes() {
    const Stop      job;
    const WorkScope parent(job);
    const auto      watch = std::make_shared<Probe>();
    const WorkScope observer(watch);
    const auto      counted = CancelToken::AfterPolls(4);
    try {
        const WorkScope operation(counted);
        const WorkScope cleared(WorkContext{});
        Check(
            !WorkScope::StopToken() && !WorkScope::Current().watch_ && !WorkScope::Cancelled(),
            "worker inherited stale hooks");
        throw 1;
    } catch (int) {
        Check(
            !WorkScope::Current().token_ && WorkScope::Current().watch_ == watch &&
                WorkScope::StopToken() && !WorkScope::Cancelled() && counted.Polls() == 0,
            "exception restoration");
    }

    const auto        context  = WorkScope::Current();
    std::atomic<bool> observed = false;
    std::thread       worker([&] {
        if (WorkScope::StopToken() || WorkScope::Current().watch_) {
            return;
        }
        {
            const WorkScope scope(context);
            if (!WorkScope::StopToken() || WorkScope::Current().watch_ != watch) {
                return;
            }
            job.Request();
        }
        observed = !WorkScope::StopToken() && !WorkScope::Current().watch_;
    });
    worker.join();
    Check(observed && WorkScope::Cancelled(), "cross-thread job cancellation");
    const Stop      nested;
    const WorkScope dependent(nested);
    Check(WorkScope::Cancelled() && !nested.IsStopped(), "late child of stopped parent");
}

/**
 * @brief Validates task-local propagation and deterministic counted dispatch.
 */
void Workers() {
    const Stop               job;
    const WorkScope          running(job);
    const auto               observer = std::make_shared<Probe>();
    const WorkScope          observed(observer);
    std::atomic<std::size_t> work = 0;
    Detail::ForRows(8192, 16, [&](std::size_t first, std::size_t last) {
        if (WorkScope::Current().watch_ == observer && WorkScope::StopToken() &&
            !WorkScope::Cancelled()) {
            work.fetch_add(last - first, std::memory_order_relaxed);
        }
    });
    Check(work == 8192, "lost worker context");
    const auto      token = CancelToken::WithFuel(11);
    const WorkScope limited(token);
    const auto      owner = std::this_thread::get_id();
    Detail::ForRows(8192, 16, [&](std::size_t first, std::size_t last) {
        Check(
            std::this_thread::get_id() == owner && !first && last == 8192, "counted worker order");
        for (auto i = first; i < last && !WorkScope::Cancelled(); ++i) {
            ++work;
        }
    });
    Check(
        work == 8203 && token.OutOfFuel() == std::pair<std::uint64_t, std::uint64_t>{12, 11},
        "fuel accounting");
}

/**
 * @brief Checks off-thread execution, exception containment and joining for each drawing width.
 * @param trace Whether to write the ordered replay records.
 */
void Drawing(bool trace) {
    const Stop      job;
    const WorkScope running(job);
    const auto      observer = std::make_shared<Probe>();
    const WorkScope observed(observer);
    const auto      owner = std::this_thread::get_id();
    for (std::size_t count = 2; count <= DrawingWorkers::kMaxThreads; ++count) {
        for (unsigned mode = 0; mode < 3; ++mode) {
            std::atomic<unsigned> calls{}, finished{}, invalid{};
            const auto            started = DrawingWorkers::Run(count, [&] {
                const auto i = calls.fetch_add(1);
                if (std::this_thread::get_id() == owner || !WorkScope::StopToken() ||
                    WorkScope::Current().watch_ != observer) {
                    ++invalid;
                }
                if (mode == 2 || (mode == 1 && i == 0)) {
                    throw std::runtime_error("drawing worker failed");
                }
                ++finished;
            });
#if defined(TS_SERIAL) || defined(__wasm__)
            Check(!started && calls == 0 && finished == 0, "drawing serial fallback");
#else
            const auto expected = mode == 2 ? 0 : count - mode;
            Check(started && calls == count && finished == expected, "drawing worker join");
#endif
            Check(
                invalid == 0 && WorkScope::Current().watch_ == observer, "drawing worker context");
            if (trace) {
                std::cout << count << ' ' << mode << ' ' << started << ' ' << calls << ' '
                          << finished << '\n';
            }
        }
    }
    std::atomic<unsigned> calls{};
    const auto            record = [&] { ++calls; };
    Check(
        !DrawingWorkers::Run(1, record) && !DrawingWorkers::Run(65, record) &&
            !DrawingWorkers::Run(2, {}),
        "invalid drawing workers");
    const WorkScope limited(CancelToken::WithFuel(1));
    Check(
        !DrawingWorkers::Run(2, record) && calls == 0 && !WorkScope::Cancelled(),
        "drawing counted fallback");
}

/**
 * @brief Requests a stop while dependent jobs are being linked.
 * @param count Independent races. A completed registration must observe a concurrent stop.
 */
void Registration(std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        const Stop      parent, child;
        const WorkScope first(parent);
        std::thread     worker([&] { parent.Request(); });
        const WorkScope second(child);
        worker.join();
        Check(WorkScope::Cancelled() && !child.IsStopped(), "lost stop during registration");
    }
}
}

/**
 * @brief Runs all interruption and propagation checks with assertions disabled.
 * @param argc Number of process arguments.
 * @param argv Optional race count or --drawing for the worker trace.
 * @return Zero only after complete success.
 */
int main(int argc, char** argv) {
    try {
        const bool trace = argc > 1 && std::string_view(argv[1]) == "--drawing";
        Drawing(trace);
        if (trace) {
            return 0;
        }
        Scopes();
        Workers();
        Registration(argc > 1 ? std::stoull(argv[1]) : 64);
        const auto tested = Import();
        const auto edits  = Modelling();
        Check(
            !WorkScope::Cancelled() && !WorkScope::StopToken() && !WorkScope::Current().watch_,
            "controls leaked from a job");
        std::cout << "STEP interruption points=" << tested << ", modelling=" << edits
                  << " and worker checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
