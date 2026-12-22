/**
 * @file metainfo.cc
 * @brief Validates metadata, portable paths, and v1 magnet identities.
 */

#include "metainfo.h"

#include "bencode.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace XOS::Torrent::Detail {

namespace {

namespace fs = std::filesystem;

/**
 * @brief Reads a required metadata value of a known type.
 * @param tree Parsed metadata.
 * @param parent Dictionary index.
 * @param key Required key.
 * @param kind Required value kind.
 * @return Borrowed value.
 */
const Node& Require(const Bencode& tree, std::size_t parent, std::string_view key, Kind kind) {
    const auto& value = tree.At(tree.Find(parent, key));
    if (value.kind_ != kind) {
        throw std::invalid_argument("Invalid torrent field " + std::string(key));
    }
    return value;
}

/**
 * @brief Folds ASCII names for portable case collision checks.
 * @param name Relative path in UTF-8.
 * @return Folded path.
 */
std::string Fold(std::string_view name) {
    std::string folded(name);
    for (auto& byte : folded) {
        if (byte >= 'A' && byte <= 'Z') {
            byte += 'a' - 'A';
        }
    }
    return folded;
}

/**
 * @brief Decodes a single portable path component.
 * @param name UTF-8 component from metadata.
 * @return Relative native component.
 */
fs::path DecodeName(std::string_view name) {
    if (name.empty() || name.size() > 255 || name.find_first_of("/\\:<>|?*\"") != name.npos ||
        name.back() == '.' || name.back() == ' ' ||
        std::any_of(name.begin(), name.end(), [](unsigned char byte) { return byte < 32; })) {
        throw std::invalid_argument("Unsafe torrent file name");
    }
    auto stem = Fold(name.substr(0, name.find('.')));
#if defined(_WIN32)
    while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    if (stem == "conin$" || stem == "conout$" ||
        ((stem.starts_with("com") || stem.starts_with("lpt")) &&
         (stem.substr(3) == "\xc2\xb9" || stem.substr(3) == "\xc2\xb2" ||
          stem.substr(3) == "\xc2\xb3"))) {
        throw std::invalid_argument("Reserved Windows device name");
    }
#endif
    if (stem == "con" || stem == "aux" || stem == "prn" || stem == "nul" ||
        ((stem.starts_with("com") || stem.starts_with("lpt")) && stem.size() == 4 &&
         stem.back() >= '0' && stem.back() <= '9')) {
        throw std::invalid_argument("Reserved torrent file name");
    }
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size()));
}

/**
 * @brief Records a file and checks logical size arithmetic before updating offsets.
 * @param meta Layout under construction.
 * @param path Validated relative path.
 * @param size File length in bytes.
 * @param padding Whether the file represents zeros.
 */
void AddFile(Metainfo& meta, fs::path path, std::int64_t size, bool padding) {
    if (size < 0 || size > std::numeric_limits<std::int64_t>::max() - meta.size_) {
        throw std::invalid_argument("Invalid torrent file size");
    }
    meta.files_.push_back({std::move(path), meta.size_, size, padding});
    meta.size_ += size;
    if (!padding) {
        meta.payload_size_ += size;
    }
}

/**
 * @brief Checks that different payload entries cannot target the same path or an ancestor.
 * @param files Validated file records.
 */
void CheckPaths(const std::vector<File>& files) {
    std::vector<std::string> paths;
    paths.reserve(files.size());
    for (const auto& file : files) {
        if (!file.padding_) {
            const auto name = file.path_.generic_u8string();
            paths.push_back(Fold({reinterpret_cast<const char*>(name.data()), name.size()}));
        }
    }
    std::sort(paths.begin(), paths.end());
    if (std::adjacent_find(paths.begin(), paths.end()) != paths.end()) {
        throw std::invalid_argument("Duplicate torrent path");
    }
    for (const auto& path : paths) {
        const auto prefix = path + '/';
        const auto next   = std::lower_bound(paths.begin(), paths.end(), prefix);
        if (next != paths.end() && next->starts_with(prefix)) {
            throw std::invalid_argument("Conflicting torrent file and directory");
        }
    }
}

/**
 * @brief Returns the hexadecimal value of an ASCII digit.
 * @param byte Wire byte.
 * @return Value from zero to fifteen, or minus one for invalid input.
 */
int Hex(char byte) {
    if (byte >= '0' && byte <= '9') {
        return byte - '0';
    }
    byte = static_cast<char>(byte | 32);
    if (byte >= 'a' && byte <= 'f') {
        return byte - 'a' + 10;
    }
    return -1;
}

/**
 * @brief Decodes percent escapes in a magnet query component.
 * @param text Encoded value.
 * @return Decoded bytes.
 */
std::string Unescape(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    while (!text.empty()) {
        char byte = text.front();
        text.remove_prefix(1);
        if (byte == '%') {
            if (text.size() < 2 || Hex(text[0]) < 0 || Hex(text[1]) < 0) {
                throw std::invalid_argument("Invalid magnet escape");
            }
            byte = static_cast<char>(Hex(text[0]) * 16 + Hex(text[1]));
            text.remove_prefix(2);
        }
        result.push_back(byte);
    }
    return result;
}

