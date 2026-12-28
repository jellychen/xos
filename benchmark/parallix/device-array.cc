/**
 * @file device-array.cc
 * @brief Verify resident work across independent runs, task graphs and dense layers.
 */

#include <parallix/parallix.h>
#include <parallix/core/launch.h>
#include <parallix/core/tape.h>
#include <parallix/core/nodes/dense.h>
#include <parallix/core/nodes/diagnostic.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/tile-fft.h>
#include <parallix/core/nodes/tile-view.h>
#include <parallix/core/nodes/vector.h>
#include <parallix/core/task-graph.h>

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Reject a test if the invalid call was silently accepted.
 * @param operation Invocation expected to fail before submission.
 * @throws std::runtime_error When validation did not occur.
 */
template <typename Function>
void Reject(Function operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Invalid device array accepted");
}

/**
 * @brief Match the bits of every downloaded value, including signed zero.
 * @param actual Observed values.
 * @param expected Reference values.
 * @param location Call site identifying the failing computation.
 * @throws std::runtime_error For a missing or changed value.
 */
void Check(
    std::span<const float> actual,
    std::span<const float> expected,
    std::source_location   location = std::source_location::current()) {
    if (actual.size() != expected.size()) {
        throw std::runtime_error("Incorrect resident length");
    }
    for (std::size_t i = 0; i < actual.size(); ++i) {
        if (std::bit_cast<std::uint32_t>(actual[i]) != std::bit_cast<std::uint32_t>(expected[i])) {
            throw std::runtime_error(
                "Device array mismatch on line " + std::to_string(location.line()) + " at " +
                std::to_string(i) + ", expected " + std::to_string(expected[i]) + ", received " +
                std::to_string(actual[i]));
        }
    }
}

/**
 * @brief Reuse both FFT planes across resident calls without staging intermediate values.
 * @param computer Bound target for host and resident maps.
 * @param gpu Whether the target counts native queue submissions.
 * @throws std::runtime_error For unexpected transfers, split dispatches or changed components.
 */
void CheckComplexMap(const Computer& computer, bool gpu) {
    /*
     * Each block has two rows of four samples followed by padding.
     * Nonzero padding in the inputs must not be exported as a result.
     */
    constexpr unsigned       kSize = 128;
    std::array<float, kSize> real{}, imag{}, binsX{}, binsY{}, samplesX{}, samplesY{};
    for (unsigned base : {0u, 64u}) {
        for (unsigned row : {base, base + 4}) {
            real[row]     = row ? -2.f : 1.f;
            imag[row]     = row ? 3.f : -4.f;
            samplesX[row] = real[row] * 4.f;
            samplesY[row] = imag[row] * 4.f;
            for (unsigned i = row; i < row + 4; ++i) {
                binsX[i] = real[row];
                binsY[i] = imag[row];
            }
        }
        real[base + 9] = imag[base + 12] = 99;
    }

    /*
     * Snapshot both result columns only on explicit retrieval. A shaped
     * transform returns shared tiles, which Map exports in logical order.
     */
    const auto forward = [](Value x, Value y) {
        return TileFft({TileFromLanes({2, 4}, x), TileFromLanes({2, 4}, y)});
    };
    const auto x = computer.Upload(real), y = computer.Upload(imag);
    const auto before   = computer.ArrayTransfers();
    const auto [u, v]   = computer.Map(x, y, forward);
    const auto [rx, ry] = computer.Map(u, v, [](Value a, Value b) {
        return TileIfft({TileFromLanes({2, 4}, a), TileFromLanes({2, 4}, b)});
    });
    const auto pending  = computer.ArrayTransfers();
    if (pending.uploaded_bytes_ != before.uploaded_bytes_ ||
        pending.downloaded_bytes_ != before.downloaded_bytes_ ||
        pending.submissions_ - before.submissions_ != (gpu ? 2u : 0u)) {
        throw std::runtime_error("Unexpected complex array transfer or submission");
    }
    Check(u.Get(), binsX);
    Check(v.Get(), binsY);
    Check(rx.Get(), samplesX);
    Check(ry.Get(), samplesY);
    if (computer.ArrayTransfers().downloaded_bytes_ !=
        before.downloaded_bytes_ + 4 * sizeof(real)) {
        throw std::runtime_error("Unexpected complex download size");
    }

    /*
     * The host adapter must expand the same pair. A separate three-output
     * map exercises ordinary component handles without shared storage.
     */
    const auto [hx, hy] = computer.MapHost(real, imag, forward);
    Check(hx, binsX);
    Check(hy, binsY);
    const auto [a, b, c] = computer.Map(x, y, [](Value r, Value i) { return Vector3{r, i, r}; });
    Check(a.Get(), real);
    Check(b.Get(), imag);
    Check(c.Get(), real);
}

/**
 * @brief Check a shared branch, real Warp adjoints and lazy unary-chain access.
 * @param computer Device shared by independent forward and reverse submissions.
 * @throws std::runtime_error For a changed word or implicit host transfer.
 */
