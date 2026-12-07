/**
 * @file source.h
 * @brief Identifies the metadata or magnet link for a BitTorrent transfer.
 */

#ifndef XOS_TORRENT_SOURCE_H
#define XOS_TORRENT_SOURCE_H

#include <filesystem>
#include <string>
#include <string_view>
#include <variant>

namespace XOS::Torrent {

namespace Detail {
class Session;
}

/**
 * @brief A local .torrent file or a magnet URI.
 * @details Construction copies the input. The transfer reads or parses it asynchronously.
 */
class Source {
public:

    /**
     * @brief Selects a local .torrent file.
     * @param path File to read when the transfer starts.
     * @return The torrent source.
     */
    [[nodiscard]] static Source FromFile(const std::filesystem::path& path);

    /**
     * @brief Selects a magnet URI.
     * @param uri Magnet URI containing a v1 info hash.
     * @return The torrent source.
     */
    [[nodiscard]] static Source FromMagnet(std::string_view uri);

private:

    /**
     * @brief Initializes the selected source.
     * @param value Owned path or URI.
     */
    explicit Source(std::variant<std::filesystem::path, std::string>&& value);

    /**
     * @brief Owned metadata location or URI, distinguished by type.
     */
    std::variant<std::filesystem::path, std::string> value_;

    friend class Detail::Session;
};

}

#endif