/**
 * @brief Decodes a hexadecimal or base32 v1 exact topic.
 * @param text Bytes following urn:btih:.
 * @return Binary info hash.
 */
Digest DecodeHash(std::string_view text) {
    Digest digest{};
    if (text.size() == 40) {
        for (std::size_t index = 0; index < digest.size(); ++index) {
            const auto hi = Hex(text[index * 2]);
            const auto lo = Hex(text[index * 2 + 1]);
            if (hi < 0 || lo < 0) {
                throw std::invalid_argument("Invalid magnet info hash");
            }
            digest[index] = static_cast<char>(hi * 16 + lo);
        }
        return digest;
    }
    if (text.size() != 32) {
        throw std::invalid_argument("Invalid magnet info hash length");
    }

    std::uint32_t value = 0;
    unsigned      bits  = 0;
    std::size_t   index = 0;
    for (const auto byte : text) {
        const auto digit =
            std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ234567")
                .find(byte >= 'a' && byte <= 'z' ? static_cast<char>(byte - ('a' - 'A')) : byte);
        if (digit == std::string_view::npos) {
            throw std::invalid_argument("Invalid base32 magnet info hash");
        }
        value = (value << 5) | static_cast<std::uint32_t>(digit);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            digest[index++] = static_cast<char>(value >> bits);
        }
    }
    return digest;
}

}

/**
 * @brief Returns the size of the piece hash table.
 */
std::size_t Metainfo::PieceCount() const noexcept {
    return hashes_.size() / Digest{}.size();
}

/**
 * @brief Returns the actual length of the piece at the supplied index.
 */
std::size_t Metainfo::PieceSize(std::size_t index) const noexcept {
    return static_cast<std::size_t>(std::min<std::int64_t>(
        piece_length_, size_ - static_cast<std::int64_t>(index) * piece_length_));
}

/**
 * @brief Checks the piece length and serialized SHA-1 value.
 * @param index Valid piece index.
 * @param data Entire received or locally read piece.
 * @return True when data is verified.
 */
bool Metainfo::Verify(std::size_t index, std::string_view data) const noexcept {
    if (data.size() != PieceSize(index)) {
        return false;
    }
    const auto digest = Sha1(data);
    return hashes_.compare(index * digest.size(), digest.size(), digest.data(), digest.size()) == 0;
}

/**
 * @brief Decodes a .torrent file without re-encoding its info dictionary.
 * @param path Metadata file on disk.
 * @return Validated torrent layout and tracker addresses.
 */
Metainfo ReadTorrent(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        const auto error =
            fs::exists(path) ? std::errc::io_error : std::errc::no_such_file_or_directory;
        throw fs::filesystem_error("Open torrent metadata", path, std::make_error_code(error));
    }
    const auto length = file.tellg();
    if (length <= 0 || length > static_cast<std::streamoff>(kMetadataLimit)) {
        throw std::invalid_argument("Cannot read torrent file or its metadata exceeds the limit");
    }
    std::string bytes(static_cast<std::size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), length)) {
        throw fs::filesystem_error(
            "Read torrent metadata", path, std::make_error_code(std::errc::io_error));
    }
    const Bencode tree(bytes);
    const auto&   info = Require(tree, 1, "info", Kind::DICTIONARY);
    if (tree.At(1).encoded_.size() != bytes.size()) {
        throw std::invalid_argument("Unexpected trailing torrent metadata");
    }
    auto        meta    = ReadInfo(std::string(info.encoded_));
    const auto& primary = tree.At(tree.Find(1, "announce"));
    if (!primary.text_.empty()) {
        meta.trackers_.emplace_back(primary.text_);
    }
    const auto tiers = tree.Find(1, "announce-list");
    if (tree.At(tiers).kind_ == Kind::LIST) {
        for (auto tier = tiers + 1; tier < tree.At(tiers).next_; tier = tree.At(tier).next_) {
            if (tree.At(tier).kind_ == Kind::LIST) {
                for (auto url = tier + 1; url < tree.At(tier).next_; url = tree.At(url).next_) {
                    if (!tree.At(url).text_.empty() && meta.trackers_.size() < 32) {
                        meta.trackers_.emplace_back(tree.At(url).text_);
                    }
                }
            }
        }
    }
    return meta;
}

/**
 * @brief Validates v1 layout, including the v1 side of hybrid metadata.
 * @param info Exact bytes of the info dictionary.
 * @return Validated layout.
 */
