/**
 * @file storage.cc
 * @brief Measure fresh token streams under standard and monotonic allocation.
 */

#include "../../components/tscc/compiler/lexical/lex-scanner.h"

#include "../../components/tscc/compiler/program/program.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>

namespace {
using namespace XOS::TSCC;

/**
 * @brief Record live upstream bytes for a single monotonic resource.
 */
class Counter final : public std::pmr::memory_resource {
public:

    /**
     * @brief Total bytes retained by the current pool.
     */
    size_t bytes_ = 0;

    /**
     * @brief Upstream allocations since construction.
     */
    size_t allocations_ = 0;

private:

    /**
     * @brief Count each upstream page before returning it.
     * @param bytes Requested size.
     * @param alignment Required alignment.
     * @return Storage owned by the calling resource.
     */
    void* do_allocate(size_t bytes, size_t alignment) override {
        ++allocations_;
        bytes_ += bytes;
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
    }

    /**
     * @brief Return one whole page to the upstream allocator.
     * @param pointer Previously allocated page.
     * @param bytes Page size.
     * @param alignment Original alignment.
     */
    void do_deallocate(void* pointer, size_t bytes, size_t alignment) override {
        bytes_ -= bytes;
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    /**
     * @brief Keep allocation accounting local to this instance.
     * @param other Candidate resource.
     * @return True only for the same instance.
     */
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }
};
}

/**
 * @brief Alternate allocator order and report median scanning time with live buffer bytes.
 * @return Zero after both implementations have completed.
 */
int main() {
    /*
     * A fixed mix of identifiers, punctuation and numbers makes growth reproducible.
     */
    std::string source;
    for (int i = 0; i < 10000; ++i) {
        source += "const value = x + 42;\n";
    }

    /*
     * Report the standard vector's live capacity and all pages retained by the arena.
     */
    std::vector<double> samples[2];
    size_t              retained[2]{};
    size_t              count = 0;
    for (int i = 0; i < 42; ++i) {
        const int                           mode = (i + i / 2) % 2;
        Counter                             counter;
        std::pmr::monotonic_buffer_resource pool(&counter);
        std::vector<Token>                  direct;
        std::pmr::vector<Token>             pooled(&pool);
        const auto                          start = std::chrono::steady_clock::now();
        if (mode) {
            Scan(source, pooled);
        } else {
            Scan(source, direct);
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        samples[mode].push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        retained[mode] = mode ? counter.bytes_ : direct.capacity() * sizeof(Token);
        count          = mode ? pooled.size() : direct.size();
    }
    for (int mode = 0; mode < 2; ++mode) {
        std::ranges::sort(samples[mode]);
        std::cout << (mode ? "monotonic" : "vector") << " tokens=" << count
                  << " retained=" << retained[mode]
                  << " median_ms=" << samples[mode][samples[mode].size() / 2] << '\n';
    }

    /*
     * Include scanning, parsing, position mapping and the unchanged-tree optimization path.
     * Upstream page counts exclude the separately reported standard token vector.
     */
    std::vector<double> times;
    size_t              pages = 0;
    size_t              bytes = 0;
    for (int trial = 0; trial < 11; ++trial) {
        Counter     counter;
        const auto  start = std::chrono::steady_clock::now();
        Program     program(counter);
        const auto& file    = program.Compile("batch.ts", source);
        const auto  elapsed = std::chrono::steady_clock::now() - start;
        if (!file.diagnostics_.empty() || file.original_ != file.optimized_) {
            return 1;
        }
        times.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        pages = counter.allocations_;
        bytes = counter.bytes_;
    }
    std::ranges::sort(times);
    std::cout << "frontend pages=" << pages << " pool_bytes=" << bytes
              << " median_ms=" << times[times.size() / 2] << '\n';
}
