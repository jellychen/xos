/**
 * @file service.cc
 * @brief Read service configuration from the immutable control prefix.
 */

#include "service.h"

#include "control.h"
#include "platform/region.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <string_view>

namespace XOS::Sme {
#if defined(XOS_SME_POSIX) || defined(XOS_SME_WINDOWS)
namespace {

/**
 * @brief Decode only canonical service leaves in the requested domain.
 * @param leaf Directory entry, excluding its parent.
 * @param prefix Decimal domain and separator.
 * @param service Receives a decoded name and pattern on success.
 * @return False for unrelated files, malformed names or individual lease files.
 * @throws std::bad_alloc When decoding the logical name.
 */
bool Decode(std::string_view leaf, std::string_view prefix, Service& service) {
    if (!leaf.starts_with(prefix) || !leaf.ends_with(".sme")) {
        return false;
    }
    leaf.remove_prefix(prefix.size());
    if (leaf.size() < 8 || leaf.size() > 198 || leaf.size() % 2 || leaf[1] != '-' ||
        leaf[0] < '0' || leaf[0] > '3') {
        return false;
    }
    service.pattern_ = static_cast<Pattern>(leaf[0] - '0');
    leaf.remove_prefix(2);
    leaf.remove_suffix(4);

    /*
     * Two lowercase hexadecimal digits encode each original service byte.
     */
    constexpr std::string_view kHex = "0123456789abcdef";
    for (std::size_t i = 0; i < leaf.size(); i += 2) {
        const auto high = kHex.find(leaf[i]);
        const auto low  = kHex.find(leaf[i + 1]);
        if (high == kHex.npos || low == kHex.npos) {
            return false;
        }
        service.name_ += static_cast<char>((high << 4) | low);
    }
    return true;
}

/**
 * @brief Observe a live lease while the region's administrative lock excludes registration.
 * @param region Locked control mapping.
 * @param service Decoded identity and destination options.
 * @return True for a compatible layout with at least one active participant.
 * @throws std::bad_alloc If metadata storage cannot be allocated.
 */
bool Inspect(const Detail::Region& region, Service& service) {
    auto& header = *static_cast<Detail::Control*>(region.Data());
    if (std::atomic_ref(header.magic_).load(std::memory_order_acquire) != Detail::kMagic ||
        header.pattern_ != service.pattern_ ||
        header.capacity_ > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        return false;
    }

    /*
     * Admission owns the bitmap. Message traffic never modifies this metadata,
     * so discovery requires neither the data guard nor mapping the payload.
     */
    for (std::uint32_t i = 0; i < kMaxPorts; ++i) {
        if (!(header.active_ & (1u << i)) || !region.IsAlive(i)) {
            continue;
        }
        auto& options          = service.options_;
        options.mode_          = OpenMode::OPEN;
        options.capacity_      = static_cast<std::size_t>(header.capacity_);
        options.slots_         = header.slots_;
        options.depth_         = header.depth_;
        options.history_       = header.history_;
        options.max_ports_     = header.max_ports_;
        options.overflow_      = header.overflow_;
        options.schema_        = header.schema_;
        const auto* attributes = header.attributes_;
        options.attributes_.assign(
            attributes, std::find(attributes, attributes + sizeof(header.attributes_), char{}));
        return true;
    }
    return false;
}

}  // namespace
#endif

/**
 * @brief Inspect live services in one domain without reserving any ports or payload slots.
 * @param domain Logical service namespace.
 * @param directory Optional application directory.
 * @return Snapshot sorted by identity or a native failure.
 * @throws std::bad_alloc If path or snapshot storage cannot be allocated.
 */
Result<std::vector<Service>> Discover(std::uint32_t domain, const std::string& directory) {
#if defined(XOS_SME_POSIX) || defined(XOS_SME_WINDOWS)
    auto root = Detail::Region::Directory(directory);
    if (!root) {
        return root.GetError();
    }

    /*
     * Opening just the prefix keeps discovery independent of total payload size.
     * A concurrent last close may retire a name between enumeration and open.
     */
    const auto                          prefix = std::to_string(domain) + "-";
    std::vector<Service>                services;
    std::error_code                     error;
    std::filesystem::directory_iterator current(root.GetValue(), error);
    for (; !error && current != std::filesystem::directory_iterator{}; current.increment(error)) {
        const auto filename = current->path().filename();
#if defined(XOS_SME_WINDOWS)
        // Service leaves are ASCII. Ignore unrelated names outside the active code page.
        if (std::any_of(filename.native().begin(), filename.native().end(),
                        [](wchar_t ch) { return ch > 127; })) {
            continue;
        }
#endif
        const auto leaf = filename.string();
        Service    service{};
        if (!Decode(leaf, prefix, service)) {
            continue;
        }
        Detail::Region region;
        if (auto status = region.Open(directory, leaf, false)) {
            if (status == std::errc::no_such_file_or_directory) {
                continue;
            }
            return status;
        }
        if (region.Length() < sizeof(Detail::Control)) {
            continue;
        }
        if (auto status = region.Map(sizeof(Detail::Control), false)) {
            return status;
        }
        if (Inspect(region, service)) {
            service.options_.domain_    = domain;
            service.options_.directory_ = directory;
            services.push_back(std::move(service));
        }
    }
    if (error) {
        return error;
    }
    std::sort(services.begin(), services.end(), [](const Service& left, const Service& right) {
        return left.name_ == right.name_ ? left.pattern_ < right.pattern_
                                         : left.name_ < right.name_;
    });
    return std::move(services);
#else
    static_cast<void>(domain);
    static_cast<void>(directory);
    return std::errc::operation_not_supported;
#endif
}

}  // namespace XOS::Sme
