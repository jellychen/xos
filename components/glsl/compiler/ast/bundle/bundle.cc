/**
 * @file bundle.cc
 * @brief Implements the versioned, compact GLSL AST wire format.
 */

#include "bundle.h"
#include "fields.h"
#include "topology.h"
#include "../ir-arena.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory_resource>
#include <new>
#include <stdexcept>
#include <unordered_map>

namespace GLSL {

namespace {

namespace Format = AstBundleFormat;

using Bytes     = std::vector<std::byte>;
using Structure = std::pmr::vector<IrTypeLocation>;

/**
 * @brief Stable directory tags. The first ten entries follow IrNodeKind plus one.
 */
enum class Tag : std::uint8_t {
    SYMBOL = 1,
    CONSTANT,
    UNARY,
    BINARY,
    AGGREGATE,
    SELECTION,
    SWITCH,
    LOOP,
    BRANCH,
    METHOD,
    TYPE,
    OWNED_TYPE,
    ARRAY,
    STRUCTURE,
    TYPE_PARAMETERS,
    SPIRV_MODULE,
    SPIRV_DECORATE,
    SPIRV_TYPE,
    CONSTANT_DATA,
};

constexpr std::array<std::byte, 8> kMagic{
    std::byte{0x47},
    std::byte{0x4C},
    std::byte{0x53},
    std::byte{0x4C},
    std::byte{0x41},
    std::byte{0x53},
    std::byte{0x54},
    std::byte{2},
};
static_assert(static_cast<unsigned>(IrNodeKind::METHOD) + 1 == static_cast<unsigned>(Tag::METHOD));

/**
 * @brief Aborts the current unpublished operation with a diagnostic.
 * @param reason Explanation of the invalid input or failed transfer.
 */
[[noreturn]] void Fail(const char* reason) {
    throw std::runtime_error(reason);
}

/**
 * @brief Checks whether a directory record represents a semantic node.
 * @param tag Validated wire tag.
 * @return True for one of the concrete semantic node kinds.
 */
bool IsNode(Tag tag) noexcept {
    return tag >= Tag::SYMBOL && tag <= Tag::METHOD;
}

/**
 * @brief Maps a metadata pointer type to its record family.
 * @tparam T Unqualified metadata type.
 * @return Directory tag associated with this type.
 */
template <typename T>
constexpr Tag ObjectTag() noexcept {
    if constexpr (std::is_same_v<T, IrType>) {
        return Tag::TYPE;
    } else if constexpr (std::is_same_v<T, IrArraySizes>) {
        return Tag::ARRAY;
    } else if constexpr (std::is_same_v<T, Structure>) {
        return Tag::STRUCTURE;
    } else if constexpr (std::is_same_v<T, IrTypeParameters>) {
        return Tag::TYPE_PARAMETERS;
    } else if constexpr (std::is_same_v<T, IrSpirvModule>) {
        return Tag::SPIRV_MODULE;
    } else if constexpr (std::is_same_v<T, IrSpirvDecorate>) {
        return Tag::SPIRV_DECORATE;
    } else {
        static_assert(std::is_same_v<T, IrSpirvType>);
        return Tag::SPIRV_TYPE;
    }
}

/**
 * @brief Computes the IEEE CRC-32 table at compilation time.
 * @return Table for one-byte updates of the file checksum.
 */
constexpr auto ChecksumTable() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        auto value = i;
        for (unsigned bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ ((value & 1) != 0 ? 0xEDB88320u : 0u);
        }
        table[i] = value;
    }
    return table;
}

/**
 * @brief Computes the checksum over all bytes before the footer.
 * @param data Beginning of the archive.
 * @param size Byte count to checksum.
 * @return IEEE CRC-32.
 */
std::uint32_t Checksum(const std::byte* data, std::size_t size) noexcept {
    static constexpr auto table = ChecksumTable();
    std::uint32_t         crc   = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ std::to_integer<unsigned>(data[i])) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

/**
 * @brief Appends the shortest unsigned base-128 integer representation.
 * @param bytes Destination byte stream.
 * @param value Unsigned integer to encode.
 */
