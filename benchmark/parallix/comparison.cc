/**
 * @file comparison.cc
 * @brief Record deterministic device results for exact cross-platform checks.
 */

#include "comparison.h"

#include <parallix/core/nodes/warp.h>

#include <set>

#include <bit>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Parallix {

namespace {
/**
 * @brief Record the first CPU run and compare subsequent adapters in test order.
 */
struct Comparison {
    /**
     * @brief Ordered labels and CPU binary32 or unsigned words.
     */
    std::vector<std::pair<std::string, std::uint32_t>> reference_;

    /**
     * @brief Number of observations in the current adapter run.
     */
    std::size_t position_{};

    /**
     * @brief True only while recording the first CPU stream.
     */
    bool recording_{};

    /**
     * @brief Total mismatches across all tested adapters.
     */
    std::size_t differences_{};

    /**
     * @brief Producer group currently recording by-name operations.
     */
    std::string_view group_{};

    /**
     * @brief First observation owned by this group.
     */
    std::size_t start_{};

    /**
     * @brief Canonical registry names successfully expanded within this group.
     */
    std::set<std::string_view> calls_;
};

/**
 * @brief Share observations across the serial test driver, outside all timed regions.
 * @return State for this test thread.
 */
Comparison& CurrentComparison() {
    static thread_local Comparison comparison;
    return comparison;
}

/**
 * @brief Read the opt-in test flag once.
 * @return True for raw comparison runs.
 */
bool Enabled() {
    static const bool kEnabled = std::getenv("PARALLIX_BITS") != nullptr;
    return kEnabled;
}
}

namespace Exercised {

/**
 * @brief Close the previous group only after all of its numerical checks have completed.
 * @param name Next group, empty at the end of a device run.
 */
void Group(std::string_view name) {
    auto& current = CurrentComparison();
    if (Enabled() && !current.group_.empty()) {
        std::cout << "PARALLIX_PRODUCER," << current.group_ << ',' << current.start_ << ','
                  << current.position_ - current.start_;
        for (auto op : current.calls_) {
            std::cout << ',' << op;
        }
        std::cout << '\n';
    }
    current.group_ = name;
    current.start_ = current.position_;
    current.calls_.clear();
}

/**
 * @brief Track the successful named expansion inside its actual workload.
 * @param name Unqualified kernel operation name.
 * @param args Graph arguments.
 * @return The original result with no changes to the recorded graph.
 * @throws std::logic_error For a rejected expansion.
 */
Value Apply(std::string_view name, std::span<const Value> args) {
    const auto value   = Warp::Apply(name, args);
    auto&      current = CurrentComparison();
    if (Enabled() && !current.group_.empty()) {
        current.calls_.insert(Warp::Find(name)->name_);
    }
    return value;
}

/**
 * @brief Track a successful aggregate or side effect in its actual workload.
 * @param name Unqualified kernel operation name.
 * @param args Graph arguments.
 * @return Flat components, empty for a side effect.
 * @throws std::logic_error For a rejected expansion.
 */
std::vector<Value> ApplyComponents(std::string_view name, std::span<const Value> args) {
    auto  values  = Warp::ApplyComponents(name, args);
    auto& current = CurrentComparison();
    if (Enabled() && !current.group_.empty()) {
        current.calls_.insert(Warp::Find(name)->name_);
    }
    return values;
}

}  // namespace Exercised

/**
 * @brief Begin a deterministic bit stream for one device under test.
 * @param device Backend and adapter ordinal.
 * @throws std::logic_error If the first adapter is not CPU.
 */
void BeginComparison(const Device& device) {
    auto& current      = CurrentComparison();
    current.position_  = 0;
    current.recording_ = current.reference_.empty();
    if (current.recording_ && device.backend_ != Backend::CPU) {
        throw std::logic_error("Run CPU first for device comparison");
    }
    if (!Enabled()) {
        return;
    }
    std::cout << "PARALLIX_DEVICE," << Name(device.backend_) << ',' << device.index_ << '\n';
}

/**
 * @brief Preserve one deterministic word, including signs of zeros and NaN payloads.
 * @param label Operation or test group.
 * @param bits Raw result word.
 * @throws std::logic_error If observation order differs from the CPU.
 */
void ObserveWord(std::string_view label, std::uint32_t bits) {
    auto&      current = CurrentComparison();
    const auto index   = current.position_++;
    if (current.recording_) {
        current.reference_.emplace_back(label, bits);
    } else {
        const auto& [expectedLabel, expected] = current.reference_.at(index);
        if (expectedLabel != label) {
            throw std::logic_error("Unexpected observation order at " + std::to_string(index));
        }
        if (expected != bits && ++current.differences_ <= 12) {
            std::cerr << "Word " << index << ' ' << label << " CPU 0x" << std::hex << expected
                      << " device 0x" << bits << std::dec << '\n';
        }
    }

    if (Enabled()) {
        std::cout << "PARALLIX_WORD," << label << ',' << bits << '\n';
    }
}

/**
 * @brief Record a float before applying any numerical tolerance.
 * @param label Operation or test group.
 * @param value Unmodified device result.
 * @throws std::logic_error If observation order differs from the CPU.
 */
void Observe(std::string_view label, float value) {
    ObserveWord(label, std::bit_cast<std::uint32_t>(value));
}

/**
 * @brief Require a complete trace, even when every adapter omitted the same samples.
 * @throws std::runtime_error For a changed or incomplete observation count.
 */
void EndComparison() {
    Exercised::Group({});
    constexpr std::size_t kExpectedWords = kObservationCount;
    const auto&           current        = CurrentComparison();
    if (current.position_ != kExpectedWords || current.position_ != current.reference_.size()) {
        throw std::runtime_error(
            "Incomplete device comparison, got " + std::to_string(current.position_) +
            " words, expected " + std::to_string(kExpectedWords));
    }
}

/**
 * @brief Check all adapters after collecting complete diagnostics.
 * @return True when all observed results were bit-identical to the CPU.
 */
bool ComparisonsPassed() noexcept {
    return CurrentComparison().differences_ == 0;
}

}  // namespace XOS::Parallix
