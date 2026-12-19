/**
 * @file storage-test.cc
 * @brief Verifies sparse page detachment, nested observers and copy isolation after rollback.
 */

#include <surface/mesh.h>
#include <surface/bean/cow-container.h>
#include <soup/bean/cow-segments-container.h>
#include <base/graph/maximum-flow.h>
#include <base/parallel/async.h>
#include <base/parallel/thread.h>

#include <array>
#include <atomic>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace XOS::TS;

/**
 * @brief Reports a failed invariant in the storage test.
 * @param value Value to store or compare.
 * @throws std::runtime_error Storage contract failed.
 */
void Verify(bool value) {
    if (!value) {
        throw std::runtime_error("Storage contract failed");
    }
}

/**
 * @brief Exercises contiguous in the storage test.
 */
void Contiguous() {
    Surface::CowContainer<int> values;
    values.resize(3, 8);
    const auto snapshot = values;
    values.Set(1, 8);
    Verify(&snapshot.GetData() == &values.GetData());
    values.Access(1) = 12;
    values[0]        = 4;
    values.swap(0, 2);
    Verify(snapshot[1] == 8 && values.Ref(1) == 12 && *values.rbegin() == 4);
    values.RemoveIndexedItem(1);
    auto moved = std::move(values);
    Verify(values.empty() && moved.size() == 2 && snapshot.size() == 3);
    values.push_back(42);
    Verify(values.Ref(0) == 42);
}

/**
 * @brief Exercises pages in the storage test.
 */
void Pages() {
    Surface::CowSegmentsContainer<int, 4> cells;
    cells.resize(11, 7);
    const auto      snapshot = cells;
    auto            table    = cells.BuildAccessAccelerator();
    Surface::Status outer;
    cells.Set(4, 7);
    Verify(!outer.HasDataChanged());
    {
        Surface::Status inner;
        cells.Access(4) = 19;
        Verify(inner.HasDataChanged() && table[1][0] == 19);
    }
    Verify(outer.HasDataChanged() && Surface::Status::Current() == &outer);
    Verify(snapshot.Ref(4) == 7 && cells.UnsafePtr(1) != snapshot.UnsafePtr(1));
    Verify(
        cells.UnsafePtr(0) == snapshot.UnsafePtr(0) && cells.UnsafePtr(2) == snapshot.UnsafePtr(2));
    cells.resize(4);
    cells.resize(10, 3);
    Verify(cells.Ref(3) == 7 && cells.Ref(4) == 3 && snapshot.Ref(10) == 7);
    cells      = snapshot;
    auto moved = std::move(cells);
    Verify(cells.empty() && moved.Ref(4) == 7);
    moved[4] = 27;
    Verify(snapshot[4] == 7);
    /*
     * Cross page and directory boundaries in both directions. Truncation on a page
     * boundary must release old handles without overwriting the parent's last block.
     */
    Surface::CowSegmentsContainer<int, 4> blocks;
    blocks.resize(257, 12);
    const auto parent = blocks;
    for (const auto keep : {1u, 4u, 60u, 63u, 64u, 65u, 67u, 128u, 192u, 255u, 256u}) {
        blocks = parent;
        blocks.resize(keep);
        blocks.shrink_to_fit();
        blocks.resize(261, 21);
        blocks.Set(keep - 1, 42);
        std::vector<int> flat;
        blocks.CloneTo(flat);
        Verify(flat.size() == 261 && flat[keep - 1] == 42 && parent.Ref(keep - 1) == 12);
        for (size_t i = keep; i < flat.size(); ++i) {
            Verify(flat[i] == 21);
        }
    }
    XOS::TS::CowSegmentsContainer<float> soup;
    soup.resize(129, 4.f);
    Verify(soup.CountOfCells() == 3);
}

/**
 * @brief Compares eight forked columns with flat arrays through single-page promotion and shrink.
 */
