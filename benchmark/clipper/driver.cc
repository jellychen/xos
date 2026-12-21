/**
 * @file driver.cc
 * @brief Runs the same input stream in two isolated processes for exact comparison.
 */

#ifdef CLIPPER_REFERENCE
#include <clipper2/clipper.h>
#else
#include "components/clipper/clipper.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace {

#ifdef CLIPPER_REFERENCE
using namespace Clipper2Lib;
#else
using namespace XOS::Clipper;
#endif

/**
 * @brief Reads packed contours into their final positions.
 * @return Owned test geometry.
 */
Paths64 Read() {
    /*
     * Each array starts with its length, including empty inputs and empty contours.
     */
    std::size_t count = 0;
    std::cin >> count;
    Paths64 paths(count);
    for (auto& path : paths) {
        std::cin >> count;
        path.reserve(count);
        while (count--) {
            /*
             * The identical coordinate stream feeds both implementations.
             */
            std::int64_t x, y;
            std::cin >> x >> y;
            path.emplace_back(x, y);
        }
    }
    return paths;
}

/**
 * @brief Serializes a solution without modifying ring seams or winding.
 * @param paths Borrowed test results.
 */
void Write(const Paths64& paths) {
    std::cout << paths.size();
    for (const auto& path : paths) {
        std::cout << ' ' << path.size();
        for (auto p : path) {
#ifdef CLIPPER_REFERENCE
            std::cout << ' ' << p.x << ' ' << p.y;
#else
            std::cout << ' ' << p.x_ << ' ' << p.y_;
#endif
        }
    }
    std::cout << ' ';
}

/**
 * @brief Executes one query against the selected implementation.
 * @param op Operation code shared with the Python fixture generator.
 * @param rule Winding rule or corner choice.
 * @param delta Signed displacement.
 * @param end Closure code or optional triangulation refinement flag.
 * @param a Polygon subjects.
 * @param b Mask polygons.
 * @param lines Open subjects.
 * @return Closed and open solutions in native order.
 * @throws std::exception If either engine rejects the operation.
 */
[[nodiscard]] std::pair<Paths64, Paths64> Run(
    int            op,
    int            rule,
    double         delta,
    int            end,
    const Paths64& a,
    const Paths64& b,
    const Paths64& lines) {
    /*
     * Window, sweep and triangulation fixtures use the same unmodified output protocol.
     */
    if (op == 5 || op == 6) {
        const auto window = GetBounds(b.front());
        if (op == 5) {
            return {RectClip(window, a), Paths64{}};
        }
        return {Paths64{}, RectClipLines(window, lines)};
    }
    if (op == 7 || op == 8) {
        return {
            op == 7 ? MinkowskiSum(a.front(), b.front(), end != 0)
                    : MinkowskiDiff(a.front(), b.front(), end != 0),
            Paths64{}};
    }
    if (op == 9) {
#ifdef CLIPPER_REFERENCE
        /*
         * Treat a rejected constraint as a failed query even when the output is empty.
         */
        Paths64 faces;
        if (Triangulate(a, faces, end != 0) != TriangulateResult::success) {
            throw std::runtime_error("Reference triangulation failed");
        }
        return {std::move(faces), Paths64{}};
#else
        return {Triangulate(a, end != 0), Paths64{}};
#endif
    }

    /*
     * The rule field carries either winding or join policy, depending on the operation.
     */
    const auto fill = static_cast<FillRule>(rule);
    const auto join = static_cast<JoinType>(rule);
    const auto cap  = static_cast<EndType>(end);
#ifdef CLIPPER_REFERENCE
    if (op == 4) {
        return {InflatePaths(a, delta, join, cap), Paths64{}};
    }

    /*
     * The reference operation enumeration reserves its first value.
     */
    const auto operation = static_cast<ClipType>(op + 1);
    if (lines.empty()) {
        return {BooleanOp(operation, fill, a, b), Paths64{}};
    }

    /*
     * Open and closed results must be kept in separate channels.
     */
    Clipper64 solver;
    solver.AddSubject(a);
    solver.AddClip(b);
    solver.AddOpenSubject(lines);

    /*
     * The first result contains the closed contours.
     */
    std::pair<Paths64, Paths64> result;
    if (!solver.Execute(operation, fill, result.first, result.second)) {
        throw std::runtime_error("Reference operation failed");
    }
    return result;
#else
    if (op == 4) {
        return {Offset(a, delta, {.join_ = join, .end_ = cap}), Paths64{}};
    }

    /*
     * Transfer both channels without copying vertex storage.
     */
    auto result = Clip(static_cast<ClipType>(op), a, b, lines, {.fill_ = fill});
    return {std::move(result.closed_), std::move(result.open_)};
#endif
}