void WarpTape(const Computer& computer) {
    /*
     * Use non-dyadic inputs to expose rounding differences between a seeded
     * pullback and multiplying a pre-rounded unit derivative by the seed.
     */
    constexpr std::size_t     kCount = 257;
    std::array<float, kCount> data, scale, weights;
    for (int i = 0; i < static_cast<int>(kCount); ++i) {
        data[i]    = (i * 37 % 263 - 131) / 59.f;
        scale[i]   = (i * 19 % 251 - 125) / 43.f;
        weights[i] = (i * 13 % 79 - 39) / 17.f;
    }
    const auto x      = computer.Upload(data);
    const auto y      = computer.Upload(scale);
    const auto seed   = computer.Upload(weights);
    const auto before = computer.ArrayTransfers();
    Tape       tape(computer);
    int        calls        = 0;
    const auto p            = tape.Map(x, y, [&](auto a, auto b) {
        ++calls;
        return a * b + 0.125f;
    });
    const auto q            = tape.Map(p, p, [](auto a, auto b) { return a * b; });
    const auto r            = tape.Map(p, y, [](auto a, auto b) { return a * 0.375f - b; });
    const auto out          = tape.Map(q, r, [](auto a, auto b) { return (a + b) * b; });
    const auto targets      = std::array{x, y, p};
    const auto recorded     = computer.ArrayTransfers();
    const auto [dx, dy, dp] = tape.Gradients(out, targets, seed);
    const auto batches      = computer.ArrayTransfers().submissions_ - recorded.submissions_;
    if (recorded.submissions_ > before.submissions_ && batches != 1) {
        throw std::runtime_error("Branched tape required multiple GPU submissions");
    }
    const auto [ux, uy, up] = tape.Gradients(out, targets);
    const auto again        = tape.Gradient(out, x, seed);
    const auto reuse        = computer.Map(dx, again, [](auto a, auto b) { return a - b; });
    /*
     * Both seeded intermediates also receive contributions from out.
     * Alias the weights with the primal inputs to detect accidental writes.
     */
    const auto roots      = std::array{q, r, out};
    const auto leaves     = std::array{x, y};
    const auto startMulti = computer.ArrayTransfers();
    const auto [mx, my]   = tape.Gradients(roots, leaves, std::array{x, y, seed});
    const auto multi      = computer.ArrayTransfers().submissions_ - startMulti.submissions_;
    if (recorded.submissions_ > before.submissions_ && multi != 1) {
        throw std::runtime_error("Multiple tape roots required separate submissions");
    }
    const auto [vx, vy] = tape.Gradients(roots, leaves);
    const auto after    = computer.ArrayTransfers();
    if (calls != 1 || before.downloaded_bytes_ != after.downloaded_bytes_ ||
        before.uploaded_bytes_ != after.uploaded_bytes_) {
        throw std::runtime_error("Tape evaluated a callback twice or staged intermediate values");
    }

    /*
     * Read exactly one gradient first, then compare all three adjoints
     * and the primal under two independent seed choices.
     */
    std::ifstream reference("benchmark/parallix/device-tape-reference.txt");
    const auto    read = [&](std::size_t count) {
        std::vector<float> values(count);
        for (auto& value : values) {
            std::uint32_t bits = 0;
            if (!(reference >> std::hex >> bits)) {
                throw std::runtime_error("Incomplete Warp tape reference");
            }
            value = std::bit_cast<float>(bits);
        }
        return values;
    };
    const auto forward  = read(kCount);
    const auto expected = read(kCount);
    Check(dx.Get(), expected);
    if (computer.ArrayTransfers().downloaded_bytes_ !=
        before.downloaded_bytes_ + kCount * sizeof(float)) {
        throw std::runtime_error("Tape downloaded unrequested gradients");
    }
    Check(out.Get(), forward);
    Check(dy.Get(), read(kCount));
    Check(dp.Get(), read(kCount));
    Check(out.Get(), read(kCount));
    Check(ux.Get(), read(kCount));
    Check(uy.Get(), read(kCount));
    Check(up.Get(), read(kCount));
    Check(again.Get(), expected);
    Check(reuse.Get(), std::array<float, kCount>{});
    Check(seed.Get(), weights);
    Check(mx.Get(), read(kCount));
    Check(my.Get(), read(kCount));
    Check(vx.Get(), read(kCount));
    Check(vy.Get(), read(kCount));
    Check(x.Get(), data);
    Check(y.Get(), scale);

    /*
     * Keep the original host convenience API lazy and verify that Values
     * retrieves the last primal only once even across repeated replays.
     */
    Tape       chain(computer, std::array{-1.5f, -0.25f, 0.f, 0.5f, 1.25f});
    const auto start = computer.ArrayTransfers();
    chain.Map([](auto v) { return v * v + Sin(v); }).Map([](auto v) { return v * v + 0.5f * v; });
    const auto gradient = chain.BackwardDevice();
    const auto pending  = computer.ArrayTransfers();
    if (start.downloaded_bytes_ != pending.downloaded_bytes_ ||
        start.uploaded_bytes_ != pending.uploaded_bytes_) {
        throw std::runtime_error("Unary tape performed a transfer during replay");
    }
    Check(chain.Values(), read(5));
    Check(gradient.Get(), read(5));
    Check(chain.Values(), read(5));
    Check(chain.Backward(std::array{0.f, 1.f, 2.f, 3.f, -1.f}), read(5));
    if (computer.ArrayTransfers().downloaded_bytes_ != start.downloaded_bytes_ + 60 ||
        !(reference >> std::ws).eof()) {
        throw std::runtime_error("Unexpected tape transfer or trailing reference words");
    }
    std::cout
        << "Resident Warp tape " << Name(computer.Target().backend_)
        << " words=3104 unequal=0 intermediate_bytes=0 gradient_bytes=1028 reverse_submissions="
        << batches << " multi_root_submissions=" << multi << '\n';
}

/**
 * @brief Verify shape, ownership and saved-primal invariants during replay.
 * @param computer Context under test.
 * @throws std::runtime_error For a stale replay or a changed gradient.
 */