Metainfo ReadInfo(std::string&& info) {
    const Bencode tree(info);
    if (tree.At(1).encoded_.size() != info.size()) {
        throw std::invalid_argument("Unexpected trailing info bytes");
    }
    Metainfo meta;
    meta.hash_          = Sha1(info);
    const auto interval = Require(tree, 1, "piece length", Kind::INTEGER).integer_;
    if (interval <= 0 || interval > 16 * 1024 * 1024) {
        throw std::invalid_argument("Torrent piece length is outside the supported range");
    }
    meta.piece_length_   = static_cast<std::uint32_t>(interval);
    const auto& utf8Name = tree.At(tree.Find(1, "name.utf-8"));
    const auto  name     = utf8Name.kind_ == Kind::STRING ? utf8Name.text_
                                                          : Require(tree, 1, "name", Kind::STRING).text_;
    const auto  rootPath = DecodeName(name);
    const auto  files    = tree.Find(1, "files");
    if (tree.At(files).kind_ == Kind::LIST) {
        for (auto entry = files + 1; entry < tree.At(files).next_; entry = tree.At(entry).next_) {
            auto       path  = rootPath;
            const auto utf8  = tree.Find(entry, "path.utf-8");
            const auto parts = tree.At(utf8).kind_ == Kind::LIST ? utf8 : tree.Find(entry, "path");
            if (tree.At(parts).kind_ != Kind::LIST || tree.At(parts).next_ == parts + 1) {
                throw std::invalid_argument("Invalid torrent path");
            }
            for (auto part = parts + 1; part < tree.At(parts).next_; part = tree.At(part).next_) {
                path /= DecodeName(tree.At(part).text_);
            }
            const auto attributes = tree.At(tree.Find(entry, "attr")).text_;
            if (attributes.find('l') != attributes.npos) {
                throw std::invalid_argument("Torrent symbolic links are unsupported");
            }
            AddFile(
                meta,
                std::move(path),
                Require(tree, entry, "length", Kind::INTEGER).integer_,
                attributes.find('p') != attributes.npos);
        }
    } else {
        AddFile(meta, rootPath, Require(tree, 1, "length", Kind::INTEGER).integer_, false);
    }

    const auto hashes = Require(tree, 1, "pieces", Kind::STRING).text_;
    const auto count  = meta.size_ / interval + (meta.size_ % interval != 0);
    if (meta.files_.empty() || hashes.size() % Digest{}.size() != 0 ||
        hashes.size() / Digest{}.size() != static_cast<std::uint64_t>(count)) {
        throw std::invalid_argument("Torrent file size and piece table disagree");
    }
    CheckPaths(meta.files_);
    meta.private_ = tree.At(tree.Find(1, "private")).integer_ == 1;
    meta.hashes_  = hashes;
    meta.info_    = std::move(info);
    return meta;
}

/**
 * @brief Parses an IPv4 or bracketed IPv6 endpoint.
 * @param text Address and port.
 * @return Peer endpoint.
 */
Peer ReadEndpoint(std::string_view text) {
    const auto delimiter = text.rfind(':');
    if (delimiter == text.npos || delimiter == 0) {
        throw std::invalid_argument("Peer is missing an address or port");
    }
    auto address = text.substr(0, delimiter);
    if (address.starts_with('[') && address.ends_with(']')) {
        address = address.substr(1, address.size() - 2);
    }
    const auto    portText = text.substr(delimiter + 1);
    std::uint16_t port{};
    const auto    end    = portText.data() + portText.size();
    const auto    parsed = std::from_chars(portText.data(), end, port);
    if (parsed.ec != std::errc{} || parsed.ptr != end || address.empty()) {
        throw std::invalid_argument("Invalid peer endpoint");
    }
    return {std::string(address), port};
}

/**
 * @brief Extracts the v1 hash, tracker addresses, and explicit magnet peers.
 * @param uri Magnet URI.
 * @param trackers Output tracker list.
 * @param peers Output explicit peers.
 * @return Binary v1 info hash.
 */
Digest
ReadMagnet(std::string_view uri, std::vector<std::string>& trackers, std::vector<Peer>& peers) {
    if (!uri.starts_with("magnet:?") || uri.size() > 65536) {
        throw std::invalid_argument("Invalid magnet URI");
    }
    uri.remove_prefix(8);
    Digest hash{};
    bool   found = false;
    while (!uri.empty()) {
        const auto amp    = uri.find('&');
        const auto field  = uri.substr(0, amp);
        const auto equals = field.find('=');
        if (equals != field.npos) {
            const auto key   = field.substr(0, equals);
            auto       value = Unescape(field.substr(equals + 1));
            if (key == "xt" && std::string_view(value).starts_with("urn:btih:")) {
                const auto candidate = DecodeHash(std::string_view(value).substr(9));
                if (found && hash != candidate) {
                    throw std::invalid_argument("Conflicting magnet info hashes");
                }
                hash  = candidate;
                found = true;
            } else if (key == "tr" && trackers.size() < 32) {
                trackers.push_back(std::move(value));
            } else if (key == "x.pe" && peers.size() < 128) {
                peers.push_back(ReadEndpoint(value));
            }
        }
        if (amp == uri.npos) {
            break;
        }
        uri.remove_prefix(amp + 1);
    }
    if (!found) {
        throw std::invalid_argument("Magnet URI requires a v1 btih info hash");
    }
    return hash;
}

}