/**
 * @brief Writes one native integer to the private benchmark stream.
 * @param value Number of paths, vertices or elapsed nanoseconds.
 */
void WriteNumber(std::int64_t value) {
    std::cout.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

/**
 * @brief Reads a native integer and rejects incomplete fixtures.
 * @return Signed value from the benchmark generator.
 * @throws std::runtime_error For a truncated stream.
 */
[[nodiscard]] std::int64_t ReadNumber() {
    std::int64_t value = 0;
    if (!std::cin.read(reinterpret_cast<char*>(&value), sizeof(value))) {
        throw std::runtime_error("Missing integer in large fixture");
    }
    return value;
}

/**
 * @brief Loads an array of XY contours directly into the input buffers.
 * @return Owning path collection.
 * @throws std::runtime_error For malformed or truncated geometry.
 */
[[nodiscard]] Paths64 ReadBlock() {
    /*
     * Both executables use exactly two consecutive native signed integers per point.
     */
#ifndef XOS_CLIPPER_Z
    static_assert(std::is_trivially_copyable_v<Point64> && sizeof(Point64) == 16);
#endif
    const auto count = ReadNumber();
    if (count < 0 || count > 1000000) {
        throw std::runtime_error("Invalid path count");
    }
    Paths64 paths(count);
    for (auto& path : paths) {
        const auto size = ReadNumber();
        if (size < 0 || size > 10000000) {
            throw std::runtime_error("Invalid vertex count");
        }
        path.resize(size);
#ifdef XOS_CLIPPER_Z
        /*
         * Tags are outside the XY benchmark protocol and retain the default value.
         */
        for (auto& point : path) {
            point.x_ = ReadNumber();
            point.y_ = ReadNumber();
        }
#else
        if (!std::cin.read(reinterpret_cast<char*>(path.data()), size * sizeof(Point64))) {
            throw std::runtime_error("Incomplete coordinate data");
        }
#endif
    }
    return paths;
}

/**
 * @brief Writes every vertex in native order, without a digest or ring normalization.
 * @param paths Result channel to serialize.
 */
void WriteBlock(const Paths64& paths) {
    WriteNumber(paths.size());
    for (const auto& path : paths) {
        WriteNumber(path.size());
#ifdef XOS_CLIPPER_Z
        for (const auto& point : path) {
            WriteNumber(point.x_);
            WriteNumber(point.y_);
        }
#else
        std::cout.write(reinterpret_cast<const char*>(path.data()), path.size() * sizeof(Point64));
#endif
    }
}

/**
 * @brief Benchmarks large inputs with one load shared by the selected operations.
 * @return Zero when all results are repeatable.
 * @throws std::exception For invalid input, operation failure or nonrepeatable geometry.
 */
int RunLarge() {
    /*
     * Operation bits select the four Boolean operations and the offset. Open
     * subjects use the same points for line clipping and the subsequent stroke.
     */
    const auto mask = ReadNumber(), fill = ReadNumber(), join = ReadNumber(), delta = ReadNumber(),
               end = ReadNumber(), rounds = ReadNumber();
    if (mask < 1 || mask > 31 || fill < 0 || fill > 3 || join < 0 || join > 3 || end < 0 ||
        end > 4 || rounds < 1 || rounds > 99) {
        throw std::runtime_error("Invalid operation settings");
    }
    const auto    a = ReadBlock(), b = ReadBlock(), lines = ReadBlock();
    const Paths64 empty;
    for (int op = 0; op < 5; ++op) {
        if (!(mask & (1 << op))) {
            continue;
        }

        /*
         * Measure only the call returning owned geometry. Read, compare, destroy
         * and serialize outside the interval, symmetrically for both implementations.
         */
        std::pair<Paths64, Paths64> first;
        WriteNumber(op);
        for (int pass = 0; pass < rounds; ++pass) {
            const auto start = std::chrono::steady_clock::now();
            auto       answer =
                Run(op,
                    op == 4 ? join : fill,
                    delta,
                    end,
                    op == 4 && end ? lines : a,
                    op == 4 ? empty : b,
                    op == 4 ? empty : lines);
            const auto stop = std::chrono::steady_clock::now();
            WriteNumber(std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count());
            if (!pass) {
                first = std::move(answer);
            } else if (answer != first) {
                throw std::runtime_error("Different output within one trial");
            }
        }
        WriteBlock(first.first);
        WriteBlock(first.second);
        std::cout.flush();
        if (!std::cout) {
            throw std::runtime_error("Failed to write large result");
        }
    }
    return 0;
}

}