void TapeCases(const Computer& computer) {
    const auto square = [](auto a) { return a * a; };
    const auto add    = Kernel([] {
        const auto data = Buffer("data");
        data.Store(Tid(), data[Tid()] + 1.f);
    });
    const auto x      = computer.Upload({1, 2, 3, 4, 5, 6}).Reshape({2, 3}).Flip(1);
    const auto other  = computer.Zeros(2);
    Tape       tape(computer);
    const auto y                         = tape.Map(x, square);
    const auto z                         = tape.Map(other, square);
    const auto [dx, repeated, unrelated] = tape.Gradients(y, std::array{x, x, z});
    if (!std::ranges::equal(dx.Shape(), x.Shape())) {
        throw std::runtime_error("Gradient shape changed");
    }
    Check(dx.Get(), std::array{6.f, 4.f, 2.f, 12.f, 10.f, 8.f});
    Check(repeated.Get(), dx.Get());
    Check(unrelated.Get(), std::array{0.f, 0.f});
    Check(tape.Gradient(y, x, x).Get(), std::array{18.f, 8.f, 2.f, 72.f, 50.f, 32.f});
    Reject([&] { (void)tape.Gradient(y, x, y.Transpose()); });
    Reject([&] { (void)tape.Gradient(y, computer.Zeros(6)); });
    Reject([&] { (void)tape.Map(x.Flip(1), square); });
    Reject([&] { (void)tape.Map(x, x.Transpose(), [](auto a, auto b) { return a + b; }); });
    const Computer foreign(computer.Target());
    Reject([&] { (void)tape.Map(foreign.Zeros(3), square); });
    Reject([&] { (void)tape.Gradient(y, x, foreign.Zeros(6).Reshape({2, 3})); });

    /*
     * Writes through aliases invalidate all affected paths. A change in
     * an unrelated branch must not block replay of a valid subgraph.
     */
    computer.Write(other, std::array{2.f, 3.f});
    Reject([&] { (void)tape.Gradient(z, other); });
    Check(tape.Gradient(y, x).Get(), dx.Get());
    computer.Write(x.Slice(0, 1, 1), std::array{3.f, 4.f, 5.f});
    Reject([&] { (void)tape.Gradient(y, x); });
    for (const auto graph : {false, true}) {
        Tape chain(computer, x);
        chain.Map(square);
        const auto saved = chain.Output();
        chain.Map(square);
        if (graph) {
            computer.Run(TaskGraph{add}, saved.Transpose());
        } else {
            computer.Run(add, saved);
        }
        Reject([&] { (void)chain.BackwardDevice(); });
    }
    /*
     * A long chain alternates between two scratch arrays, including its
     * implicit seed. Every primal except the last output is read once.
     */
    Tape deep(computer, x);
    for (int i = 0; i < 64; ++i) {
        deep.Map([](auto a) { return a * -1.f + 0.25f; });
    }
    const auto before   = computer.ArrayTransfers();
    const auto gradient = deep.BackwardDevice();
    const auto after    = computer.ArrayTransfers();
    if (before.uploaded_bytes_ != after.uploaded_bytes_ ||
        before.downloaded_bytes_ != after.downloaded_bytes_ ||
        (before.submissions_ && (after.submissions_ != before.submissions_ + 1 ||
                                 after.device_bindings_ != before.device_bindings_ + 66))) {
        throw std::runtime_error("Tape scratch space grew with the chain");
    }
    Check(gradient.Get(), std::array{1.f, 1.f, 1.f, 1.f, 1.f, 1.f});
    /*
     * Requesting the last intermediate must stop the reverse traversal
     * after one kernel. The seed, intermediate and gradient are the only
     * three direct bindings, regardless of the preceding chain length.
     */
    const auto intermediate = deep.Output();
    deep.Map([](auto a) { return a * 3.f; });
    const auto start   = computer.ArrayTransfers();
    const auto partial = deep.Gradient(deep.Output(), intermediate);
    const auto end     = computer.ArrayTransfers();
    if (start.uploaded_bytes_ != end.uploaded_bytes_ ||
        start.downloaded_bytes_ != end.downloaded_bytes_ ||
        (start.submissions_ && (end.submissions_ != start.submissions_ + 1 ||
                                end.device_bindings_ != start.device_bindings_ + 3))) {
        throw std::runtime_error("Tape replayed the prefix of a partial gradient");
    }
    Check(partial.Get(), std::array{3.f, 3.f, 3.f, 3.f, 3.f, 3.f});

    /*
     * Keep the sibling primal for multiplication while discarding its own
     * derivative. Requesting both the root and a leaf must preserve seeds.
     */
    const auto sibling = computer.Upload({4, 5, 6});
    const auto leaf    = computer.Upload({1, 2, 3});
    Tape       branches(computer);
    const auto left             = branches.Map(leaf, square);
    const auto right            = branches.Map(sibling, square);
    const auto product          = branches.Map(left, right, [](auto a, auto b) { return a * b; });
    const auto [self, selected] = branches.Gradients(product, std::array{product, leaf}, sibling);
    Check(selected.Get(), std::array{128.f, 500.f, 1296.f});
    Check(self.Get(), std::array{4.f, 5.f, 6.f});
    Check(branches.Gradient(left, right).Get(), std::array{0.f, 0.f, 0.f});
    const auto [both, inner] = branches.Gradients(product, std::array{leaf, left});
    Check(both.Get(), std::array{32.f, 100.f, 216.f});
    Check(inner.Get(), std::array{16.f, 25.f, 36.f});
    std::cout << "Resident partial tape " << Name(computer.Target().backend_)
              << " skipped_stages=64 intermediate_bytes=0 direct_bindings="
              << end.device_bindings_ - start.device_bindings_ << std::endl;

    /*
     * Track an independent domain on the same tape, with a different
     * shape and a strided seed. The returned seed adjoint must be private.
     */
    const auto small    = computer.Upload({2, 4});
    const auto isolated = branches.Map(small, square);
    const auto roots    = std::array{isolated, product};
    const auto targets  = std::array{small, isolated, leaf};
    const auto [ds, dw, dl] =
        branches.Gradients(roots, targets, std::array{small.Flip(0), sibling});
    Check(ds.Get(), std::array{16.f, 16.f});
    Check(dw.Get(), std::array{4.f, 2.f});
    Check(dl.Get(), selected.Get());
    Reject([&] { (void)branches.Gradients(std::array{left, left}, targets); });
    Reject([&] { (void)branches.Gradients(roots, targets, std::array{small}); });
    Reject([&] { (void)branches.Gradients(roots, targets, std::array{small, small}); });
    Reject([&] { (void)branches.Gradients(std::span<const DeviceArray>{}, targets); });
    Reject([&] { (void)branches.Gradients(roots, targets, std::array{small, foreign.Zeros(3)}); });

    Tape empty(computer, computer.Zeros(0));
    if (!empty.Map(square).BackwardDevice().Get().empty()) {
        throw std::runtime_error("Empty tape produced a gradient");
    }
}

/**
 * @brief Verify two different launch domains without retrieving hidden activations.
 * @param computer Selected execution context.
 * @throws std::runtime_error On a changed output, premature release or compute failure.
 */
void DenseChain(const Computer& computer) {
    const auto result = computer.Zeros(2);
    {
        /*
         * All intermediate handles die before the first explicit read.
         * Committed commands must retain their own native resources.
         */
        const auto x  = computer.Upload(std::array{1.f, 2.f, 3.f, -1.f, 0.f, 2.f});
        const auto w  = computer.Upload(std::array{1.f, 0.f, 2.f, 0.f, 1.f, -1.f});
        const auto b  = computer.Upload(std::array{1.f, 2.f});
        const auto h  = computer.Zeros(4);
        const auto w2 = computer.Upload(std::array{2.f, -3.f});
        const auto b2 = computer.Upload(std::array{1.f});
        computer.Run(Dense(3, 2, true), {x, w, b, h});
        computer.Run(Dense(2, 1), {h, w2, b2, result});
    }
    Check(computer.Read(result), std::array{14.f, 9.f});
}

/**
 * @brief Verify lazy result handles, branching, repeated sources and later reuse.
 * @param computer Context under test.
 * @throws std::runtime_error On eager downloads or incorrect results.
 */