void PutNumber(Bytes& bytes, std::uint64_t value) {
    while (value >= 0x80) {
        bytes.push_back(static_cast<std::byte>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    bytes.push_back(static_cast<std::byte>(value));
}

/**
 * @brief Defines the maximum ordinal of enums stored by version one.
 * @tparam T Enum found in the ordered field schema.
 * @return Largest representable ordinal for the enumerated type.
 */
template <typename T>
constexpr auto EnumLimit() {
    if constexpr (std::is_same_v<T, IrBasicType>) {
        return T::EbtNumTypes;
    } else if constexpr (std::is_same_v<T, IrStorageQualifier>) {
        return T::EvqLast;
    } else if constexpr (std::is_same_v<T, IrBuiltInVariable>) {
        return T::EbvLast;
    } else if constexpr (std::is_same_v<T, IrPrecisionQualifier>) {
        return T::EpqHigh;
    } else if constexpr (std::is_same_v<T, IrSamplerDim>) {
        return T::EsdNumDims;
    } else if constexpr (std::is_same_v<T, IrLayoutMatrix>) {
        return T::ElmCount;
    } else if constexpr (std::is_same_v<T, IrLayoutPacking>) {
        return T::ElpCount;
    } else if constexpr (std::is_same_v<T, IrLayoutFormat>) {
        return T::ElfCount;
    } else if constexpr (std::is_same_v<T, IrLayoutStencil>) {
        return T::ElsCount;
    } else if constexpr (std::is_same_v<T, IrFragmentDepth>) {
        return T::UNCHANGED;
    } else if constexpr (std::is_same_v<T, IrOperatorKind>) {
        return T::EOpHitObjectIsLSSHitNV;
    } else if constexpr (std::is_same_v<T, IrSyntaxKind>) {
        return T::IMPLICIT_CONSTRUCTOR;
    } else if constexpr (std::is_same_v<T, IrLinkType>) {
        return T::ELinkExport;
    } else {
        static_assert(std::is_same_v<T, IrShaderStage>);
        return T::EShLangCount;
    }
}

/**
 * @brief Key of a metadata object or constant slice in the outgoing graph.
 */
struct RecordKey {
    const void* address_;
    Tag         tag_;
    std::size_t size_ = 0;

    /**
     * @brief Compares record identity, including the extent of borrowed constant ranges.
     * @param other Candidate identity.
     * @return True when both keys identify exactly the same wire record.
     */
    bool operator==(const RecordKey& other) const noexcept {
        return address_ == other.address_ && tag_ == other.tag_ && size_ == other.size_;
    }
};

/**
 * @brief Distributes aligned pointers and record tags in the identity index.
 */
struct RecordHash {
    /**
     * @brief Hashes a borrowed identity.
     * @param key Record identity including a range length when applicable.
     * @return Hash used while collecting the graph.
     */
    std::size_t operator()(RecordKey key) const noexcept {
        const auto address = reinterpret_cast<std::uintptr_t>(key.address_);
        return (address ^ (address >> 4)) + key.size_ * 31 + static_cast<unsigned>(key.tag_);
    }
};

/**
 * @brief A collected record and its auxiliary directory value.
 */
struct Record {
    RecordKey   key_;
    std::size_t extra_ = 0;
};

/**
 * @brief Collects graph records while writing their payloads, then prefixes the directory.
 */
class Writer final {
public:

    static constexpr bool kReading = false;

    /**
     * @brief Builds a deterministic bundle without recursing through graph pointers.
     * @param root Semantic root, assigned record ID one.
     * @return Complete versioned binary buffer.
     */
    Bytes Run(const IrNode& root) {
        if (root.GetKind() == IrNodeKind::CHILD_OCCURRENCE) {
            Fail("AST bundle root must be a semantic node");
        }
        NodeId(&root);

        for (std::size_t i = 0; i < records_.size(); ++i) {
            const auto record = records_[i];
            const auto key    = record.key_;
            if (IsNode(key.tag_)) {
                const auto& node = *static_cast<const IrNode*>(key.address_);
                if (node.IsTyped()) {
                    const auto id           = ObjectId(&static_cast<const IrTyped&>(node).type_);
                    records_[id - 1].extra_ = i + 1;
                }
                if (const auto* constant = node.As<IrConstantUnion>(); constant != nullptr) {
                    records_[i].extra_ = ConstantId(constant->const_array_);
                }
                Format::Node(*this, node);
            } else {
                Metadata(key);
            }
        }

        Bytes prefix(kMagic.begin(), kMagic.end());
        PutNumber(prefix, strings_.size());
        for (const auto string : strings_) {
            PutNumber(prefix, string.size());
            const auto* first = reinterpret_cast<const std::byte*>(string.data());
            if (!string.empty()) {
                prefix.insert(prefix.end(), first, first + string.size());
            }
        }
        PutNumber(prefix, records_.size());
        for (const auto& record : records_) {
            const auto tag = record.key_.tag_ == Tag::TYPE && record.extra_ != 0 ? Tag::OWNED_TYPE
                                                                                 : record.key_.tag_;
            prefix.push_back(static_cast<std::byte>(tag));
            if (tag == Tag::OWNED_TYPE || tag == Tag::CONSTANT) {
                PutNumber(prefix, record.extra_);
            } else if (tag == Tag::CONSTANT_DATA) {
                PutNumber(prefix, record.key_.size_);
            }
        }

        payload_.insert(payload_.begin(), prefix.begin(), prefix.end());
        const auto crc = Checksum(payload_.data(), payload_.size());
        for (unsigned shift = 0; shift < 32; shift += 8) {
            payload_.push_back(static_cast<std::byte>((crc >> shift) & 0xFF));
        }
        return std::move(payload_);
    }

    /**
     * @brief Writes an unsigned varint to the record payload.
     * @param value Integer or field mask.
     */
    void Number(std::uint64_t value) {
        PutNumber(payload_, value);
    }

    /**
     * @brief Writes scalar values and interned references.
     * @param value Value of a field or container element.
     */
    template <typename T>
    void Value(const T& value) {
        using V = std::decay_t<T>;
        if constexpr (std::is_enum_v<V>) {
            if (static_cast<std::uint64_t>(value) > static_cast<std::uint64_t>(EnumLimit<V>())) {
                Fail("AST bundle contains an unsupported enum value");
            }
            Number(static_cast<std::uint64_t>(value));
        } else if constexpr (std::is_integral_v<V> && std::is_signed_v<V>) {
            Number(
                value < 0 ? (static_cast<std::uint64_t>(-(value + 1)) << 1) | 1
                          : static_cast<std::uint64_t>(value) << 1);
        } else if constexpr (std::is_integral_v<V>) {
            Number(value);
        } else if constexpr (std::is_same_v<V, double>) {
            static_assert(
                sizeof(double) == sizeof(std::uint64_t) && std::numeric_limits<double>::is_iec559);
            std::uint64_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            for (unsigned shift = 0; shift < 64; shift += 8) {
                payload_.push_back(static_cast<std::byte>((bits >> shift) & 0xFF));
            }
        } else if constexpr (
            std::is_same_v<V, std::string> || std::is_same_v<V, std::string_view>) {
            Number(value.empty() ? 0 : StringId(value));
        } else if constexpr (
            std::is_same_v<V, const char*> || std::is_same_v<V, const std::string*> ||
            std::is_same_v<V, std::string*>) {
            if constexpr (std::is_same_v<V, const char*>) {
                Number(value == nullptr ? 0 : StringId(value));
            } else {
                Number(value == nullptr ? 0 : StringId(*value));
            }
        } else {
            Number(ObjectId(value));
        }
    }

    /**
     * @brief Writes an ordered range with its element count.
     * @param entries Range to encode.
     * @param item Element encoder.
     */
    template <typename T, typename F>
    void Sequence(const T& entries, F item) {
        Number(entries.size());
        for (const auto& value : entries) {
            item(value);
        }
    }

    /**
     * @brief Writes a range of scalar values or graph references.
     * @param entries Ordered values.
     */
    template <typename T>
    void Sequence(const T& entries) {
        Sequence(entries, [&](const auto& value) { Value(value); });
    }

    /**
     * @brief Writes a sorted distinct set in iteration order.
     * @param entries Set of requirements.
     */
    template <typename T>
    void Set(const T& entries) {
        Sequence(entries);
    }

    /**
     * @brief Writes a map of integers to operand sequences.
     * @param entries Ordered operand map.
     */
    template <typename T>
    void Operands(const T& entries) {
        Sequence(entries, [&](const auto& entry) {
            Value(entry.first);
            Sequence(entry.second);
        });
    }

    /**
     * @brief Writes ordered pragma name/value pairs, preserving an absent map.
     * @param entries Optional pragma map.
     */
    template <typename T>
    void Pragmas(const T& entries) {
        Number(entries ? entries->size() + 1 : 0);
        if (entries) {
            for (const auto& [name, value] : *entries) {
                Value(name);
                Value(value);
            }
        }
    }

    /**
     * @brief Encodes a tuple of booleans in low-to-high bit order.
     * @param flags Values to pack.
     */
    template <typename... T>
    void Flags(T... flags) {
        std::uint64_t bits  = 0;
        unsigned      index = 0;
        ((bits |= static_cast<std::uint64_t>(flags) << index++), ...);
        Number(bits);
    }

    /**
     * @brief Writes the tag and value of a scalar constant or SPIR-V operand.
     * @param value Variant payload.
     */
    template <typename T>
    void Variant(const T& value) {
        Number(value.index());
        std::visit([&](const auto& item) { Value(item); }, value);
    }

    /**
     * @brief Writes a reference to the flattened constant data.
     * @param values Shared or borrowed component range.
     */
    void ConstantArray(const IrConstantArray& values) {
        Number(ConstantId(values));
    }

    /**
     * @brief Retains physical ownership edges, occurrence edges and empty sequence slots.
     * @param node Parent whose edge list is encoded.
     */
    void Children(const IrNode& node) {
        std::size_t count = 0;
        for (auto* entry = node.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
            ++count;
        }
        Number(count);
        for (auto* entry = node.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
            const bool occurrence = entry->GetKind() == IrNodeKind::CHILD_OCCURRENCE;
            const auto role       = static_cast<unsigned>(entry->GetRole());
            Number((role << 1) | static_cast<unsigned>(occurrence));
            Number(NodeId(entry->GetTarget()));
            if (occurrence) {
                Format::Position(*this, *entry);
            }
        }
    }

private:

    /**
     * @brief Interns non-owning text by content, including named empty strings.
     * @param text Text borrowed from the input graph for the duration of encoding.
     * @return One-based string ID.
     */
    std::size_t StringId(std::string_view text) {
        const auto [it, inserted] = string_ids_.try_emplace(text, strings_.size() + 1);
        if (inserted) {
            strings_.push_back(text);
        }
        return it->second;
    }

    /**
     * @brief Interns an object or constant slice and queues newly encountered payloads.
     * @param key Object identity.
     * @return One-based record ID.
     */
    std::size_t Register(RecordKey key) {
        const auto [it, inserted] = record_ids_.try_emplace(key, records_.size() + 1);
        if (inserted) {
            records_.push_back({key});
        }
        return it->second;
    }

    /**
     * @brief Encodes the identity of a referenced semantic node.
     * @param node Null or a canonical semantic node.
     * @return Record ID, with zero reserved for null.
     */
    std::size_t NodeId(const IrNode* node) {
        if (node == nullptr) {
            return 0;
        }
        if (node->GetKind() >= IrNodeKind::CHILD_OCCURRENCE) {
            Fail("AST bundle contains an invalid semantic node reference");
        }
        return Register({node, static_cast<Tag>(static_cast<unsigned>(node->GetKind()) + 1)});
    }

    /**
     * @brief Encodes a reference without copying its pointed-to payload.
     * @param object Node or metadata pointer.
     * @return Its graph ID, or zero for a null pointer.
     */
    template <typename T>
    std::size_t ObjectId(const T* object) {
        if constexpr (std::is_base_of_v<IrNode, T>) {
            return NodeId(object);
        } else {
            return object == nullptr ? 0 : Register({object, ObjectTag<T>()});
        }
    }

    /**
     * @brief Uses component addresses to preserve shared constant data.
     * @param values Original flattened array.
     * @return Record ID, or zero for an unallocated handle.
     */
    std::size_t ConstantId(const IrConstantArray& values) {
        if (values.IsUnallocated()) {
            return 0;
        }
        return Register(
            {values.Size() == 0 ? nullptr : &values[0], Tag::CONSTANT_DATA, values.Size()});
    }

    /**
     * @brief Writes the next queued non-node object.
     * @param key Record kind and stable source address.
     */
    void Metadata(RecordKey key) {
        switch (key.tag_) {
        case Tag::TYPE: Format::Type(*this, *static_cast<const IrType*>(key.address_)); break;
        case Tag::ARRAY:
            Format::Array(*this, *static_cast<const IrArraySizes*>(key.address_));
            break;
        case Tag::STRUCTURE:
            Format::Structure(*this, *static_cast<const Structure*>(key.address_));
            break;
        case Tag::SPIRV_MODULE:
            Format::Module(*this, *static_cast<const IrSpirvModule*>(key.address_));
            break;
        case Tag::SPIRV_DECORATE:
            Format::Decorate(*this, *static_cast<const IrSpirvDecorate*>(key.address_));
            break;
        case Tag::SPIRV_TYPE:
            Format::SpirvType(*this, *static_cast<const IrSpirvType*>(key.address_));
            break;
        case Tag::TYPE_PARAMETERS: {
            using P = IrTypeParameters;
            Format::Fields(
                *this,
                *static_cast<const P*>(key.address_),
                &P::basic_type_,
                &P::array_sizes_,
                &P::spirv_type_);
            break;
        }
        case Tag::CONSTANT_DATA: {
            const auto* values = static_cast<const IrConstant*>(key.address_);
            for (std::size_t i = 0; i < key.size_; ++i) {
                Variant(values[i].GetValue());
            }
            break;
        }
        default: Fail("AST bundle contains an unsupported object");
        }
    }

    alignas(std::max_align_t) std::byte scratch_bytes_[4096];
    std::pmr::monotonic_buffer_resource scratch_{scratch_bytes_, sizeof(scratch_bytes_)};
    std::pmr::unordered_map<RecordKey, std::size_t, RecordHash> record_ids_{&scratch_};
    std::pmr::vector<Record>                                    records_{&scratch_};
    std::pmr::unordered_map<std::string_view, std::size_t>      string_ids_{&scratch_};
    std::pmr::vector<std::string_view>                          strings_{&scratch_};
    Bytes                                                       payload_;
};

/**
 * @brief Decodes wire records into detached arena objects before publishing the root.
 */
class Reader final {
public:

    static constexpr bool kReading = true;

    /**
     * @brief Borrows input after the caller verifies its magic and checksum.
     * @param first First byte after the version header.
     * @param last End of the payload, excluding the checksum.
     * @param arena Unpublished owner for the loaded objects.
     */
    Reader(const std::byte* first, const std::byte* last, IrArena& arena)
        : next_(first), end_(last), arena_(arena) {
    }

    /**
     * @brief Allocates graph identities before resolving and validating payload references.
     * @return Semantic root owned by arena_.
     */
    const IrNode* Run() {
        ReadStrings();
        ReadDirectory();
        AllocateRecords();

        std::pmr::vector<IrNode*> nodes(&scratch_);
        for (const auto& entry : directory_) {
            if (IsNode(entry.tag_)) {
                auto* node = static_cast<IrNode*>(entry.object_);
                Format::Node(*this, *node);
                nodes.push_back(node);
            } else {
                Metadata(entry);
            }
        }

        auto* root = static_cast<const IrNode*>(directory_.front().object_);
        if (next_ != end_) {
            Fail("Unexpected data following AST bundle records");
        }
        if (!AstBundleTopology::Finish(nodes, &scratch_)) {
            Fail("AST bundle contains a cycle in its child edges");
        }
        return root;
    }

    /**
     * @brief Reads one canonical unsigned varint with overflow checking.
     * @return Decoded unsigned value.
     */
    std::uint64_t Number() {
        std::uint64_t value = 0;
        for (unsigned shift = 0; shift < 64; shift += 7) {
            const auto byte = Byte();
            if (shift == 63 && byte > 1) {
                Fail("AST bundle integer exceeds 64 bits");
            }
            value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
            if ((byte & 0x80) == 0) {
                if (shift != 0 && byte == 0) {
                    Fail("AST bundle contains a noncanonical integer");
                }
                return value;
            }
        }
        Fail("Invalid AST bundle integer");
    }

    /**
     * @brief Reads a presence mask and rejects bits outside the declared schema.
     * @param width Number of valid bits.
     * @return Validated mask.
     */
    std::uint64_t Mask(std::size_t width) {
        const auto value = Number();
        if ((value >> width) != 0) {
            Fail("Unexpected AST bundle field bits");
        }
        return value;
    }

    /**
     * @brief Decodes one scalar, string or typed graph reference.
     * @param value Destination populated from the stream.
     */
    template <typename T>
    void Value(T& value) {
        using V = std::decay_t<T>;
        if constexpr (std::is_enum_v<V>) {
            value = static_cast<V>(Bounded(static_cast<std::uint64_t>(EnumLimit<V>())));
        } else if constexpr (std::is_integral_v<V> && std::is_signed_v<V>) {
            const auto bits      = Number();
            const auto magnitude = bits >> 1;
            if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<V>::max())) {
                Fail("AST bundle integer exceeds field range");
            }
            value = (bits & 1) == 0 ? static_cast<V>(magnitude)
                                    : static_cast<V>(-1 - static_cast<V>(magnitude));
        } else if constexpr (std::is_integral_v<V>) {
            value = static_cast<V>(Bounded(std::numeric_limits<V>::max()));
        } else if constexpr (std::is_same_v<V, double>) {
            std::uint64_t bits = 0;
            for (unsigned shift = 0; shift < 64; shift += 8) {
                bits |= static_cast<std::uint64_t>(Byte()) << shift;
            }
            std::memcpy(&value, &bits, sizeof(value));
        } else if constexpr (
            std::is_same_v<V, std::string> || std::is_same_v<V, std::string_view>) {
            const auto* text = ReadString();
            value            = text == nullptr ? std::string_view{} : std::string_view(*text);
        } else if constexpr (std::is_same_v<V, const char*>) {
            const auto* text = ReadString();
            if (text != nullptr && text->find('\0') != std::string::npos) {
                Fail("AST bundle semantic name contains an embedded NUL");
            }
            value = text == nullptr ? nullptr : text->c_str();
        } else if constexpr (
            std::is_same_v<V, const std::string*> || std::is_same_v<V, std::string*>) {
            value = ReadString();
        } else {
            value = ReadObject<std::remove_pointer_t<V>>();
        }
    }

    /**
     * @brief Decodes an ordered container after bounding its size by the remaining bytes.
     * @param entries Destination range.
     * @param item Element decoder.
     */
    template <typename T, typename F>
    void Sequence(T& entries, F item) {
        entries.resize(Count());
        for (auto& value : entries) {
            item(value);
        }
    }

    /**
     * @brief Decodes ordered scalars or references.
     * @param entries Destination range.
     */
    template <typename T>
    void Sequence(T& entries) {
        Sequence(entries, [&](auto& value) { Value(value); });
    }

    /**
     * @brief Decodes and validates unique requirement entries.
     * @param entries Destination set.
     */
    template <typename T>
    void Set(T& entries) {
        const auto count = Count();
        for (std::size_t i = 0; i < count; ++i) {
            typename T::value_type value{};
            Value(value);
            if (!entries.insert(value).second) {
                Fail("AST bundle contains a duplicate requirement");
            }
        }
    }

    /**
     * @brief Decodes an operand map and rejects duplicate keys.
     * @param entries Destination map with arena-backed operand vectors.
     */
    template <typename T>
    void Operands(T& entries) {
        const auto count = Count();
        for (std::size_t i = 0; i < count; ++i) {
            int key;
            Value(key);
            const auto [it, inserted] = entries.try_emplace(key);
            if (!inserted) {
                Fail("AST bundle contains a duplicate operand key");
            }
            Sequence(it->second);
        }
    }

    /**
     * @brief Decodes an optional pragma table.
     * @param entries Destination optional map.
     */
    template <typename T>
    void Pragmas(T& entries) {
        const auto encoded = Number();
        if (encoded == 0) {
            return;
        }
        const auto count = encoded - 1;
        if (count > Remaining() / 2) {
            Fail("Invalid AST bundle pragma count");
        }
        entries.emplace();
        for (std::uint64_t i = 0; i < count; ++i) {
            std::string name;
            std::string value;
            Value(name);
            Value(value);
            if (!entries->try_emplace(std::move(name), std::move(value)).second) {
                Fail("AST bundle contains a duplicate pragma");
            }
        }
    }

    /**
     * @brief Reads packed booleans in field order.
     * @param flags Destinations for the flags.
     */
    template <typename... T>
    void Flags(T&... flags) {
        const auto bits  = Mask(sizeof...(flags));
        unsigned   index = 0;
        ((flags = ((bits >> index++) & 1) != 0), ...);
    }

    /**
     * @brief Reads a checked variant tag and its value.
     * @param value Output constant or SPIR-V operand.
     */
    template <typename T>
    void Variant(T& value) {
        ReadVariant(value, Bounded(std::variant_size_v<T> - 1));
    }

    /**
     * @brief Rebinds a symbol's flattened constant array to its loaded record.
     * @param values Destination constant handle.
     */
    void ConstantArray(IrConstantArray& values) {
        values = ConstantRef(Number());
    }

    /**
     * @brief Restores physical edge entries while preserving their shared semantic targets.
     * @param node Detached semantic parent.
     */
    void Children(IrNode& node) {
        const auto count = Count(2);
        for (std::size_t i = 0; i < count; ++i) {
            const auto bits  = Bounded(static_cast<unsigned>(IrChildRole::OBJECT) * 2 + 1);
            const auto role  = static_cast<IrChildRole>(bits >> 1);
            auto*      child = ReadObject<IrNode>();
            if ((bits & 1) != 0) {
                child = arena_.Make<IrChildOccurrence>(child);
                Format::Position(*this, *child);
            }
            if (child == nullptr || !AstBundleTopology::Append(node, *child, role)) {
                Fail("Invalid AST bundle child edge or owner");
            }
        }
    }

private:

    /**
     * @brief Stores the checked wire tag, auxiliary directory field and arena address.
     */
    struct Entry {
        Tag         tag_;
        std::size_t extra_;
        void*       object_ = nullptr;
    };

    /**
     * @brief Checks a wire number against the exact bound of its encoding.
     * @param max Maximum accepted value.
     * @return Validated unsigned value.
     */
    std::uint64_t Bounded(std::uint64_t max) {
        const auto value = Number();
        if (value > max) {
            Fail("AST bundle value exceeds its field range");
        }
        return value;
    }

    /**
     * @return Number of input bytes that have not been consumed.
     */
    std::size_t Remaining() const noexcept {
        return static_cast<std::size_t>(end_ - next_);
    }

    /**
     * @brief Consumes one byte or rejects a truncated field.
     * @return Byte in the range zero through 255.
     */
    unsigned Byte() {
        if (next_ == end_) {
            Fail("Truncated AST bundle");
        }
        return std::to_integer<unsigned>(*next_++);
    }

    /**
     * @brief Ensures a count fits in both the host size and the remaining wire stream.
     * @param minimum Minimum byte count per entry.
     * @return Count for allocating or iterating the next range.
     */
    std::size_t Count(std::size_t minimum = 1) {
        const auto count = Number();
        if (count > Remaining() / minimum) {
            Fail("AST bundle record count exceeds the remaining bytes");
        }
        return static_cast<std::size_t>(count);
    }

    /**
     * @brief Copies each interned string once so all references survive caller buffer release.
     */
    void ReadStrings() {
        const auto count = Count();
        strings_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto size = Count();
            strings_.push_back(
                arena_.Make<std::string>(reinterpret_cast<const char*>(next_), size));
            next_ += size;
        }
    }

    /**
     * @brief Reads a reference into the validated string table.
     * @return Stable string address or null.
     */
    std::string* ReadString() {
        const auto id = Bounded(strings_.size());
        return id == 0 ? nullptr : strings_[static_cast<std::size_t>(id - 1)];
    }

    /**
     * @brief Reads all record tags and auxiliary fields before allocating graph payloads.
     */
    void ReadDirectory() {
        const auto count = Count();
        if (count == 0) {
            Fail("AST bundle has no root record");
        }
        directory_.reserve(count);
        std::size_t minimum_payload = 0;
        const auto  add_bytes       = [&](std::size_t size) {
            if (size > Remaining() || minimum_payload > Remaining() - size) {
                Fail("AST bundle directory claims more payload than the input contains");
            }
            minimum_payload += size;
        };
        for (std::size_t i = 0; i < count; ++i) {
            const auto tag = static_cast<Tag>(Byte());
            if (tag < Tag::SYMBOL || tag > Tag::CONSTANT_DATA) {
                Fail("Unknown AST bundle record kind");
            }
            std::size_t extra = 0;
            if (tag == Tag::OWNED_TYPE || tag == Tag::CONSTANT) {
                extra = static_cast<std::size_t>(Bounded(count));
            } else if (tag == Tag::CONSTANT_DATA) {
                extra = Count(2);
            }
            directory_.push_back({tag, extra});
            add_bytes(tag == Tag::CONSTANT_DATA ? extra * 2 : IsNode(tag) ? 4 : 1);
        }
        add_bytes(0);
        if (!IsNode(directory_.front().tag_)) {
            Fail("AST bundle root record is not a semantic node");
        }
    }

    /**
     * @brief Allocates every identity and resolves owners of embedded IrType objects.
     */
    void AllocateRecords() {
        for (auto& entry : directory_) {
            auto* resource = arena_.Resource();
            switch (entry.tag_) {
            case Tag::TYPE:            entry.object_ = arena_.Make<IrType>(); break;
            case Tag::ARRAY:           entry.object_ = arena_.Make<IrArraySizes>(resource); break;
            case Tag::STRUCTURE:       entry.object_ = arena_.Make<Structure>(resource); break;
            case Tag::TYPE_PARAMETERS: entry.object_ = arena_.Make<IrTypeParameters>(); break;
            case Tag::SPIRV_MODULE:    entry.object_ = arena_.Make<IrSpirvModule>(resource); break;
            case Tag::SPIRV_DECORATE:  entry.object_ = arena_.Make<IrSpirvDecorate>(resource); break;
            case Tag::SPIRV_TYPE:      entry.object_ = arena_.Make<IrSpirvType>(resource); break;
            case Tag::CONSTANT_DATA:   {
                auto* values =
                    arena_.ArrayStorage<IrConstant>(std::max(entry.extra_, std::size_t{1}));
                std::uninitialized_value_construct_n(values, entry.extra_);
                entry.object_ = values;
                break;
            }
            default: break;
            }
        }

        for (auto& entry : directory_) {
            if (IsNode(entry.tag_)) {
                entry.object_ = NewNode(entry);
            }
        }

        std::pmr::vector<bool> owned(directory_.size(), false, &scratch_);
        for (auto& entry : directory_) {
            if (entry.tag_ == Tag::OWNED_TYPE) {
                if (entry.extra_ == 0 || owned[entry.extra_ - 1]) {
                    Fail("Invalid AST bundle embedded type owner");
                }
                auto* owner = Object<IrTyped>(entry.extra_);
                // The type record uses IrType defaults, including for operators born as float.
                owner->type_            = IrType{};
                owned[entry.extra_ - 1] = true;
                entry.object_           = &owner->type_;
            }
        }
        for (std::size_t i = 0; i < directory_.size(); ++i) {
            const auto& entry = directory_[i];
            if (IsNode(entry.tag_) &&
                static_cast<const IrNode*>(entry.object_)->IsTyped() != owned[i]) {
                Fail("AST bundle node is missing its embedded type");
            }
        }
    }

    /**
     * @brief Constructs one semantic node, prebinding immutable constant-array handles.
     * @param entry Checked node directory entry.
     * @return Detached arena-owned node.
     */
    IrNode* NewNode(const Entry& entry) {
        switch (entry.tag_) {
        case Tag::SYMBOL:    return arena_.Make<IrSymbol>();
        case Tag::CONSTANT:  return arena_.MakeConstant(IrType{}, ConstantRef(entry.extra_));
        case Tag::UNARY:     return arena_.Make<IrUnary>();
        case Tag::BINARY:    return arena_.Make<IrBinary>();
        case Tag::AGGREGATE: return arena_.Make<IrAggregate>();
        case Tag::SELECTION: return arena_.Make<IrSelection>();
        case Tag::SWITCH:    return arena_.Make<IrSwitch>();
        case Tag::LOOP:      return arena_.Make<IrLoop>();
        case Tag::BRANCH:    return arena_.Make<IrBranch>();
        case Tag::METHOD:    return arena_.Make<IrMethod>();
        default:             Fail("Invalid AST bundle node kind");
        }
    }

    /**
     * @brief Looks up a graph ID and checks the requested referenced type before casting.
     * @tparam T Expected AST node or metadata type, optionally const.
     * @param id Wire record ID.
     * @return Null or a stable object of the requested type.
     */
    template <typename T>
    T* Object(std::uint64_t id) const {
        using V = std::remove_const_t<T>;
        if (id == 0) {
            return nullptr;
        }
        if (id > directory_.size()) {
            Fail("AST bundle reference is outside the record table");
        }

        const auto& entry = directory_[static_cast<std::size_t>(id - 1)];
        if constexpr (std::is_base_of_v<IrNode, V>) {
            if (IsNode(entry.tag_)) {
                auto* node = static_cast<IrNode*>(entry.object_);
                if constexpr (std::is_same_v<V, IrNode>) {
                    return node;
                } else if constexpr (std::is_same_v<V, IrTyped>) {
                    if (node->IsTyped()) {
                        return static_cast<IrTyped*>(node);
                    }
                } else if (auto* typed = node->As<V>(); typed != nullptr) {
                    return typed;
                }
            }
        } else {
            if (entry.tag_ == ObjectTag<V>() ||
                (std::is_same_v<V, IrType> && entry.tag_ == Tag::OWNED_TYPE)) {
                return static_cast<T*>(entry.object_);
            }
        }
        Fail("AST bundle reference has an incompatible record kind");
    }

    /**
     * @brief Deserializes a checked reference to an object of the given type.
     * @tparam T Expected type.
     * @return Resolved pointer, which may be null.
     */
    template <typename T>
    T* ReadObject() {
        return Object<T>(Number());
    }

    /**
     * @brief Resolves one constant data record, preserving allocated empty ranges.
     * @param id Record ID or zero for an unallocated handle.
     * @return Reference-count-free range in the loaded arena.
     */
    IrConstantArray ConstantRef(std::uint64_t id) const {
        if (id == 0) {
            return {};
        }
        if (id > directory_.size() ||
            directory_[static_cast<std::size_t>(id - 1)].tag_ != Tag::CONSTANT_DATA) {
            Fail("Invalid AST bundle constant array reference");
        }
        const auto& entry = directory_[static_cast<std::size_t>(id - 1)];
        return IrConstantArray(static_cast<IrConstant*>(entry.object_), entry.extra_);
    }

    /**
     * @brief Dispatches to the decoded variant alternative.
     * @tparam I Candidate alternative index.
     * @param output Destination variant.
     * @param tag Previously validated variant index.
     */
    template <std::size_t I = 0, typename T>
    void ReadVariant(T& output, std::uint64_t tag) {
        if (tag == I) {
            auto& item = output.template emplace<I>();
            Value(item);
        } else if constexpr (I + 1 < std::variant_size_v<T>) {
            ReadVariant<I + 1>(output, tag);
        }
    }

    /**
     * @brief Populates an arena-owned metadata record.
     * @param entry Directory slot identifying the allocated target.
     */
    void Metadata(const Entry& entry) {
        switch (entry.tag_) {
        case Tag::TYPE:
        case Tag::OWNED_TYPE: Format::Type(*this, *static_cast<IrType*>(entry.object_)); break;
        case Tag::ARRAY:      Format::Array(*this, *static_cast<IrArraySizes*>(entry.object_)); break;
        case Tag::STRUCTURE:
            Format::Structure(*this, *static_cast<Structure*>(entry.object_));
            break;
        case Tag::SPIRV_MODULE:
            Format::Module(*this, *static_cast<IrSpirvModule*>(entry.object_));
            break;
        case Tag::SPIRV_DECORATE:
            Format::Decorate(*this, *static_cast<IrSpirvDecorate*>(entry.object_));
            break;
        case Tag::SPIRV_TYPE:
            Format::SpirvType(*this, *static_cast<IrSpirvType*>(entry.object_));
            break;
        case Tag::TYPE_PARAMETERS: {
            using P = IrTypeParameters;
            Format::Fields(
                *this,
                *static_cast<P*>(entry.object_),
                &P::basic_type_,
                &P::array_sizes_,
                &P::spirv_type_);
            break;
        }
        case Tag::CONSTANT_DATA: {
            auto* values = static_cast<IrConstant*>(entry.object_);
            for (std::size_t i = 0; i < entry.extra_; ++i) {
                IrConstantValue item;
                Variant(item);
                values[i] = std::visit([](auto value) { return IrConstant(value); }, item);
            }
            break;
        }
        default: Fail("Invalid AST bundle metadata");
        }
    }

    const std::byte* next_;
    const std::byte* end_;
    IrArena&         arena_;
    alignas(std::max_align_t) std::byte scratch_bytes_[4096];
    std::pmr::monotonic_buffer_resource scratch_{scratch_bytes_, sizeof(scratch_bytes_)};
    std::pmr::vector<Entry>             directory_{&scratch_};
    std::pmr::vector<std::string*>      strings_{&scratch_};
};

