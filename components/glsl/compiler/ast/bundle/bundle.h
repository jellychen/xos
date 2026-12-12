/**
 * @file bundle.h
 * @brief Saves and loads arena-owned GLSL AST graphs in a versioned binary format.
 */

#ifndef GLSL_AST_BUNDLE_H
#define GLSL_AST_BUNDLE_H

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace GLSL {

class IrArena;
class IrNode;

/**
 * @brief Owns one loaded AST, including the nodes, their types and source names.
 *
 * The input bytes may be released after loading. The returned root remains valid until the
 * next successful load or destruction. Independent bundles can be used on separate threads.
 */
class AstBundle final {
public:

    /**
     * @brief Initializes an empty bundle without allocating an arena.
     */
    AstBundle() noexcept;

    /**
     * @brief Releases the loaded AST and its arena.
     */
    ~AstBundle();

    /**
     * @brief Encodes the graph reachable from a semantic root.
     * @param root Root of a valid AST that stays alive for the duration of the write.
     * @param buffer Destination replaced on success.
     * @param error Optional diagnostic cleared on success.
     * @return True on success. The prior contents of buffer survive a failed write.
     */
    [[nodiscard]] static bool
    Serialize(const IrNode& root, std::vector<std::byte>& buffer, std::string* error = nullptr);

    /**
     * @brief Serializes and atomically replaces a binary file.
     * @param root Root of a valid AST that stays alive for the duration of the write.
     * @param path Destination filesystem path.
     * @param error Optional diagnostic cleared on success.
     * @return True when the file has been committed.
     */
    [[nodiscard]] static bool
    WriteFile(const IrNode& root, const std::filesystem::path& path, std::string* error = nullptr);

    /**
     * @brief Validates and loads a complete binary buffer.
     * @param data Address of the first input byte.
     * @param size Number of readable bytes at data.
     * @param error Optional diagnostic cleared on success.
     * @return Loaded root, or null on failure. A previous successful load remains valid on failure.
     */
    [[nodiscard]] const IrNode*
    Load(const std::byte* data, std::size_t size, std::string* error = nullptr);

    /**
     * @brief Reads and loads a complete binary file.
     * @param path Input filesystem path.
     * @param error Optional diagnostic cleared on success.
     * @return Loaded root, or null on failure.
     */
    [[nodiscard]] const IrNode* LoadFile(
        const std::filesystem::path& path,
        std::string*                 error = nullptr);

    /**
     * @return Current loaded root, or null before the first successful load.
     */
    const IrNode* GetRoot() const noexcept {
        return root_;
    }

private:

    /**
     * @brief Arena owning the entire loaded graph.
     */
    std::unique_ptr<IrArena> arena_;

    /**
     * @brief Borrowed root in arena_.
     */
    const IrNode* root_ = nullptr;
};

}

#endif