void MapChain(const Computer& computer) {
    const auto before = computer.ArrayTransfers();
    const auto x      = computer.Upload({1, 2, 3});
    const auto y      = computer.Map(x, [](auto v) { return v * 2.f; });
    const auto [sum, product] =
        computer.Map(x, y, [](auto a, auto b) { return std::array{a + b, a * b}; });
    const auto twice  = computer.Map(y, y, [](auto a, auto b) { return a + b; });
    const auto queued = computer.ArrayTransfers();
    if (queued.uploaded_bytes_ != before.uploaded_bytes_ + 12 ||
        queued.downloaded_bytes_ != before.downloaded_bytes_) {
        throw std::runtime_error("Map copied intermediate results");
    }
    Check(sum.Get(), std::array{3.f, 6.f, 9.f});
    const auto reused = computer.Map(sum, product, [](auto a, auto b) { return a + b; });
    if (computer.ArrayTransfers().downloaded_bytes_ != before.downloaded_bytes_ + 12) {
        throw std::runtime_error("Get downloaded unrelated arrays");
    }
    Check(reused.Get(), std::array{5.f, 14.f, 27.f});
    Check(twice.Get(), std::array{4.f, 8.f, 12.f});
    std::array<float, 3> snapshot;
    y.Get(snapshot);
    Check(snapshot, std::array{2.f, 4.f, 6.f});
    Check(x.Get(), std::array{1.f, 2.f, 3.f});
    Reject([&] { (void)computer.Map(x, computer.Zeros(1), [](auto a, auto b) { return a + b; }); });
    Reject([&] { x.Get(std::span(snapshot).first(2)); });

    /*
     * Keep only the output alive. The submitting computer, temporary
     * input and recorded kernel all disappear before the explicit Get.
     */
    const auto orphan = [&] {
        const Computer local(computer.Target());
        return local.Map(local.Upload({4, 5}), [](auto v) { return v * v; });
    }();
    Check(orphan.Get(), std::array{16.f, 25.f});

    /*
     * Drop all handles and the computer with work still queued. Teardown
     * may wait for release but must not perform a final host download.
     */
    {
        const Computer local(computer.Target());
        const auto     unused = local.Map(local.Upload({1, 2}), [](auto v) { return v + 1.f; });
        if (unused.Size() != 2 || local.ArrayTransfers().downloaded_bytes_) {
            throw std::runtime_error("Discarding a result requested a download");
        }
    }

    /*
     * Replacing the only reference on each iteration must never trigger
     * a download or invalidate a buffer still in use by earlier commands.
     */
    const auto source = computer.Upload({1, 2, 3});
    const auto next   = [](auto v) { return v + 1.f; };
    auto       state  = source;
    (void)computer.Map(source, next);
    (void)computer.Iterate(source, 1024, next);
    computer.Synchronize();
    using Clock      = std::chrono::steady_clock;
    const auto start = computer.ArrayTransfers();
    const auto begin = Clock::now();
    for (unsigned step = 0; step < 1024; ++step) {
        state = computer.Map(state, next);
    }
    computer.Synchronize();
    const auto chainTime = Clock::now() - begin;
    const auto end       = computer.ArrayTransfers();
    if (end.uploaded_bytes_ != start.uploaded_bytes_ ||
        end.downloaded_bytes_ != start.downloaded_bytes_ ||
        (start.submissions_ && (end.submissions_ - start.submissions_ != 1024 ||
                                end.device_bindings_ - start.device_bindings_ != 2048))) {
        throw std::runtime_error("Map chain copied or failed to rebind a device array");
    }
    Check(state.Get(), std::array{1025.f, 1026.f, 1027.f});
    std::cout << "Resident Map " << Name(computer.Target().backend_)
              << " steps=1024 intermediate_bytes=0 result_bytes="
              << computer.ArrayTransfers().downloaded_bytes_ - end.downloaded_bytes_ << '\n';

    /*
     * A single explicitly requested scalar recurrence must retain the
     * same bits with only two bindings and one submission on GPU paths.
     */
    const auto beforeLoop = computer.ArrayTransfers();
    unsigned   recordings = 0;
    const auto loopStart  = Clock::now();
    const auto result     = computer.Iterate(source, 1024, [&](auto value) {
        ++recordings;
        return next(value);
    });
    computer.Synchronize();
    const auto loopTime  = Clock::now() - loopStart;
    const auto afterLoop = computer.ArrayTransfers();
    const auto submitted = afterLoop.submissions_ - beforeLoop.submissions_;
    if (recordings != 1 || afterLoop.uploaded_bytes_ != beforeLoop.uploaded_bytes_ ||
        afterLoop.downloaded_bytes_ != beforeLoop.downloaded_bytes_ ||
        submitted != (start.submissions_ ? 1u : 0u) ||
        afterLoop.device_bindings_ - beforeLoop.device_bindings_ != 2 * submitted) {
        throw std::runtime_error("Unexpected resident loop traffic or recording count");
    }
    Check(result.Get(), std::array{1025.f, 1026.f, 1027.f});
    Check(source.Get(), std::array{1.f, 2.f, 3.f});
    using Micros = std::chrono::duration<double, std::micro>;
    std::cout << "Resident Iterate " << Name(computer.Target().backend_)
              << " steps=1024 intermediate_bytes=0 gpu_submissions=" << submitted
              << " map_us=" << Micros(chainTime).count()
              << " iterate_us=" << Micros(loopTime).count() << '\n';

    /*
     * Check zero-step independence, strided views, non-linear updates,
     * the one-step shortcut and invalid counts before any dispatch.
     */
    const auto view   = source.Reshape({1, 3}).Flip(1);
    const auto zero   = computer.Iterate(view, 0, [&](auto v) {
        ++recordings;
        return v;
    });
    const auto once   = computer.Iterate(view, 1, next);
    const auto powers = computer.Iterate(view, 3, [](auto v) { return v * v; });
    if (recordings != 1 || !std::ranges::equal(view.Shape(), zero.Shape()) ||
        !std::ranges::equal(view.Shape(), powers.Shape())) {
        throw std::runtime_error("Incorrect iteration count or result shape");
    }
    Check(zero.Get(), std::array{3.f, 2.f, 1.f});
    computer.Write(zero, std::array{0.f, 0.f, 0.f});
    Check(once.Get(), std::array{4.f, 3.f, 2.f});
    Check(powers.Get(), std::array{6561.f, 256.f, 1.f});
    Check(source.Get(), std::array{1.f, 2.f, 3.f});
    Reject([&] { (void)computer.Iterate(source, -1, next); });
    Reject([&] { (void)computer.Iterate(source, 1LL << 32, next); });
    Reject([&] { (void)computer.Iterate(source, 3, {}); });
    if (!computer.Iterate(computer.Zeros(0), 3, next).Get().empty()) {
        throw std::runtime_error("Empty loop produced data");
    }
    const auto empty = computer.Map(computer.Zeros(0), [](auto v) { return v * v; });
    if (!empty.Get().empty()) {
        throw std::runtime_error("Empty Map produced data");
    }
    const auto moved = std::move(state);
    Reject([&] { (void)state.Get(); });
    Reject([&] { (void)computer.Map(state, [](auto v) { return v; }); });
    Check(moved.Get(), std::array{1025.f, 1026.f, 1027.f});
}

