/**
 * @file print-tape.cc
 * @brief Compare deferred resident print replay and weighted gradients with Warp CPU.
 */

#include <parallix/core/nodes/diagnostic.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/tape.h>

#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Record two uses of the same input on opposite sides of a product.
 * @param x First input scalar.
 * @return A quadratic expression with shared input edges.
 * @throws std::logic_error On invalid graph recording.
 */
Value First(Value x) {
    const auto enabled = (Tid() ^ UInt(1)) < UInt(1);
    If(enabled, [&] {
        Print("first");
        (void)Warp::ApplyComponents("print", std::array{x});
    });
    const auto y = x * x;
    If(enabled, [&] {
        Print(y);
        Print(Vector3{x, y, -x});
        Print(x < Constant(0));
        Print(UInt(12));
        Print(x);
    });
    /*
     * Compare three typed adjoints and a branch-local temporary with
     * no uses. Its lexical scope ends before recording the derivative.
     */
    const auto h = Float16(x);
    const auto b = BFloat16(x);
    const auto d = Float64(x);
    If(enabled, [&] {
        Print(h);
        Print(b);
        Print(d);
        Print(Float16(-x));
    });
    return x + y + Float(h) * 0.25f + Float(b) * 0.125f + Float(d) * 0.5f;
}

/**
 * @brief Exercise both a weighted root and a late print without later uses.
 * @param v Resident value from the first map.
 * @return Second quadratic expression.
 * @throws std::logic_error On invalid graph recording.
 */
Value Second(Value v) {
    const auto enabled = (Tid() ^ UInt(1)) < UInt(1);
    If(enabled, [&] {
        Print("second");
        Print(v);
    });
    const auto z = v * v - v;
    If(enabled, [&] {
        Print(z);
        Print(v);
    });
    return z;
}

/**
 * @brief Verify one forward pair, a single reverse batch and an independent replay.
 * @param computer Explicit target device.
 * @param seed Middle lane weight.
 * @param expected Raw input, both outputs and leaf gradient.
 * @param transcript Warp messages in forward, replay and adjoint order.
 * @throws std::runtime_error For a changed word, diagnostic byte or transfer count.
 */
void Check(
    const Computer&                      computer,
    int                                  seed,
    const std::array<std::uint32_t, 12>& expected,
    const std::string&                   transcript) {
    const auto x       = computer.Upload(std::array{1.f, -2.5f, 0.5f});
    const auto weights = computer.Upload(std::array{-0.5f, static_cast<float>(seed), 3.f});
    const auto before  = computer.ArrayTransfers();
    Tape       tape(computer);
    const auto p       = tape.Map(x, First);
    const auto out     = tape.Map(p, Second);
    const auto dx      = tape.Gradient(out, x, weights);
    const auto pending = computer.ArrayTransfers();
    if (pending.downloaded_bytes_ != before.downloaded_bytes_ ||
        pending.uploaded_bytes_ != before.uploaded_bytes_) {
        throw std::runtime_error("Print captured a hidden transfer");
    }

    /*
     * Only an explicit request may synchronize and read diagnostic storage.
     * Host executors write their own word vectors and never copy an array.
     * Only one lane can reserve 24 words in First and seven in Second.
     * Replay and adjoints each repeat those sizes, with one two-word
     * header per submission across two forward and one reverse batch.
     */
    constexpr auto kLogBytes = (3 * (24 + 7) + 3 * 2) * sizeof(std::uint32_t);
    const auto     text      = tape.GetLog();
    const auto     read      = computer.ArrayTransfers();
    const auto     gpu       = read.submissions_ != before.submissions_;
    if (text != transcript || !tape.GetLog().empty() ||
        read.downloaded_bytes_ - before.downloaded_bytes_ != (gpu ? kLogBytes : 0) ||
        computer.ArrayTransfers().downloaded_bytes_ != read.downloaded_bytes_) {
        std::cerr << "Actual output\n" << text << "Warp output\n" << transcript;
        throw std::runtime_error("Print mismatch in deferred transcript or read count");
    }

    /*
     * Compare physical encodings, including any signed zeros. Replaying
     * without recording more forward launches must append only the suffix.
     */
    std::array<std::uint32_t, 12> actual{};
    std::size_t                   index = 0;
    for (const auto& array : std::array{x, p, out, dx}) {
        for (auto value : array.Get()) {
            actual[index++] = std::bit_cast<std::uint32_t>(value);
        }
    }
    const auto replay = tape.Gradient(out, x, weights);
    const auto suffix = transcript.find("second\n", transcript.find("second\n") + 1);
    if (actual != expected || tape.GetLog() != transcript.substr(suffix) ||
        replay.Get() != dx.Get()) {
        throw std::runtime_error("Print mismatch in map values, gradients or replay");
    }
    const auto& dev = computer.Target();
    std::cout << "PARALLIX_PRINT," << Name(dev.backend_) << ',' << dev.index_ << ',' << seed;
    for (auto word : actual) {
        std::cout << ',' << word;
    }
    std::cout << ',' << text.size();
    for (unsigned char byte : text) {
        std::cout << ',' << static_cast<unsigned>(byte);
    }
    std::cout << std::endl;
}

