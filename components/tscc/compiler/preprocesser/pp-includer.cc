/**
 * @file pp-includer.cc
 * @brief Loads, owns and normalizes filesystem include sources for one preprocessing request.
 */

#include "pp-strings.h"

#include "pp-includer.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>

namespace XOS::TSCC::PP {

/**
 * @brief Reads include settings and borrows the validated search paths for this request.
 * @param options Optional settings kept alive while the resolver is in use.
 */
Includer::Includer(const TSCCPreprocessOptions* options) {
    if (!options) {
        return;
    }
    max_depth_             = options->max_include_depth_ ? options->max_include_depth_ : 64;
    glslang_compatibility_ = options->glslang_compatibility_;
    directories_           = options->include_directories_;
    directory_count_       = options->include_directory_count_;
}

/**
 * @brief Allocates a failure result with independently owned diagnostic text.
 * @param message Error explanation retained until ReleaseInclude.
 * @return Owned result with an empty header name, identifying failed resolution.
 */
Includer::IncludeResult* Includer::Error(const std::string& message) {
    auto result = std::make_unique<IncludeResult>();
    result->text_.assign(message.data(), message.size());
    result->header_data_   = result->text_.data();
    result->header_length_ = result->text_.size();
    return result.release();
}

/**
 * @brief Reads a regular file using the same newline policy as its root source.
 * @param filename Candidate filesystem path, canonicalized for nested relative resolution.
 * @return Owned source, owned content error, or null when no readable regular file exists.
 */
Includer::IncludeResult* Includer::Read(const std::string& filename) {
    std::error_code             error;
    const std::filesystem::path path(filename);
    if (!std::filesystem::is_regular_file(path, error) || error) {
        return nullptr;
    }

    const auto canonical = std::filesystem::canonical(path, error);
    if (error) {
        return nullptr;
    }
    std::ifstream input;
    input.rdbuf()->pubsetbuf(read_buffer_.data(), read_buffer_.size());
    input.open(path, std::ios::binary);
    if (!input) {
        return nullptr;
    }

    TString bytes((std::istreambuf_iterator<char>(input)), {});
    if (input.bad()) {
        return Error(Text::kCouldNotReadIncludeFile + filename);
    }

    if (bytes.find('\0') != TString::npos) {
        return Error(Text::kIncludeFileContainsNulBytes + filename);
    }

    auto result          = std::make_unique<IncludeResult>();
    result->header_name_ = glslang_compatibility_ ? filename : canonical.string();
    if (glslang_compatibility_ || bytes.find('\r') == TString::npos) {
        result->text_.swap(bytes);
    } else {
        result->text_.reserve(bytes.size());
        for (size_t i = 0; i < bytes.size(); ++i) {
            const char ch = bytes[i];
            if (ch == '\r' || ch == '\n') {
                result->text_ += '\n';
                if (i + 1 < bytes.size() && (bytes[i + 1] == '\r' || bytes[i + 1] == '\n') &&
                    bytes[i + 1] != ch) {
                    ++i;
                }
            } else {
                result->text_ += ch;
            }
        }
    }
    result->header_data_   = result->text_.data();
    result->header_length_ = result->text_.size();
    return result.release();
}

/**
 * @brief Searches the including directory for a quoted include.
 * @param header_name Borrowed requested filename.
 * @param includer_name Borrowed current filename, or empty for the current working directory.
 * @param inclusion_depth Active depth, bounded before file reading to stop unguarded cycles.
 * @return Owned result, owned depth error, or null so the caller can try system directories.
 */
Includer::IncludeResult*
Includer::IncludeLocal(const char* header_name, const char* includer_name, size_t inclusion_depth) {
    if (inclusion_depth > max_depth_) {
        return Error(Text::kMaximumIncludeDepthExceededPossibleIncludeCycle);
    }
    std::string portable(header_name);
    if (glslang_compatibility_) {
        std::replace(portable.begin(), portable.end(), '\\', '/');
    }

    const std::filesystem::path requested(portable);
    if (requested.is_absolute()) {
        return Read(requested.string());
    }

    const std::filesystem::path parent = std::filesystem::path(includer_name).parent_path();
    return Read((parent / requested).string());
}

/**
 * @brief Searches configured directories in order for an angle include or quoted fallback.
 * @param header_name Borrowed requested filename.
 * @param includer_name Unused containing filename; system search does not use its directory.
 * @param inclusion_depth Active depth, checked before filesystem access.
 * @return Owned result or diagnostic; null if no search candidate exists.
 */
Includer::IncludeResult* Includer::IncludeSystem(
    const char* header_name,
    const char* includer_name,
    size_t      inclusion_depth) {
    if (inclusion_depth > max_depth_) {
        return Error(Text::kMaximumIncludeDepthExceededPossibleIncludeCycle);
    }
    std::string portable(header_name);
    if (glslang_compatibility_) {
        std::replace(portable.begin(), portable.end(), '\\', '/');
    }

    const std::filesystem::path requested(portable);
    if (requested.is_absolute()) {
        return Read(requested.string());
    }
    for (std::size_t i = 0; i < directory_count_; ++i) {
        if (auto* result = Read((std::filesystem::path(directories_[i]) / requested).string())) {
            return result;
        }
    }

    return nullptr;
}

/**
 * @brief Deletes the include result and releases its owned source or error message.
 * @param result Result returned by this resolver, or null after a failed lookup.
 */
void Includer::ReleaseInclude(IncludeResult* result) {
    delete result;
}
}