/**
 * @brief Verify host inputs create resident results and only an explicit read transfers data.
 * @param computer Device handling both uploads and all later consumers.
 * @throws std::runtime_error For implicit copies, unexpected log delivery or changed bits.
 */
void CheckResidentMap(const Computer& computer) {
    /*
     * The braced inputs expire at each statement. Reuse the first output
     * without a host copy, then request only the final three elements.
     */
    const auto before  = computer.ArrayTransfers();
    const auto squares = computer.Map({1, 2, 3}, [](auto x) { return x * x; });
    const auto shifted = computer.Map(squares, {2, 3, 4}, [](auto x, auto y) { return x + y; });
    const auto pending = computer.ArrayTransfers();
    if (pending.uploaded_bytes_ - before.uploaded_bytes_ != 6 * sizeof(float) ||
        pending.downloaded_bytes_ != before.downloaded_bytes_) {
        throw std::runtime_error("Inline Map inputs performed unexpected transfers");
    }
    Check(shifted.Get(), std::array{3.f, 7.f, 13.f});
    if (computer.ArrayTransfers().downloaded_bytes_ - before.downloaded_bytes_ !=
        3 * sizeof(float)) {
        throw std::runtime_error("Inline Map result read fetched more than the output");
    }

    /*
     * The host array can be overwritten or released as soon as Map returns.
     * Keep one result and discard another without retrieving either.
     */
    const auto start  = computer.ArrayTransfers();
    auto       result = [&] {
        std::array<float, 3> input{1, 2, 3};
        const auto [a, b] = computer.Map(input, [](auto v) { return std::array{v + 1.f, v * v}; });
        input.fill(5.f);
        const auto sum = computer.Map(std::span(input), a, [](auto v, auto w) { return v + w; });
        return computer.Map(
            sum, b, std::array{1.f, 2.f, 3.f}, [](auto x, auto y, auto z) { return x + y - z; });
    }();
    computer.Synchronize();
    const auto queued = computer.ArrayTransfers();
    if (queued.downloaded_bytes_ != start.downloaded_bytes_ ||
        queued.uploaded_bytes_ - start.uploaded_bytes_ != 36) {
        throw std::runtime_error("Mapping host inputs performed unexpected transfers");
    }

    /*
     * Diagnostic records must never cause a hidden download. Reject a
     * whole task graph before even its first non-printing operation runs.
     */
    const auto change = Kernel([] {
        const auto x = Buffer("x");
        x.Store(Tid(), x[Tid()] + 1.f);
    });
    const auto log    = Kernel([] { Print(Input("x")[Tid()]); });
    Reject([&] { computer.Run(TaskGraph{change, log}, result); });
    Reject([&] {
        (void)computer.Map(result, [](auto v) {
            Print(v);
            return v;
        });
    });
    if (computer.ArrayTransfers().submissions_ != queued.submissions_) {
        throw std::runtime_error("Rejected diagnostic submitted work");
    }
    Check(result.Get(), std::array{7.f, 10.f, 15.f});
    if (computer.ArrayTransfers().downloaded_bytes_ - start.downloaded_bytes_ != 12) {
        throw std::runtime_error("Explicit Map result read did not fetch exactly one array");
    }
}

/**
 * @brief Reject unsafe cross-lane fusion and verify a chain with reordered slots.
 * @param computer Selected device with resident storage.
 * @throws std::runtime_error For an invalid dispatch plan or wrong output.
 */
void CheckFusion(const Computer& computer) {
    /*
     * Producer and consumer use reversed slots. Preserve both user-visible
     * arrays and read the old value before a second store in the same lane.
     */
    const auto first  = Kernel([] {
        const auto a = Input("a");
        const auto b = Buffer("b");
        b.Store(Tid(), a[Tid()] * 2.f);
    });
    const auto second = Kernel([] {
        const auto b   = Input("b");
        const auto a   = Buffer("a");
        const auto old = a[Tid()];
        a.Store(Tid(), b[Tid()]);
        a.Store(Tid(), a[Tid()] - old + Param("delta"));
    });
    TaskGraph  graph{first, second};
    const auto a = computer.Upload({1, 2, 3}).Flip(0);
    const auto b = computer.Zeros(3);
    for (const auto count : {1u, 0u, 16u, 1u}) {
        graph.Repeat(count);
        if (graph.DispatchCount() != (count ? 1u : 0u)) {
            throw std::runtime_error("Expected a single per-lane dispatch");
        }
        computer.Run(graph, {a, b}, {1.f});
    }
    Check(a.Get(), std::array{21.f, 20.f, 19.f});
    Check(b.Get(), std::array{40.f, 38.f, 36.f});

    /*
     * A neighbor read after a write requires a real execution boundary.
     */
    const auto gather = Kernel([] {
        const auto b = Input("b");
        const auto a = Buffer("a");
        a.Store(Tid(), b[(Tid() + UInt(1)) % Count()]);
    });
    TaskGraph  separate{first, gather};
    separate.Repeat(2);
    if (separate.DispatchCount() != 4) {
        throw std::runtime_error("Cross-lane read incorrectly fused");
    }
    computer.Run(separate, {a, b});
    Check(a.Get(), std::array{76.f, 84.f, 80.f});
}

/**
 * @brief Compare a nonlinear recurrence with Warp, both in one launch and in two stages.
 * @param computer Target owning all buffers and submissions.
 * @throws std::runtime_error For changed words, a malformed fixture or intermediate transfers.
 */
