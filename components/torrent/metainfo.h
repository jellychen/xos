/**
 * @file metainfo.h
 * @brief Represents the validated v1 file and piece layout of a torrent.
 */

#ifndef XOS_TORRENT_METAINFO_H
#define XOS_TORRENT_METAINFO_H

#include "digest.h"
#include "peer.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief Maximum size of a metadata message, excluding its extension header.
 */
inline constexpr std::size_t kMetadataLimit = 8 * 1024 * 1024;

/**
 * @brief One file in the logical torrent byte stream.
 */
struct File {
    /**
     * @brief Validated path relative to the download directory.
     */
    std::filesystem::path path_;
    /**
     * @brief Absolute byte offset in the torrent stream.
     */
    std::int64_t offset_;
    /**
     * @brief File length in bytes.
     */
    std::int64_t size_;
    /**
     * @brief Padding is represented by zeros instead of an on-disk file.
     */
    bool padding_;
};

/**
 * @brief Validated immutable layout after publication to the peer workers.
 */
class Metainfo {
public:

    /**
     * @brief Exact bencoded info dictionary, also sent to magnet peers.
     */
    std::string info_;
    /**
     * @brief v1 info hash used for swarm identification.
     */
    Digest hash_;
    /**
     * @brief Concatenated SHA-1 digests, one per piece in stream order.
     */
    std::string hashes_;
    /**
     * @brief Files ordered by offset within the logical payload.
     */
    std::vector<File> files_;
    /**
     * @brief Tracker addresses advertised by the torrent.
     */
    std::vector<std::string> trackers_;
    /**
     * @brief Size of one full piece in bytes.
     */
    std::uint32_t piece_length_ = 0;
    /**
     * @brief Full logical length including any padding.
     */
    std::int64_t size_ = 0;
    /**
     * @brief Sum of non-padding file sizes.
     */
    std::int64_t payload_size_ = 0;
    /**
     * @brief Private torrents only advertise their torrent tracker.
     */
    bool private_ = false;

    /**
     * @brief Returns the number of v1 pieces.
     */
    [[nodiscard]] std::size_t PieceCount() const noexcept;

    /**
     * @brief Returns the actual size of a piece, accounting for the last short piece.
     * @param index Valid piece index.
     * @return Piece size in bytes.
     */
    [[nodiscard]] std::size_t PieceSize(std::size_t index) const noexcept;

    /**
     * @brief Verifies a piece against its digest.
     * @param index Valid piece index.
     * @param data Whole piece contents.
     * @return True if its length and digest match.
     */
    [[nodiscard]] bool Verify(std::size_t index, std::string_view data) const noexcept;
};

/**
 * @brief Reads and validates a .torrent file, hashing its exact info dictionary.
 * @param path Path to the metadata file.
 * @return Validated torrent layout.
 */
[[nodiscard]] Metainfo ReadTorrent(const std::filesystem::path& path);

/**
 * @brief Builds a layout from the raw info dictionary embedded in a magnet response.
 * @param info Exact bencoded bytes whose hash was already checked by the receiver.
 * @return Validated torrent layout.
 */
[[nodiscard]] Metainfo ReadInfo(std::string&& info);

/**
 * @brief Parses a v1 magnet URI.
 * @param uri URI with a btih exact topic.
 * @param trackers Appended tracker query values.
 * @param peers Appended x.pe endpoints.
 * @return The expected raw info hash.
 */
[[nodiscard]] Digest
ReadMagnet(std::string_view uri, std::vector<std::string>& trackers, std::vector<Peer>& peers);

/**
 * @brief Parses a numeric IPv4 or bracketed IPv6 endpoint and its port.
 * @param text Address and decimal port.
 * @return Endpoint.
 */
[[nodiscard]] Peer ReadEndpoint(std::string_view text);

}

#endif