/**
 * @brief Checks a complete buffer's version and checksum before interpreting its contents.
 * @param data Beginning of input bytes.
 * @param size Length of the input.
 */
void CheckHeader(const std::byte* data, std::size_t size) {
    if (data == nullptr || size < kMagic.size() + 4 ||
        !std::equal(kMagic.begin(), kMagic.end() - 1, data)) {
        Fail("Invalid AST bundle header");
    }
    const auto version = data[kMagic.size() - 1];
    if (version != std::byte{1} && version != kMagic.back()) {
        Fail("Unsupported AST bundle version");
    }
    std::uint32_t saved = 0;
    for (unsigned i = 0; i < 4; ++i) {
        saved |= std::to_integer<std::uint32_t>(data[size - 4 + i]) << (i * 8);
    }
    if (Checksum(data, size - 4) != saved) {
        Fail("AST bundle checksum mismatch");
    }
}

}

/**
 * @brief Starts with no loaded graph.
 */
AstBundle::AstBundle() noexcept = default;

/**
 * @brief Releases the active graph's arena.
 */
AstBundle::~AstBundle() = default;

/**
 * @brief Replaces the caller's buffer only after a complete successful encode.
 * @param root Semantic root to save.
 * @param buffer Destination for the resulting bytes.
 * @param error Optional failure detail.
 * @return True on success.
 */
bool AstBundle::Serialize(const IrNode& root, Bytes& buffer, std::string* error) {
    try {
        buffer = Writer{}.Run(root);
        if (error != nullptr) {
            error->clear();
        }
        return true;
    } catch (const std::exception& failure) {
        if (error != nullptr) {
            *error = failure.what();
        }
        return false;
    }
}

/**
 * @brief Publishes a new graph only after decoding and structural validation succeed.
 * @param data Pointer to the input bytes.
 * @param size Complete bundle size.
 * @param error Optional failure detail.
 * @return Loaded root, or null with the previous graph retained.
 */
const IrNode* AstBundle::Load(const std::byte* data, std::size_t size, std::string* error) {
    try {
        CheckHeader(data, size);
        auto        arena = std::make_unique<IrArena>();
        const auto* root  = Reader(data + kMagic.size(), data + size - 4, *arena).Run();
        arena_            = std::move(arena);
        root_             = root;
        if (error != nullptr) {
            error->clear();
        }
        return root_;
    } catch (const std::exception& failure) {
        if (error != nullptr) {
            *error = failure.what();
        }
        return nullptr;
    }
}

}