void ForkedPages() {
    using Column = Surface::CowSegmentsContainer<int, 4>;
    std::array<Column, 8>           pages;
    std::array<std::vector<int>, 8> flat;
    std::mt19937                    random(671);
    for (unsigned step = 0; step < 100000; ++step) {
        const auto slot   = random() % pages.size();
        auto&      column = pages[slot];
        auto&      values = flat[slot];
        const auto length = random() % 2 ? random() % 7 : random() % 137;
        const int  value  = int(step + 1);
        switch (random() % 7) {
        case 0: {
            const auto source = random() % pages.size();
            column            = pages[source];
            values            = flat[source];
            Verify(column.SharesStorageWith(pages[source]));
            break;
        }
        case 1:
            column.resize(length, value);
            values.resize(length, value);
            break;
        case 2: column.reserve(length); break;
        case 3: column.shrink_to_fit(); break;
        case 4:
            column.push_back(value);
            values.push_back(value);
            break;
        case 5: column.MakeIndependent(); break;
        default:
            if (!values.empty()) {
                const auto before   = column;
                const auto identity = column.ObserveStorage();
                const auto pos      = random() % values.size();
                auto       table    = column.BuildAccessAccelerator();
                column.Set(pos, value);
                Verify(
                    !column.OwnsStorage(identity) && before.OwnsStorage(identity) &&
                    before.Ref(pos) == values[pos] && table[pos / 4][pos % 4] == value);
                values[pos] = value;
            }
        }
        std::vector<int> actual;
        column.CloneTo(actual);
        Verify(actual == values);
    }
}

/**
 * @brief Exercises attributes in the storage test.
 */
void Attributes() {
    Surface::Mesh mesh;
    auto          key = mesh.AddVertexProperty<int>("v:layer", -1);
    const auto    v   = mesh.AddVertex(1, 2, 3);
    key.Set(v, 12);
    auto before = mesh.MakeSnapshot();
    mesh.SetPosition(v, Surface::Point(1.0000001f, 2, 3));
    key.Set(v, 32);
    Verify(mesh.GetPosition(v)[0] != before->GetPosition(v)[0]);
    Verify(before->GetVertexProperty<int>("v:layer")[v] == 12);
    mesh = *before;
    Verify(mesh.GetPosition(v)[0] == 1 && mesh.GetVertexProperty<int>("v:layer")[v] == 12);
}

/**
 * @brief Exercises tasks in the storage test.
 * @throws std::runtime_error Task failure.
 */
void Tasks() {
    Base::AsyncTaskContainer tasks;
    std::atomic_int          count{0};
    tasks.CommitBegin();
    for (int i = 0; i < 200; ++i) {
        tasks.CommitTask([&]() { ++count; });
    }
    tasks.CommitTask([]() { throw std::runtime_error("Task failure"); });
    tasks.CommitEnd();
    bool failed = false;
    try {
        tasks.WaitAllFinish();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Verify(failed && count == 200 && tasks.IsAllFinish());
    Base::Thread worker([&]() { ++count; });
    worker.join();
    Verify(!worker.joinable() && count == 201);
}

/**
 * @brief Exercises flow in the storage test.
 */
void Flow() {
    Base::MaximumFlow flow;
    flow.Reset(4);
    flow.AddArc(0, 1, 4, 0);
    flow.AddArc(2, 1, 0, 3);
    flow.AddArc(2, 3, 3, 0);
    flow.AddArc(1, 3, 1, 0);
    Verify(flow.Compute() == 4 && flow.Flow(1) == -3);

    /*
     * Choosing the cheapest diagonal first requires a reverse residual arc
     * to avoid the expensive final match.
     */
    flow.Reset(6);
    flow.AddArc(0, 1, 1, 0);
    flow.AddArc(0, 2, 1, 0);
    flow.AddArc(3, 5, 1, 0);
    flow.AddArc(4, 5, 1, 0);
    flow.AddArc(1, 3, 1, 0);
    flow.AddArc(1, 4, 1, 0);
    flow.AddArc(2, 3, 1, 0);
    flow.AddArc(2, 4, 1, 0);

    /*
     * Costs.
     */
    constexpr std::array<int, 8> kCosts{0, 0, 0, 0, 1, 2, 3, 10};
    Verify(flow.ComputeMinimumCost(kCosts) == 2);
    Verify(flow.Flow(4) == 0 && flow.Flow(5) == 1 && flow.Flow(6) == 1 && flow.Flow(7) == 0);
}
}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    Contiguous();
    Pages();
    ForkedPages();
    Attributes();
    Tasks();
    Flow();
}
