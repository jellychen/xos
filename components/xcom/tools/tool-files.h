/**
 * @file tool-files.h
 * @brief Shares text input and Unicode path diagnostics between native tool commands.
 */

#ifndef XOS_XCOM_TOOLS_TOOL_FILES_H
#define XOS_XCOM_TOOLS_TOOL_FILES_H

#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::Xcom::Tools {

/**
 * @brief Convert a native file path to UTF-8 for a diagnostic or ASCII name validation.
 * @param path Path to convert.
 * @return Owned UTF-8 bytes.
 */
[[nodiscard]] std::string PathText(const std::filesystem::path& path);

/**
 * @brief Read a file as binary text.
 * @param path Native path to read.
 * @return Owned file bytes preserving line endings.
 * @throws std::runtime_error If the path cannot be read.
 */
[[nodiscard]] std::string ReadText(const std::filesystem::path& path);

/**
 * @brief Write UTF-8 bytes into a tool-owned staging file.
 * @param path Destination reserved by the caller.
 * @param contents Byte sequence to write without translating line endings.
 * @throws std::runtime_error If opening, writing or closing the file fails.
 */
void WriteText(const std::filesystem::path& path, std::string_view contents);

/**
 * @brief Generate a canonical version-four UUID using native entropy.
 * @return Lowercase UUID text.
 * @throws std::system_error If the system random source fails.
 */
[[nodiscard]] std::string NewUuid();

}  // namespace XOS::Xcom::Tools

#endif  // XOS_XCOM_TOOLS_TOOL_FILES_H