void WarpIterate(const Computer& computer) {
    /*
     * Small changes in rounding can grow over hundreds of iterations.
     * Read the initial state and both Warp checkpoints as exact bit patterns.
     */
    constexpr std::size_t kCount = 4097;
    std::ifstream         reference("benchmark/parallix/device-iterate-reference.txt");
    std::vector<float>    words(3 * kCount);
    for (auto& value : words) {
        std::uint32_t raw = 0;
        if (!(reference >> std::hex >> raw)) {
            throw std::runtime_error("Truncated Warp loop reference");
        }
        value = std::bit_cast<float>(raw);
    }
    if (!(reference >> std::ws).eof()) {
        throw std::runtime_error("Trailing Warp loop data");
    }

    /*
     * Keep all outputs resident until both schedules have been queued.
     * No read of the first checkpoint may be needed to continue the loop.
     */
    const std::span<const float> expected(words);
    const auto                   input  = computer.Upload(expected.first(kCount));
    const auto                   update = [](auto v) { return (3.9375f * v) * (1.f - v); };
    const auto                   before = computer.ArrayTransfers();
    const auto                   full   = computer.Iterate(input, 257, update);
    const auto                   middle = computer.Iterate(input, 103, update);
    const auto                   split  = computer.Iterate(middle, 154, update);
    const auto                   after  = computer.ArrayTransfers();
    if (before.uploaded_bytes_ != after.uploaded_bytes_ ||
        before.downloaded_bytes_ != after.downloaded_bytes_ ||
        after.submissions_ - before.submissions_ != (before.submissions_ ? 3u : 0u)) {
        throw std::runtime_error("Split loop changed submission or transfer count");
    }
    /*
     * Split the recurrence into two separately compiled kernels with
     * reversed binding order. The intermediate array is still observable,
     * but its previous value is never needed by another lane.
     */
    const auto scale   = Kernel([] {
        const auto x = Input("x");
        Buffer("scaled").Store(Tid(), Param("factor") * x[Tid()]);
    });
    const auto advance = Kernel([] {
        const auto scaled = Input("scaled");
        const auto x      = Buffer("x");
        x.Store(Tid(), scaled[Tid()] * (1.f - x[Tid()]));
    });
    TaskGraph  graph{scale, advance};
    graph.Repeat(257);
    const auto state     = input.Clone();
    const auto temporary = computer.Zeros(kCount);
    const auto ready     = computer.ArrayTransfers();
    computer.Run(graph, {state, temporary}, {3.9375f});
    computer.Synchronize();
    const auto done = computer.ArrayTransfers();
    if (graph.DispatchCount() != 1 || ready.downloaded_bytes_ != before.downloaded_bytes_ ||
        done.downloaded_bytes_ != ready.downloaded_bytes_ ||
        done.uploaded_bytes_ != ready.uploaded_bytes_ ||
        done.submissions_ - ready.submissions_ != (ready.submissions_ ? 1u : 0u)) {
        throw std::runtime_error("Fused recurrence caused an extra launch or host transfer");
    }
    Check(state.Get(), expected.last(kCount));
    std::cout << "Resident Warp fusion " << Name(computer.Target().backend_)
              << " original=514 dispatches=" << graph.DispatchCount() << " words=" << kCount
              << " unequal=0 intermediate_bytes=0" << '\n';
    Check(split.Get(), expected.last(kCount));
    Check(full.Get(), expected.last(kCount));
    Check(middle.Get(), expected.subspan(kCount, kCount));
    std::cout << "Resident Warp loop " << Name(computer.Target().backend_)
              << " words=" << words.size() << " unequal=0 intermediate_bytes=0\n";
}

/**
 * @brief Compare shared strided sources and a strided destination with Warp CPU.
 * @param computer Selected execution context.
 * @throws std::runtime_error For incorrect values, transfers or physical writes.
 */
void WarpViews(const Computer& computer) {
    /*
     * The two read-only slices share one native binding. The destination
     * writes just 72 of the 1155 elements in a separate allocation.
     */
    std::vector<float> data(1155);
    for (int i = 0; i < 1155; ++i) {
        data[i] = static_cast<float>(i * 37 % 257 - 128) * 0.125f;
    }
    const auto parent  = computer.Upload(data).Reshape({3, 5, -1, 11});
    const auto backing = computer.Upload(std::vector<float>(1155, -7.f)).Reshape({3, 5, 7, 11});
    const auto start   = computer.ArrayTransfers();
    const auto select  = [](const DeviceArray& base, unsigned row, unsigned column) {
        return base.Slice(1, row, 2, 2)
            .Slice(2, 0, 4, 2)
            .Slice(3, column, 3, 3)
            .Transpose({2, 0, 3, 1});
    };
    const auto a   = select(parent, 1, 2);
    const auto b   = select(parent, 0, 1);
    const auto out = select(backing, 1, 2);
    if (a.Size() != 72 || a.IsContiguous() ||
        !std::ranges::equal(a.Shape(), std::array{4u, 3u, 3u, 2u}) ||
        !std::ranges::equal(a.Strides(), std::array{22, 385, 3, 154})) {
        throw std::runtime_error("Incorrect resident layout");
    }
    const auto combine = Kernel([] {
        const auto a      = Input("a");
        const auto b      = Input("b");
        const auto output = Buffer("output");
        const auto lane   = Tid();
        const auto offset = Tid(0) * UInt(1000) + Tid(1) * UInt(100) + Tid(2) * UInt(10) + Tid(3);
        output.Store(lane, a[lane] * 2.f - b[lane] + Float(offset));
    });
    computer.Run(combine, {a, b, out});
    const auto packed = a.Contiguous();
    const auto clone  = out.Clone();
    const auto mapped = computer.Map(a, b, [](auto left, auto right) {
        const auto offset = Tid(0) * UInt(1000) + Tid(1) * UInt(100) + Tid(2) * UInt(10) + Tid(3);
        return left * 2.f - right + Float(offset);
    });
    const auto end    = computer.ArrayTransfers();
    if (!packed.IsContiguous() || !std::ranges::equal(mapped.Shape(), a.Shape()) ||
        start.uploaded_bytes_ != end.uploaded_bytes_ ||
        start.downloaded_bytes_ != end.downloaded_bytes_) {
        throw std::runtime_error("Device view lost shape or requested a host copy");
    }

    /*
     * Reject missing, malformed and trailing words in the independently
     * generated reference before accepting any array comparison.
     */
    std::ifstream           reference("benchmark/parallix/device-view-reference.txt");
    std::array<float, 1371> words{};
    for (auto& value : words) {
        std::uint32_t raw = 0;
        if (!(reference >> std::hex >> raw)) {
            throw std::runtime_error("Truncated Warp device view reference");
        }
        value = std::bit_cast<float>(raw);
    }
    if (!(reference >> std::ws).eof()) {
        throw std::runtime_error("Unexpected trailing Warp device view data");
    }
    const std::span<const float> expected(words);
    Check(a.Get(), expected.first(72));
    if (computer.ArrayTransfers().downloaded_bytes_ !=
        start.downloaded_bytes_ + 72 * sizeof(float)) {
        throw std::runtime_error("A view downloaded the entire parent");
    }
    Check(packed.Get(), expected.first(72));
    Check(out.Get(), expected.subspan(72, 72));
    Check(clone.Get(), expected.subspan(72, 72));
    Check(mapped.Get(), expected.subspan(72, 72));
    Check(out.Transpose().Get(), expected.subspan(144, 72));
    Check(backing.Get(), expected.subspan(216));
    Check(parent.Get(), data);
    std::cout << "Resident Warp views " << Name(computer.Target().backend_)
              << " words=1371 unequal=0 slice_bytes=288" << '\n';
}

