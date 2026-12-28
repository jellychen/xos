/**
 * @file diagnostic-output.cc
 * @brief Collect kernel messages after a synchronous batch completes.
 */

#include "diagnostic-output.h"

#include "diagnostic-log.h"
#include "storage.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace XOS::Parallix::Detail {

namespace {

/**
 * @brief Render a validated, bounded, single-argument conversion.
 * @param field Literal conversion and width checked during recording.
 * @param words At least one complete scalar, with low word first.
 * @return Formatted bytes, including any requested padding.
 * @throws std::runtime_error For invalid or unexpectedly large conversions.
 */
std::string Render(const DiagnosticField& field, std::span<const std::uint32_t> words) {
    const auto& format = field.format_;
    const auto  word   = words.front();
    if (format == "bool") {
        return word ? "True" : "False";
    }
    std::array<char, 512> buffer{};
    const auto            write = [&](auto value) {
        return std::snprintf(buffer.data(), buffer.size(), format.c_str(), value);
    };
    int count = 0;
    switch (format.back()) {
    case 'd':
    case 'i':
    case 'c': count = write(static_cast<int>(std::bit_cast<std::int32_t>(word))); break;
    case 'o':
    case 'u':
    case 'x':
    case 'X': count = write(static_cast<unsigned>(word)); break;
    default:
        /*
         * Preserve the full scalar precision across the device log. Only
         * shaped component displays request a narrowing in the graph.
         */
        if (field.wide_) {
            const auto bits = (static_cast<std::uint64_t>(words[1]) << 32) | word;
            count           = write(std::bit_cast<double>(bits));
        } else {
            count = write(static_cast<double>(std::bit_cast<float>(word)));
        }
        break;
    }
    if (count < 0 || static_cast<std::size_t>(count) >= buffer.size()) {
        throw std::runtime_error("Diagnostic conversion exceeded its bound");
    }
    return {buffer.data(), static_cast<std::size_t>(count)};
}

/**
 * @brief Decode a completed device log in reservation order.
 * @param sites Checked message formats keyed by device identifier.
 * @param words Header and contiguous records copied back from the device.
 * @return Complete transcript, including all line terminators.
 * @throws std::runtime_error For overflow, missing records or invalid format data.
 */
std::string Decode(
    const std::unordered_map<std::uint32_t, const Diagnostic*>& sites,
    std::span<const std::uint32_t>                              words) {
    if (words[1] || words[0] > words.size() - 2) {
        throw std::overflow_error("Parallix diagnostic log exceeded 64 KiB");
    }

    /*
     * Deliver only complete logs. No device-provided byte is ever used
     * as a format string. Each record begins with a known site ID.
     */
    std::string text;
    auto        remaining = words.subspan(2, words[0]);
    while (!remaining.empty()) {
        const auto found = sites.find(remaining.front());
        if (found == sites.end() || remaining.size() <= found->second->words_) {
            throw std::runtime_error("Invalid device diagnostic record");
        }
        const auto& site = *found->second;
        text += site.text_.front();
        auto payload = remaining.subspan(1, site.words_);
        for (std::size_t i = 0; i < site.fields_.size(); ++i) {
            const auto& field = site.fields_[i];
            text += Render(field, payload);
            text += site.text_[i + 1];
            payload = payload.subspan(field.wide_ ? 2 : 1);
        }
        remaining = remaining.subspan(1 + site.words_);
    }
    return text;
}

}  // namespace

/**
 * @brief Read only the requested diagnostic allocation and decode its reserved messages.
 * @param log One completed or pending tape batch.
 * @return Complete text in device reservation order.
 * @throws std::runtime_error For failed transfer, invalid records or overflow.
 */
std::string ReadLog(const DiagnosticLog& log) {
    std::unordered_map<std::uint32_t, const Diagnostic*> sites;
    for (const auto& site : log.sites_) {
        sites.emplace(site.id_, &site);
    }
    if (!log.device_) {
        return Decode(sites, log.words_);
    }
    /*
     * Copy raw storage without any floating conversion. Diagnostic IDs,
     * integer payloads and NaN encodings must retain their exact bits.
     */
    const auto                 raw = log.device_->Get();
    std::vector<std::uint32_t> words(raw.size());
    std::memcpy(words.data(), raw.data(), raw.size() * sizeof(float));
    return Decode(sites, words);
}