/**
 * @brief Check that failed recordings cannot leak output or suppress a later log.
 * @param computer Explicit target device.
 * @throws std::runtime_error For hidden execution, missed rejection or stale records.
 */
void Contracts(const Computer& computer) {
    Tape       tape(computer, std::array{1.f});
    const auto reject = [&](const auto& expression) {
        try {
            tape.Map(expression);
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Tape accepted an unsupported side effect");
    };
    reject([](Value x) {
        Print(x);
        Buffer("external").Store(Tid(), x);
        return x;
    });
    reject([](Value x) {
        Printf("%g", {x});
        return x;
    });
    reject([](Value x) {
        ForEach([&](Value i) { Print(i); });
        return x;
    });
    if (!tape.GetLog().empty()) {
        throw std::runtime_error("Rejected tape retained diagnostics");
    }
    tape.Map([](Value x) {
        Print(x);
        return x;
    });
    if (tape.GetLog() != "1\n" || tape.Backward() != std::vector{1.f} ||
        tape.GetLog() != "1\nadj: 1\n") {
        throw std::runtime_error("Incorrect identity adjoint");
    }
    /*
     * Two words per lane exceed the 16,382 available payload words by
     * exactly two. Overflow must surface at GetLog, leaving arrays usable.
     */
    Tape       full(computer, computer.Zeros(8192));
    const auto before = computer.ArrayTransfers();
    full.Map([](Value x) {
        Print(x);
        return x + 1.f;
    });
    if (computer.ArrayTransfers().downloaded_bytes_ != before.downloaded_bytes_) {
        throw std::runtime_error("Overflow caused an implicit transfer");
    }
    bool rejected = false;
    try {
        (void)full.GetLog();
    } catch (const std::overflow_error&) {
        rejected = true;
    }
    if (!rejected || !full.GetLog().empty() ||
        full.Output().Get() != std::vector<float>(8192, 1.f)) {
        throw std::runtime_error("Invalid overflow handling");
    }
    full.Map([](Value x) {
        If(Tid() < UInt(1), [&] { Print(x); });
        return x;
    });
    if (full.GetLog() != "1\n") {
        throw std::runtime_error("Overflow poisoned later output");
    }
    /*
     * Check an empty guard, inclusive bounds and a non-injective
     * predicate that must retain the full-domain allocation.
     */
    Tape       guarded(computer, computer.Zeros(4097));
    const auto start = computer.ArrayTransfers();
    guarded.Map([](Value x) {
        If(Tid() < UInt(0), [&] { Print(x); });
        return x;
    });
    guarded.Map([](Value x) {
        If(Tid() <= UInt(2), [&] { Print(x); });
        return x;
    });
    guarded.Map([](Value x) {
        If((Tid() % UInt(1024)) < UInt(1), [&] { Print(x); });
        return x;
    });
    const auto pending = computer.ArrayTransfers();
    const auto log     = guarded.GetLog();
    const auto fetched = computer.ArrayTransfers().downloaded_bytes_ - start.downloaded_bytes_;
    const bool native  = pending.submissions_ != start.submissions_;
    if (log != "0\n0\n0\n0\n0\n0\n0\n0\n" || pending.downloaded_bytes_ != start.downloaded_bytes_ ||
        fetched != (native ? (2 + 8 + 8196) * sizeof(std::uint32_t) : 0)) {
        throw std::runtime_error("Invalid tape print lane bound");
    }

    Tape empty(computer, computer.Zeros(0));
    empty.Map(First);
    if (empty.BackwardDevice().Size() || !empty.GetLog().empty()) {
        throw std::runtime_error("Empty tape emitted messages");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Compare every seed in program-major order on the selected devices.
 * @param argc Argument count.
 * @param argv Optional cpu or all mode and Warp transcript path.
 * @return Zero for successful checks, one on failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional fixture");
        }
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        for (const auto& computer : computers) {
            Contracts(computer);
        }
        std::ifstream input(argc == 3 ? argv[2] : "benchmark/parallix/print-reference.txt");
        for (int seed : {2, -3, 0}) {
            int                           recorded = 0;
            std::array<std::uint32_t, 12> words{};
            input >> recorded;
            for (auto& word : words) {
                input >> word;
            }
            unsigned size = 0;
            if (!(input >> size) || seed != recorded || !size || size > 65536) {
                throw std::runtime_error("Invalid print reference");
            }
            std::string text(size, '\0');
            for (auto& character : text) {
                unsigned byte = 0;
                if (!(input >> byte) || byte > 255) {
                    throw std::runtime_error("Invalid print byte");
                }
                character = static_cast<char>(byte);
            }
            for (const auto& computer : computers) {
                Check(computer, seed, words, text);
            }
        }
        if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("Trailing print fixture");
        }
        std::cout << "Print checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
