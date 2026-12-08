/**
 * @file temporary-path.cc
 * @brief Generates staging paths without touching the filesystem.
 */

#include "temporary-path.h"
#include "../types/uuid.h"
#include "../path/detail.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace XOS::Common::Detail {

/**
 * @brief Use an unpredictable suffix for a candidate that must still be created exclusively.
 * @param parent Directory for the new name.
 * @return Candidate path or a random-source error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Result<std::filesystem::path, std::error_code> NextTemporaryPath(
    const std::filesystem::path& parent) {
    using Candidate = Result<std::filesystem::path, std::error_code>;
    const auto id   = UUID::GenerateRandomV4();
    if (!id) {
        return Candidate::Failure(id.GetError());
    }
    constexpr std::string_view                            kPrefix = ".nxr-tmp-";
    std::array<char, kPrefix.size() + UUID::text_length_> name;
    std::copy(kPrefix.begin(), kPrefix.end(), name.begin());
    id.GetValue().WriteLowercase(std::span(name).subspan<kPrefix.size()>());
    return Candidate::Success(parent / std::string_view(name.data(), name.size()));
}

/**
 * @brief Compose a validated filename with a cryptographically random identifier.
 * @param parent Parent directory for the generated entry.
 * @param prefix Borrowed filename prefix.
 * @param suffix Borrowed filename suffix.
 * @return Candidate path or a validation, encoding or entropy error.
 */
Result<std::filesystem::path, std::error_code> NextTemporaryPath(
    const std::filesystem::path& parent,
    std::string_view             prefix,
    std::string_view             suffix) {
    using Candidate = Result<std::filesystem::path, std::error_code>;
    if (prefix == ".nxr-tmp-" && suffix.empty()) {
        return NextTemporaryPath(parent);
    }
    if (Path::Detail::HasNul(prefix) || Path::Detail::HasNul(suffix) ||
        prefix.find_first_of(Path::Detail::kSeparators) != prefix.npos ||
        suffix.find_first_of(Path::Detail::kSeparators) != suffix.npos) {
        return Candidate::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto id = UUID::GenerateRandomV4();
    if (!id) {
        return Candidate::Failure(id.GetError());
    }
    std::array<char, UUID::text_length_> generated;
    id.GetValue().WriteLowercase(generated);
    std::string name(prefix);
    name.append(generated.data(), generated.size());
    name.append(suffix);
    try {
        const auto leaf = Path::Detail::MakeNative(name);
        if (leaf.has_root_path() || Path::IsReserved(name)) {
            return Candidate::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        return Candidate::Success(parent / leaf);
    } catch (const std::filesystem::filesystem_error& error) {
        return Candidate::Failure(error.code());
    }
}

}  // namespace XOS::Common::Detail