/**
 * @brief Validate a backend argument list with any internal log slot removed.
 * @param kernel Frozen program.
 * @param dispatch Physical device arguments.
 * @throws std::invalid_argument For missing storage or inconsistent bindings.
 */
void ValidateInvocation(const Kernel& kernel, const Dispatch& dispatch) {
    if (kernel.Diagnostics().empty()) {
        Validate(kernel, dispatch);
        return;
    }
    if (dispatch.atomics_.size() != kernel.AtomicSlots() ||
        dispatch.atomics_.back().size() != kDiagnosticWords) {
        throw std::invalid_argument("Missing diagnostic log");
    }
    auto exposed     = dispatch;
    exposed.atomics_ = dispatch.atomics_.first(kernel.Atomics().size());
    Validate(kernel, exposed);
}

/**
 * @brief Wrap one device executor with synchronous diagnostic delivery.
 * @param execute Actual device submission callback.
 * @return A callback that keeps all records on device until the batch finishes.
 */
Submit WithDiagnostics(Submit execute) {
    return [submit = std::move(execute)](std::span<const Invocation> batch, std::uint32_t repeats) {
        if (std::ranges::none_of(
                batch, [](const auto& step) { return !step.kernel_.Diagnostics().empty(); })) {
            submit(batch, repeats);
            return;
        }

        /*
         * Deferred tape output is the only resident diagnostic path. All
         * stages share one reservation counter, including across kernels.
         * Native plans bind the GPU allocation directly. CPU executors
         * instead receive a typed span in the usual hidden atomic slot.
         */
        auto* log = batch.front().log_;
        if (log &&
            std::ranges::any_of(batch, [log](const auto& step) { return step.log_ != log; })) {
            throw std::invalid_argument("Mixed diagnostic destinations");
        }
        if (log && log->memory_) {
            submit(batch, repeats);
            return;
        }

        /*
         * Host logging needs a synchronous download even if all the data
         * buffers are native. Reject it before submitting any resident step.
         */
        for (const auto& step : batch) {
            if (!log && std::ranges::any_of(step.dispatch_.views_, [](const auto& view) {
                    return Storage::Memory(view) != nullptr;
                })) {
                throw std::invalid_argument(
                    "Resident kernels cannot download diagnostic logs. Use a host dispatch.");
            }
        }

        /*
         * Replays share a single counter and storage allocation. Each
         * decorated dispatch retains its caller-owned ranges unchanged.
         */
        std::vector<std::uint32_t>                         immediate(log ? 0 : kDiagnosticWords);
        auto&                                              words = log ? log->words_ : immediate;
        std::vector<std::vector<std::span<std::uint32_t>>> slots(batch.size());
        std::vector<Dispatch>                              arguments;
        std::vector<Invocation>                            launches;
        arguments.reserve(batch.size());
        launches.reserve(batch.size());
        for (std::size_t i = 0; i < batch.size(); ++i) {
            const auto& step     = batch[i];
            auto&       dispatch = arguments.emplace_back(step.dispatch_);
            if (!step.kernel_.Diagnostics().empty()) {
                if (dispatch.atomics_.size() != step.kernel_.Atomics().size()) {
                    throw std::invalid_argument("Unexpected diagnostic kernel binding count");
                }
                slots[i].assign(dispatch.atomics_.begin(), dispatch.atomics_.end());
                slots[i].emplace_back(words);
                dispatch.atomics_ = slots[i];
            }
            launches.push_back(
                {step.kernel_, dispatch, step.scratch_, step.discard_, nullptr, step.scene_});
        }
        submit(launches, repeats);
        if (!log) {
            std::unordered_map<std::uint32_t, const Diagnostic*> sites;
            for (const auto& launch : batch) {
                for (const auto& site : launch.kernel_.Diagnostics()) {
                    sites.emplace(site.id_, &site);
                }
            }
            std::cout << Decode(sites, words) << std::flush;
        }
    };
}

}  // namespace XOS::Parallix::Detail