/**
 * @brief Exercise offset-only addressing, negative strides, alias checks and graph replay.
 * @param computer Context that owns all native allocations.
 * @throws std::runtime_error On incorrect storage, launch validation or view lifetime.
 */
void ViewCases(const Computer& computer) {
    /*
     * The same kernel alternates between a dense prefix and an offset
     * slice with identical strides. Cache hits must respect both layouts.
     */
    const auto add      = Kernel([] {
        const auto x = Buffer("x");
        x.Store(Tid(), x[Tid()] + 1.f);
    });
    const auto parent   = computer.Upload({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
    const auto offset   = parent.Slice(0, 3, 6).Reshape({2, -1});
    const auto dense    = offset.Contiguous();
    const auto snapshot = dense.Clone();
    computer.Run(add, parent.Slice(0, 0, 2));
    computer.Run(add, dense);
    computer.Run(add, parent.Slice(0, 0, 2));
    Check(parent.Get(), std::array{2.f, 3.f, 2.f, 4.f, 5.f, 6.f, 7.f, 8.f, 9.f, 9.f, 10.f, 11.f});
    Check(snapshot.Get(), std::array{3.f, 4.f, 5.f, 6.f, 7.f, 8.f});
    const auto reversed = parent.Reshape({3, 4}).Flip(1).Slice(1, 1, 2, 2).Flip(0);
    Check(reversed.Get(), std::array{10.f, 9.f, 7.f, 5.f, 2.f, 2.f});
    const auto old    = reversed.Contiguous();
    const auto before = computer.ArrayTransfers();
    computer.Write(reversed, std::array{21.f, 22.f, 23.f, 24.f, 25.f, 26.f});
    TaskGraph graph{add};
    graph.Repeat(2);
    computer.Run(graph, reversed);
    const auto after = computer.ArrayTransfers();
    if (after.downloaded_bytes_ != before.downloaded_bytes_ ||
        after.uploaded_bytes_ != before.uploaded_bytes_ + 6 * sizeof(float)) {
        throw std::runtime_error("A scatter copied the parent");
    }
    Check(
        parent.Get(),
        std::array{28.f, 3.f, 27.f, 4.f, 26.f, 6.f, 25.f, 8.f, 24.f, 9.f, 23.f, 11.f});
    Check(old.Get(), std::array{10.f, 9.f, 7.f, 5.f, 2.f, 2.f});

    /*
     * Read aliases may overlap but writes require distinct allocations.
     * The broadcast stride is zero, so it may only serve as a source.
     */
    const auto row = parent.Slice(0, 2, 3).Reshape({1, 3}).Broadcast(0, 2);
    Check(row.Get(), std::array{27.f, 4.f, 26.f, 27.f, 4.f, 26.f});
    const auto copy = Kernel([] {
        const auto in = Input("in");
        Buffer("out").Store(Tid(), in[Tid()]);
    });
    Reject([&] { computer.Run(add, row); });
    Reject([&] { computer.Write(row, std::array<float, 6>{}); });
    Reject([&] { computer.Run(copy, {offset, reversed}); });
    Reject([&] { computer.Run(TaskGraph{copy}, {offset, reversed}); });
    Reject([&] { (void)reversed.Reshape({6}); });
    Reject([&] { (void)parent.Reshape({-1, -1}); });
    Reject([&] { (void)parent.Reshape({0, -1}); });
    Reject([&] { (void)parent.Reshape({5, -1}); });
    Reject([&] { (void)parent.Reshape({1, 2, 2, 1, 3}); });
    Reject([&] { (void)parent.Slice(0, 2, 3, 0); });
    Reject([&] { (void)parent.Slice(0, 1, 2, UINT32_MAX); });
    Reject([&] { (void)offset.Transpose({1, 1}); });
    Reject([&] { (void)offset.Transpose({0}); });
    Reject([&] { (void)offset.Transpose(0, 2); });
    Reject([&] { (void)offset.Broadcast(0, 2); });

    /*
     * An empty slice must not be confused with its nonempty parent.
     * A result can outlive both the submitting computer and its base handle.
     */
    const auto empty = parent.Slice(0, 12, 0).Reshape({0, 4});
    computer.Run(add, empty);
    computer.Write(empty, {});
    if (!empty.Get().empty() || !empty.Transpose().Clone().Get().empty()) {
        throw std::runtime_error("Empty view changed its extent");
    }
    const auto orphan = [&] {
        const Computer local(computer.Target());
        return local.Upload({1, 2, 3, 4, 5, 6}).Reshape({2, 3}).Transpose().Flip(1);
    }();
    Check(orphan.Get(), std::array{4.f, 1.f, 5.f, 2.f, 6.f, 3.f});
}

/**
 * @brief Chain dependent launches and check all visible results and failure paths.
 * @param device Selected CPU or accelerator.
 * @throws std::runtime_error For wrong data, validation or execution failures.
 */
void Verify(const Device& device) {
    const Computer computer(device), copy(computer);
    const bool     gpu = device.backend_ == Backend::METAL || device.backend_ == Backend::VULKAN ||
                         device.backend_ == Backend::WEBGPU || device.backend_ == Backend::OPENCL ||
                         device.backend_ == Backend::CUDA || device.backend_ == Backend::HIP ||
                         device.backend_ == Backend::DIRECTX_12 ||
                         device.backend_ == Backend::LEVEL_ZERO;
    if (!computer.SupportsDeviceArrays()) {
        if (gpu || device.backend_ == Backend::CPU || device.backend_ == Backend::CPU_JIT ||
            device.backend_ == Backend::CPP_JIT_LLVM) {
            throw std::runtime_error("Missing resident support for an expected backend");
        }
        Reject([&] { (void)computer.Zeros(1); });
        std::cout << "Resident rejected " << Name(device.backend_) << '\n';
        return;
    }
    /*
     * Use a partial final group and change the parameter every submission.
     */
    constexpr unsigned kSize   = 4097;
    const auto         add     = Kernel([] {
        const auto x = Buffer("x");
        const auto i = Tid();
        x.Store(i, x[i] + Param("delta"));
    });
    const auto         advance = Kernel([] {
        const auto x = Input("x");
        const auto y = Buffer("y");
        const auto i = Tid();
        y.Store(i, y[i] + x[i]);
    });
    std::vector<float> input(kSize);
    for (unsigned i = 0; i < kSize; ++i) {
        input[i] = static_cast<float>(i);
    }
    const auto x = computer.Upload(input), y = computer.Zeros(kSize);
    const auto initial = computer.ArrayTransfers();
    input.assign(kSize, -99.f);
    for (unsigned i = 0; i < 128; ++i) {
        computer.Run(add, {x}, {i % 2 ? 2.f : 1.f});
        copy.Run(advance, {x, y});
    }
    /*
     * The first read fetches only y. Check storage survives a queue drain.
     */
    std::vector<float> expected(kSize);
    for (unsigned i = 0; i < kSize; ++i) {
        expected[i] = 128.f * i + 12352.f;
    }
    constexpr std::size_t kBytes = kSize * sizeof(float);
    const auto            queued = computer.ArrayTransfers();
    if (queued.uploaded_bytes_ != kBytes || queued.downloaded_bytes_ ||
        queued.submissions_ - initial.submissions_ != (gpu ? 256u : 0u) ||
        queued.device_bindings_ - initial.device_bindings_ != (gpu ? 384u : 0u)) {
        throw std::runtime_error("Unexpected array traffic during consecutive launches");
    }
    Check(computer.Read(y), expected);
    const auto fetched = copy.ArrayTransfers();
    if (fetched.downloaded_bytes_ != kBytes) {
        throw std::runtime_error("Read did not fetch exactly one array");
    }
    std::cout << "Resident traffic " << Name(device.backend_)
              << " upload=" << queued.uploaded_bytes_ << " before_read=" << queued.downloaded_bytes_
              << " after_read=" << fetched.downloaded_bytes_
              << " gpu_submissions=" << (queued.submissions_ - initial.submissions_)
              << " direct_bindings=" << (queued.device_bindings_ - initial.device_bindings_)
              << '\n';
    TaskGraph steps{add, advance};
    steps.Repeat(3);
    if (steps.DispatchCount() != 1) {
        throw std::runtime_error("Expected six dependent dispatches to fuse into one");
    }
    const std::array handles{x, y};
    copy.Run(steps, handles, std::array{1.f});
    computer.Synchronize();
    const auto drained = copy.ArrayTransfers();
    if (drained.downloaded_bytes_ != kBytes || drained.uploaded_bytes_ != kBytes ||
        drained.submissions_ - initial.submissions_ != (gpu ? 257u : 0u) ||
        drained.device_bindings_ - initial.device_bindings_ != (gpu ? 386u : 0u)) {
        throw std::runtime_error("Synchronization copied data or split a repeated graph");
    }
    for (unsigned i = 0; i < kSize; ++i) {
        expected[i] += 3.f * i + 582.f;
    }
    std::vector<float> snapshot(kSize);
    copy.Read(y, snapshot);
    Check(snapshot, expected);

    /*
     * Replacing data must order against outstanding writers. Keep a
     * separate CPU snapshot independent of future mutations.
     */
    computer.Run(add, {y}, {1.f});
    input[0] = -0.f;
    input[1] = std::bit_cast<float>(0x7fc12345u);
    computer.Write(y, input);
    Check(computer.Read(y), input);
    Check(snapshot, expected);
    const auto empty = computer.Zeros(0);
    computer.Run(add, {empty}, {1.f});
    if (empty.Size() || !computer.Read(empty).empty() || x.Size() != kSize) {
        throw std::runtime_error("Incorrect device array extent");
    }
    const Computer other(device);
    Reject([&] { (void)other.Read(x); });
    Reject([&] { (void)other.Iterate(x, 0, [](auto v) { return v; }); });
    Reject([&] { (void)other.Iterate(x, 2, [](auto v) { return v; }); });
    Reject([&] { (void)other.Map(x, [](auto v) { return v * v; }); });
    Reject([&] { other.Run(add, {x}, {1.f}); });
    Reject([&] { computer.Run(advance, {x, x}); });
    Reject([&] { computer.Run(advance, x); });
    Reject([&] { computer.Write(x, std::array{0.f}); });
    Reject([&] { computer.Read(x, std::span(input).first(1)); });
    const auto replaced = computer.ArrayTransfers();
    if (replaced.uploaded_bytes_ != 2 * kBytes || replaced.downloaded_bytes_ != 3 * kBytes) {
        throw std::runtime_error("Wrong transfer total after explicit replacement");
    }
    DenseChain(computer);
    MapChain(computer);
    CheckResidentMap(computer);
    CheckFusion(computer);
    WarpIterate(computer);
    WarpViews(computer);
    ViewCases(computer);

    /*
     * Packing a reversed subset must preserve NaN payloads and signed zeros.
     */
    const std::array special{1.f, -0.f, std::bit_cast<float>(0xffc12345u), 0.f, 2.f};
    const auto       subset = computer.Upload(special).Slice(0, 1, 3).Flip(0);
    Check(subset.Get(), std::array{special[3], special[2], special[1]});
    CheckComplexMap(computer, gpu);
    WarpTape(computer);
    TapeCases(computer);

    /*
     * A partial final group must start with exact positive zeros even
     * when the allocator reuses storage previously filled with data.
     */
    for (const auto size : {1u, 63u, 64u, 65u, 4097u}) {
        const auto cleared = computer.Zeros(size);
        Check(cleared.Get(), std::vector<float>(size));
    }
    std::cout << "Resident checks passed " << Name(device.backend_) << ' ' << device.index_
              << std::endl;
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Check every available general device.
 * @return Zero on success.
 */
int main() {
    try {
        for (const auto& device : XOS::Parallix::Devices()) {
            if (!XOS::Parallix::IsTensorBackend(device.backend_)) {
                XOS::Parallix::Verify(device);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
