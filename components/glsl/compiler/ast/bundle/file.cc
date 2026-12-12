/**
 * @file file.cc
 * @brief Adapts the binary buffer API to efficient file reads and transactional replacement.
 */

#include "bundle.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace GLSL {

namespace {

/**
 * @brief Owns a unique sibling directory used to stage one file replacement.
 */
class StagingDirectory final {
public:

    /**
     * @brief Reserves a directory on the destination filesystem without sharing a temporary file.
     * @param parent Directory containing the final destination.
     */
    explicit StagingDirectory(const std::filesystem::path& parent) {
        static std::atomic<unsigned long long> sequence{0};
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned i = 0; i < 32; ++i) {
            const auto ticket = sequence.fetch_add(1, std::memory_order_relaxed);
            auto       next =
                parent / (".glsl-ast-" + std::to_string(now) + "-" + std::to_string(ticket));
            if (std::filesystem::create_directory(next)) {
                path_ = std::move(next);
                return;
            }
        }
        throw std::runtime_error("Could not reserve an AST bundle staging directory");
    }

    /**
     * @brief Removes the staging file after failure and the empty directory after commit.
     */
    ~StagingDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    /**
     * @return Path of the private staging directory.
     */
    const std::filesystem::path& GetPath() const noexcept {
        return path_;
    }

private:

    std::filesystem::path path_;
};

}

/**
 * @brief Writes the archive beside its destination and commits it with a rename.
 * @param root Semantic root to encode.
 * @param path Output file.
 * @param error Optional failure detail.
 * @return True after the binary file was replaced.
 */
bool AstBundle::WriteFile(
    const IrNode&                root,
    const std::filesystem::path& path,
    std::string*                 error) {
    std::vector<std::byte> buffer;
    if (!Serialize(root, buffer, error)) {
        return false;
    }

    try {
        if (buffer.size() >
            static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
            throw std::runtime_error("AST bundle is too large for file output");
        }
        StagingDirectory staging(path.parent_path());
        const auto       temporary = staging.GetPath() / "bundle";
        std::ofstream    output(temporary, std::ios::binary | std::ios::trunc);
        output.write(
            reinterpret_cast<const char*>(buffer.data()),
            static_cast<std::streamsize>(buffer.size()));
        output.close();
        if (!output) {
            throw std::runtime_error("Could not write AST bundle file");
        }
        std::filesystem::rename(temporary, path);
        return true;
    } catch (const std::exception& failure) {
        if (error != nullptr) {
            *error = failure.what();
        }
        return false;
    }
}

/**
 * @brief Reads the file in one bounded transfer before invoking the memory loader.
 * @param path Input binary file.
 * @param error Optional failure detail.
 * @return Loaded root, or null on failure.
 */
const IrNode* AstBundle::LoadFile(const std::filesystem::path& path, std::string* error) {
    try {
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        const auto    position = input.tellg();
        if (position < 0 ||
            static_cast<std::uintmax_t>(position) > std::min<std::uintmax_t>(
                                                        std::numeric_limits<std::streamsize>::max(),
                                                        std::numeric_limits<std::size_t>::max())) {
            throw std::runtime_error("Could not determine AST bundle file size");
        }
        const auto             size = static_cast<std::streamsize>(position);
        std::vector<std::byte> buffer(static_cast<std::size_t>(size));
        input.seekg(0);
        if ((size != 0 && !input.read(reinterpret_cast<char*>(buffer.data()), size)) ||
            input.peek() != std::char_traits<char>::eof() || input.bad()) {
            throw std::runtime_error("Could not read complete AST bundle file");
        }
        return Load(buffer.data(), buffer.size(), error);
    } catch (const std::exception& failure) {
        if (error != nullptr) {
            *error = failure.what();
        }
        return nullptr;
    }
}

}
