/**
 * @file ini.cc
 * @brief Parses INI text and indexes slices of one owned buffer.
 */

#include "ini.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#if defined(__APPLE__)
#include <locale.h>
#endif

#if defined(__cpp_lib_filesystem) && !defined(XOS_INI_NO_FILE_IO)
#define XOS_INI_HAS_FILE_IO
#include <array>
#include <cerrno>
#include <cstdio>
#include <system_error>

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <share.h>
#endif
#endif

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#define XOS_INI_HAS_EXCEPTIONS
#endif

namespace XOS {

namespace {

/**
 * @brief Compare a boolean token to an all-lowercase ASCII keyword.
 * @param text Value from the configuration.
 * @param word Lowercase ASCII letters.
 * @return True for an exact match ignoring ASCII case.
 */
bool MatchesWord(std::string_view text, std::string_view word) noexcept {
    if (text.size() != word.size()) {
        return false;
    }
    for (std::size_t index = 0; index < word.size(); ++index) {
        if (text[index] != word[index] && text[index] != word[index] - ('a' - 'A')) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Parse a decimal on libraries lacking a floating-point from_chars overload.
 * @tparam T Floating-point destination.
 * @param text Nonempty slice ending at whitespace or the snapshot's terminating null.
 * @return Finite number or std::nullopt for malformed input or a range error.
 */
template <typename T>
std::optional<T> ParsePortableFloat(std::string_view text) noexcept {
    // Reject hexadecimal, non-finite and whitespace-prefixed forms accepted by C parsers.
    if (text.find_first_not_of("0123456789-.eE+") != std::string_view::npos) {
        return std::nullopt;
    }

    T number = 0;
#if defined(__APPLE__) || defined(__ANDROID__)
    // Snapshot values end at whitespace or NUL, so the C parser can read the slice in place.
    char* end = nullptr;
#if defined(__APPLE__)
    static const std::unique_ptr<std::remove_pointer_t<locale_t>, decltype(&freelocale)> locale(
        newlocale(LC_NUMERIC_MASK, "C", nullptr), &freelocale);
    if (!locale) {
        return std::nullopt;
    }
    if constexpr (std::is_same_v<T, float>) {
        number = strtof_l(text.data(), &end, locale.get());
    } else if constexpr (std::is_same_v<T, double>) {
        number = strtod_l(text.data(), &end, locale.get());
    } else {
        number = strtold_l(text.data(), &end, locale.get());
    }
#else
    // Bionic uses a period as the decimal separator in all locales.
    if constexpr (std::is_same_v<T, float>) {
        number = std::strtof(text.data(), &end);
    } else if constexpr (std::is_same_v<T, double>) {
        number = std::strtod(text.data(), &end);
    } else {
        number = std::strtold(text.data(), &end);
    }
#endif
    if (end != text.data() + text.size()) {
        return std::nullopt;
    }
#else
    // Keep decimal syntax independent of the process locale on other older standard libraries.
#if defined(XOS_INI_HAS_EXCEPTIONS)
    try {
#endif
        std::istringstream input{std::string(text)};
        input.imbue(std::locale::classic());
        input >> std::noskipws >> number;
        if (!input.eof() || input.bad() ||
            (input.fail() && (number == 0 || std::abs(number) > (std::numeric_limits<T>::min)()))) {
            return std::nullopt;
        }
#if defined(XOS_INI_HAS_EXCEPTIONS)
    } catch (...) {
        return std::nullopt;
    }
#endif
#endif
    // Some libraries silently round an out-of-range nonzero mantissa to zero.
    if (!std::isfinite(number) ||
        (number == 0 && text.substr(0, text.find_first_of("eE")).find_first_of("123456789") !=
                            std::string_view::npos)) {
        return std::nullopt;
    }
    return number;
}

/**
 * @brief Recognize the whitespace removed at INI token boundaries.
 * @param character Byte at a token boundary.
 * @return True for spaces, tabs and carriage returns.
 */
bool IsWhitespace(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r';
}

/**
 * @brief Trim INI whitespace while keeping the view within the source buffer.
 * @param text A slice of the source to trim.
 * @return The trimmed slice, including a valid source position when empty.
 */
std::string_view Trim(std::string_view text) noexcept {
    while (!text.empty() && IsWhitespace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsWhitespace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/**
 * @brief Report a malformed line before any parsed entries are published.
 * @param lineNumber One-based input line number.
 * @param reason Description of the syntax error.
 * @return False in exception-free builds to stop parsing without publishing.
 * @throws std::invalid_argument With the line number and reason when exceptions are enabled.
 */
bool SyntaxError(std::size_t lineNumber, const char* reason) {
#if defined(XOS_INI_HAS_EXCEPTIONS)
    throw std::invalid_argument("INI line " + std::to_string(lineNumber) + ": " + reason);
#else
    (void)lineNumber;
    (void)reason;
    return false;
#endif
}

/**
 * @brief Hash a section name independently of its keys.
 * @param section Section name, including the empty name for global entries.
 * @return Seed for hashing each key in the section.
 */
std::size_t HashSection(std::string_view section) noexcept {
    return section.empty() ? 0 : std::hash<std::string_view>{}(section);
}

/**
 * @brief Combine the section hash and key hash for a single table lookup.
 * @param sectionHash Seed computed from the section name.
 * @param key Key name to hash.
 * @return Hash for the section and key pair.
 */
std::size_t HashEntry(std::size_t sectionHash, std::string_view key) noexcept {
    constexpr std::uint64_t kSectionMultiplier = 0x9e3779b97f4a7c15;
    auto hash = sectionHash * kSectionMultiplier + std::hash<std::string_view>{}(key);

    // The SplitMix64 finalizer spreads the combined hash before power-of-two masking.
    hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9;
    hash = (hash ^ (hash >> 27)) * 0x94d049bb133111eb;
    return static_cast<std::size_t>(hash ^ (hash >> 31));
}

#if defined(XOS_INI_HAS_FILE_IO)
/**
 * @brief Report unavailable file operations separately from failures for individual paths.
 * @param path Requested file path.
 * @param error Error captured immediately after opening or reading.
 * @return UNSUPPORTED for unavailable operations, or IO_ERROR without exceptions.
 * @throws std::filesystem::filesystem_error For ordinary file failures with exceptions enabled.
 */
Ini::LoadStatus FileError(const std::filesystem::path& path, int error) {
    const std::error_code code(error, std::generic_category());
    if (code == std::errc::function_not_supported || code == std::errc::operation_not_supported ||
        code == std::errc::not_supported) {
        return Ini::LoadStatus::UNSUPPORTED;
    }
#if defined(XOS_INI_HAS_EXCEPTIONS)
    throw std::filesystem::filesystem_error(
        "Cannot load INI file", path, code ? code : std::make_error_code(std::errc::io_error));
#else
    (void)path;
    return Ini::LoadStatus::IO_ERROR;
#endif
}

/**
 * @brief Open a binary file using the native path representation.
 * @param path Local path with no embedded null bytes.
 * @return Owned file handle, or a null handle if opening fails.
 */
std::unique_ptr<std::FILE, decltype(&std::fclose)> OpenBinaryFile(
    const std::filesystem::path& path) noexcept {
    // Preserve wide paths on Windows and allow concurrent access by other file handles.
#if defined(_WIN32) && !defined(__CYGWIN__)
    auto* file = path.empty() ? nullptr : _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
#else
    auto* file = std::fopen(path.c_str(), "rb");
#endif
    return {file, &std::fclose};
}
#endif

}  // namespace

/**
 * @brief Keeps the input and an immutable lookup index in one published configuration.
 */
class Ini::Snapshot {
public:

    /**
     * @brief Validate text and publish an indexed snapshot when it has keys.
     * @param text Buffer whose ownership is transferred to the snapshot.
     * @param current Previous snapshot replaced only after successful parsing.
     * @return LOADED on success, or INVALID_INPUT for malformed text without exceptions.
     * @throws std::invalid_argument If the input contains malformed INI.
     */
    static LoadStatus Replace(std::string&& text, std::unique_ptr<const Snapshot>& current);

    /**
     * @brief Resolve an entry through its combined section and key hash.
     * @param section Case-sensitive section name, or an empty name for global keys.
     * @param key Case-sensitive key name.
     * @return A view into the owned text, or std::nullopt for an absent key.
     */
    [[nodiscard]] std::optional<std::string_view> Get(
        std::string_view section,
        std::string_view key) const noexcept;

private:

    /**
     * @brief Stores offsets into the source, which remain valid when the snapshot is copied.
     */
    template <typename Offset>
    struct Slot {
        std::size_t hash_           = 0;  // Combined hash, cached for probes and rehashing.
        Offset      key_size_       = 0;  // Key length. Zero marks an unoccupied slot.
        Offset      key_offset_     = 0;  // Position of the key.
        Offset      section_offset_ = 0;  // Position of the section name.
        Offset      section_size_   = 0;  // Section name length, zero for global entries.
        Offset      value_offset_   = 0;  // Position of the value.
        Offset      value_size_     = 0;  // Value length, which can be zero.
    };

    /**
     * @brief Stores entries in a power-of-two array with vacant slots.
     */
    template <typename Offset>
    using Index = std::vector<Slot<Offset>>;

    /**
     * @brief Fits a slot in 32 bytes on 64-bit platforms.
     */
    using CompactIndex = Index<std::uint32_t>;

    /**
     * @brief Supports input whose length exceeds the 32-bit offset range.
     */
    using WideIndex = Index<std::uint64_t>;

    /**
     * @brief Borrow an indexed token from the owned input.
     * @param offset Byte position in the input.
     * @param size Token length in bytes.
     * @return View over the token.
     */
    template <typename Offset>
    [[nodiscard]] std::string_view View(Offset offset, Offset size) const noexcept {
        return {text_.data() + static_cast<std::size_t>(offset), static_cast<std::size_t>(size)};
    }

    /**
     * @brief Locate a matching entry or the first unoccupied slot in its probe sequence.
     * @param index Table containing at least one unoccupied slot.
     * @param hash Combined hash of the section and key.
     * @param section Section name, possibly empty.
     * @param key Nonempty key name.
     * @return Position of the matching or unoccupied slot.
     */
    template <typename Offset>
    [[nodiscard]] std::size_t FindSlot(
        const Index<Offset>& index,
        std::size_t          hash,
        std::string_view     section,
        std::string_view     key) const noexcept {
        const auto mask     = index.size() - 1;
        auto       position = hash & mask;
        for (;;) {
            const auto& slot = index[position];
            if (slot.key_size_ == 0 ||
                (slot.hash_ == hash && key == View(slot.key_offset_, slot.key_size_) &&
                 section == View(slot.section_offset_, slot.section_size_))) {
                return position;
            }
            position = (position + 1) & mask;
        }
    }

    /**
     * @brief Expand a table and reinsert occupied slots using their cached hashes.
     * @param index Table to grow.
     */
    template <typename Offset>
    static void Grow(Index<Offset>& index) {
        constexpr std::size_t kInitialCapacity = 8;
        Index<Offset>         replacement(index.empty() ? kInitialCapacity : index.size() * 2);
        const auto            mask = replacement.size() - 1;
        for (const auto& slot : index) {
            if (slot.key_size_ != 0) {
                auto position = slot.hash_ & mask;
                while (replacement[position].key_size_ != 0) {
                    position = (position + 1) & mask;
                }
                replacement[position] = slot;
            }
        }
        index.swap(replacement);
    }

    /**
     * @brief Index a key and its value, replacing any earlier value for the same key.
     * @param index Table whose offset width can represent the input.
     * @param count Number of distinct keys already indexed, updated after insertion.
     * @param hash Combined hash of the section and key.
     * @param section Section name as a slice of the input.
     * @param key Nonempty key name as a slice of the input.
     * @param value Possibly empty value as a slice of the input.
     */
    template <typename Offset>
    void Insert(
        Index<Offset>&   index,
        std::size_t&     count,
        std::size_t      hash,
        std::string_view section,
        std::string_view key,
        std::string_view value) {
        if (index.empty()) {
            Grow(index);
        }

        auto* slot = &index[FindSlot(index, hash, section, key)];
        if (slot->key_size_ == 0) {
            // Grow only for new keys. Keep at least one quarter of the slots free.
            if (count == index.size() - index.size() / 4) {
                Grow(index);
                slot = &index[FindSlot(index, hash, section, key)];
            }
            ++count;
            slot->hash_           = hash;
            slot->key_size_       = static_cast<Offset>(key.size());
            slot->key_offset_     = static_cast<Offset>(key.data() - text_.data());
            slot->section_offset_ = static_cast<Offset>(section.data() - text_.data());
            slot->section_size_   = static_cast<Offset>(section.size());
        }
        slot->value_offset_ = static_cast<Offset>(value.data() - text_.data());
        slot->value_size_   = static_cast<Offset>(value.size());
    }

    /**
     * @brief Validate and index each line in source order.
     * @param index Destination table with offsets that fit the input.
     * @return True on success or false on invalid input in an exception-free build.
     * @throws std::invalid_argument For invalid syntax or a null byte with exceptions enabled.
     */
    template <typename Offset>
    bool Parse(Index<Offset>& index) {
        constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
        std::string_view           remaining(text_);
        if (remaining.starts_with(kUtf8Bom)) {
            remaining.remove_prefix(kUtf8Bom.size());
        }

        // A single scan locates the first null byte. Report it in source order with other errors.
        const auto        null = remaining.find('\0');
        const char* const nullByte =
            null == std::string_view::npos ? nullptr : remaining.data() + null;
        auto        section     = remaining.substr(0, 0);
        std::size_t sectionHash = 0;
        std::size_t count       = 0;

        for (std::size_t lineNumber = 1; !remaining.empty(); ++lineNumber) {
            const auto separator = remaining.find('\n');
            const auto raw       = remaining.substr(0, separator);
            remaining.remove_prefix(raw.size() + (separator != std::string_view::npos));
            if (nullByte != nullptr && nullByte < raw.data() + raw.size()) {
                return SyntaxError(lineNumber, "unexpected null byte");
            }

            const auto line = Trim(raw);
            if (line.empty() || line.front() == ';' || line.front() == '#') {
                continue;
            }

            if (line.front() == '[') {
                if (line.size() < 3 || line.back() != ']') {
                    return SyntaxError(lineNumber, "expected [section]");
                }
                section = Trim(line.substr(1, line.size() - 2));
                if (section.empty() || section.find_first_of("[]") != std::string_view::npos) {
                    return SyntaxError(lineNumber, "invalid section name");
                }
                sectionHash = HashSection(section);
                continue;
            }

            // Treat everything after the first equals sign as the value.
            const auto equals = line.find('=');
            if (equals == std::string_view::npos) {
                return SyntaxError(lineNumber, "expected key=value");
            }
            const auto key = Trim(line.substr(0, equals));
            if (key.empty()) {
                return SyntaxError(lineNumber, "empty key");
            }
            Insert(
                index,
                count,
                HashEntry(sectionHash, key),
                section,
                key,
                Trim(line.substr(equals + 1)));
        }
        return true;
    }

    /**
     * @brief Owns the original bytes borrowed by the index and returned values.
     */
    std::string text_;

    /**
     * @brief Uses compact offsets unless the source exceeds their representable range.
     */
    std::variant<CompactIndex, WideIndex> index_;
};

/**
 * @brief Build the index with the smallest offset width that fits the entire input.
 * @param text Complete source buffer transferred to the new configuration.
 * @param current Published configuration, preserved on failure.
 * @return LOADED on success, or INVALID_INPUT for malformed text without exceptions.
 * @throws std::invalid_argument If parsing fails with exceptions enabled.
 */
Ini::LoadStatus Ini::Snapshot::Replace(
    std::string&&                    text,
    std::unique_ptr<const Snapshot>& current) {
    if (text.empty()) {
        current.reset();
        return LoadStatus::LOADED;
    }

    auto snapshot   = std::make_unique<Snapshot>();
    snapshot->text_ = std::move(text);
    if (snapshot->text_.size() > (std::numeric_limits<std::uint32_t>::max)()) {
        snapshot->index_.emplace<WideIndex>();
    }

    // Discard an unfinished index on error and release comment-only input on success.
    return std::visit(
        [&](auto& index) {
            if (!snapshot->Parse(index)) {
                return LoadStatus::INVALID_INPUT;
            }
            if (index.empty()) {
                current.reset();
            } else {
                current = std::move(snapshot);
            }
            return LoadStatus::LOADED;
        },
        snapshot->index_);
}

/**
 * @brief Probe the index using the offset width selected during parsing.
 * @param section Section name, possibly empty.
 * @param key Nonempty key name.
 * @return Borrowed value on a hit, or std::nullopt for a vacant slot.
 */
std::optional<std::string_view> Ini::Snapshot::Get(std::string_view section, std::string_view key)
    const noexcept {
    const auto hash = HashEntry(HashSection(section), key);
    const auto find = [&](const auto& index) -> std::optional<std::string_view> {
        const auto& slot = index[FindSlot(index, hash, section, key)];
        if (slot.key_size_ == 0) {
            return std::nullopt;
        }
        return View(slot.value_offset_, slot.value_size_);
    };

    if (const auto* compact = std::get_if<CompactIndex>(&index_)) {
        return find(*compact);
    }
    return find(std::get<WideIndex>(index_));
}

/**
 * @brief Report support for the portable INI parser.
 * @return Full support with file I/O or partial support for memory-only builds.
 */
SystemSupport Ini::IsCurrentSystemSupported() noexcept {
#if defined(XOS_INI_HAS_FILE_IO)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

/**
 * @brief Construct an empty configuration.
 */
Ini::Ini() noexcept = default;

/**
 * @brief Deep-copy the source and index when a configuration is present.
 * @param other Configuration to copy.
 */
Ini::Ini(const Ini& other)
    : snapshot_(other.snapshot_ ? std::make_unique<Snapshot>(*other.snapshot_) : nullptr) {
}

/**
 * @brief Transfer the published snapshot.
 * @param other Configuration left empty after the move.
 */
Ini::Ini(Ini&& other) noexcept = default;

/**
 * @brief Copy first so a failed allocation leaves the destination intact.
 * @param other Configuration to copy.
 * @return This configuration.
 */
Ini& Ini::operator=(const Ini& other) {
    if (this != &other) {
        Ini copy(other);
        snapshot_.swap(copy.snapshot_);
    }
    return *this;
}

/**
 * @brief Replace the published snapshot with the one owned by another instance.
 * @param other Configuration left empty after the move.
 * @return This configuration.
 */
Ini& Ini::operator=(Ini&& other) noexcept = default;

/**
 * @brief Destroy the snapshot and its owned storage.
 */
Ini::~Ini() = default;

/**
 * @brief Copy the input once and publish its index only after validation.
 * @param text INI input borrowed during the copy.
 * @return LOADED on success or INVALID_INPUT for malformed text without exceptions.
 * @throws std::invalid_argument If the input is malformed and exceptions are enabled.
 */
Ini::LoadStatus Ini::Load(std::string_view text) {
    return Snapshot::Replace(std::string(text), snapshot_);
}

#if defined(XOS_INI_HAS_FILE_IO)
/**
 * @brief Read a local file into the buffer that will back the published index.
 * @param path Local path passed to the native file stream.
 * @return Load outcome, including UNSUPPORTED if the runtime lacks file operations.
 * @throws std::invalid_argument For invalid input with exceptions enabled.
 * @throws std::filesystem::filesystem_error For file errors with exceptions enabled.
 */
Ini::LoadStatus Ini::LoadFile(const std::filesystem::path& path) {
    if (path.native().find(std::filesystem::path::value_type{}) !=
        std::filesystem::path::string_type::npos) {
#if defined(XOS_INI_HAS_EXCEPTIONS)
        throw std::invalid_argument("INI file path contains a null byte");
#else
        return LoadStatus::INVALID_INPUT;
#endif
    }

    errno     = 0;
    auto file = OpenBinaryFile(path);
    if (!file) {
        return FileError(path, errno);
    }

    // Check errors before appending so a failed read never publishes a partial configuration.
    std::array<char, 16 * 1024> buffer;
    std::string                 text;
    for (;;) {
        errno           = 0;
        const auto read = std::fread(buffer.data(), 1, buffer.size(), file.get());
        if (read < buffer.size() && std::ferror(file.get()) != 0) {
            return FileError(path, errno);
        }
        text.append(buffer.data(), read);
        if (read < buffer.size()) {
            break;
        }
    }

    file.reset();
    return Snapshot::Replace(std::move(text), snapshot_);
}
#else
/**
 * @brief Report unavailable file loading without accessing the path or replacing the snapshot.
 * @param path Ignored path on memory-only targets.
 * @return UNSUPPORTED.
 */
#if defined(__cpp_lib_filesystem)
Ini::LoadStatus Ini::LoadFile(const std::filesystem::path& path) {
#else
Ini::LoadStatus Ini::LoadFile(std::string_view path) {
#endif
    (void)path;
    return LoadStatus::UNSUPPORTED;
}
#endif

/**
 * @brief Interpret common INI boolean spellings without locale-dependent case conversion.
 * @param text Complete nonempty value.
 * @return Boolean value, or std::nullopt for unrecognized input.
 */
std::optional<bool> Ini::ParseBoolean(std::string_view text) noexcept {
    if (text == "1" || MatchesWord(text, "true") || MatchesWord(text, "yes") ||
        MatchesWord(text, "on")) {
        return true;
    }
    if (text == "0" || MatchesWord(text, "false") || MatchesWord(text, "no") ||
        MatchesWord(text, "off")) {
        return false;
    }
    return std::nullopt;
}

/**
 * @brief Use floating-point charconv where available for the selected deployment target.
 * @tparam T Destination precision.
 * @param text Nonempty normalized slice from the owned snapshot.
 * @return Finite value after full consumption, or std::nullopt for syntax or range errors.
 */
template <typename T>
std::optional<T> Ini::ParseFloat(std::string_view text) noexcept {
#if !defined(__APPLE__) || !defined(_LIBCPP_VERSION) ||             \
    (defined(_LIBCPP_AVAILABILITY_HAS_FROM_CHARS_FLOATING_POINT) && \
     _LIBCPP_AVAILABILITY_HAS_FROM_CHARS_FLOATING_POINT)
    if constexpr (requires(T& value) { std::from_chars(text.data(), text.data(), value); }) {
        T           number;
        const auto* end    = text.data() + text.size();
        const auto  parsed = std::from_chars(text.data(), end, number);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(number)) {
            return std::nullopt;
        }
        return number;
    } else
#endif
    {
        return ParsePortableFloat<T>(text);
    }
}

template std::optional<float>       Ini::ParseFloat<float>(std::string_view) noexcept;
template std::optional<double>      Ini::ParseFloat<double>(std::string_view) noexcept;
template std::optional<long double> Ini::ParseFloat<long double>(std::string_view) noexcept;

/**
 * @brief Look up a global key using the unnamed section.
 * @param key Exact global key name.
 * @return A borrowed value when present, or std::nullopt.
 */
std::optional<std::string_view> Ini::Get(std::string_view key) const& noexcept {
    return Get({}, key);
}

/**
 * @brief Look up the pair in the current in-memory index.
 * @param section Exact section name, or an empty name for global keys.
 * @param key Exact key name.
 * @return A borrowed value when present, or std::nullopt.
 */
std::optional<std::string_view> Ini::Get(std::string_view section, std::string_view key)
    const& noexcept {
    if (snapshot_ == nullptr || key.empty()) {
        return std::nullopt;
    }
    return snapshot_->Get(section, key);
}

}  // namespace XOS