/**
 * @brief Processes cases until EOF and reports median timings for repeated calls.
 * @param argc Argument count including the executable name.
 * @param argv Optional large fixture mode.
 * @return Zero on a complete stream, nonzero for malformed cases.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (argc == 2 && std::string_view(argv[1]) == "--large") {
        try {
            return RunLarge();
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }

    /*
     * A zero repetition count requests correctness checks only.
     */
    int    op, rule, end, count;
    double delta;
    while (std::cin >> op >> rule >> delta >> end >> count) {
        /*
         * Read the subjects, masks and open lines outside the timed section.
         */
        const auto a = Read(), b = Read(), lines = Read();
        if (!std::cin) {
            return 1;
        }
        try {
            /*
             * Keep the initial result for serialization and collect seven elapsed times.
             */
            const auto            output = Run(op, rule, delta, end, a, b, lines);
            std::array<double, 7> samples{};
            if (count > 0) {
                /*
                 * Include result allocation and destruction but exclude parsing and serialization.
                 */
                std::size_t total = 0;
                for (auto& sample : samples) {
                    /*
                     * Time the entire operation, including allocation and destruction of its
                     * result.
                     */
                    const auto start = std::chrono::steady_clock::now();
                    for (int i = 0; i < count; ++i) {
                        /*
                         * Consume both channels to prevent elimination of unused work.
                         */
                        const auto paths = Run(op, rule, delta, end, a, b, lines);
                        total += paths.first.size() + paths.second.size();
                    }
                    sample = std::chrono::duration<double, std::nano>(
                                 std::chrono::steady_clock::now() - start)
                                 .count() /
                             count;
                }
                if (total !=
                    (output.first.size() + output.second.size()) * count * samples.size()) {
                    throw std::runtime_error("Inconsistent result");
                }
                /*
                 * Recheck every coordinate after the timed loop. A stale arena link
                 * can change a seam without affecting the number of contours.
                 */
                if (Run(op, rule, delta, end, a, b, lines) != output) {
                    throw std::runtime_error("Geometry changed after repeated calls");
                }
                std::ranges::sort(samples);
            }
            std::cout << samples[3] << ' ';
            Write(output.first);
            Write(output.second);
            std::cout << '\n';
        } catch (const std::exception& error) {
            std::cout << "error " << error.what() << '\n';
        }
    }
}
