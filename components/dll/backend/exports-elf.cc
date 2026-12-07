/**
 * @file exports-elf.cc
 * @brief Reads the loaded ELF image's dynamic symbol and version tables.
 */

#include "platform.h"
#include "image-bytes.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_map>

#include <dlfcn.h>
#include <link.h>

namespace XOS::Dll::Detail {

namespace {

/**
 * @brief Describes the ELF image kept mapped by the library handle.
 */
struct Image {
    /**
     * @brief Load bias applied to virtual addresses in the program headers.
     */
    std::uintptr_t bias_;

    /**
     * @brief Program headers that delimit readable and executable segments.
     */
    std::span<const ElfW(Phdr)> headers_;

    /**
     * @brief Bounded view of the dynamic table.
     */
    Bytes dynamic_;

    /**
     * @brief Find a readable mapping containing an absolute address.
     * @param address Start of an image table or entry.
     * @param flags Required program-header flags.
     * @return Bytes from the address to the end of the segment, or an empty view.
     */
    [[nodiscard]] Bytes Region(std::uintptr_t address, unsigned flags = PF_R) const noexcept {
        // Only loadable segments with the required protection contain readable metadata or code.
        for (const auto& header : headers_) {
            if (header.p_type != PT_LOAD || (header.p_flags & flags) != flags ||
                header.p_vaddr > std::numeric_limits<std::uintptr_t>::max() - bias_) {
                continue;
            }
            const auto start = bias_ + header.p_vaddr;
            if (header.p_memsz <= std::numeric_limits<std::uintptr_t>::max() - start &&
                address >= start && address - start < header.p_memsz) {
                return {
                    reinterpret_cast<const std::byte*>(address),
                    header.p_memsz - (address - start)};
            }
        }
        return {};
    }

    /**
     * @brief Find a value in the dynamic table.
     * @param tag Dynamic tag to locate before DT_NULL.
     * @return Raw integer or pointer, or zero when absent.
     */
    [[nodiscard]] std::uintptr_t Tag(std::intptr_t tag) const noexcept {
        // The dynamic table may contain padding after the sentinel.
        for (std::size_t offset = 0; const auto entry = Read<ElfW(Dyn)>(dynamic_, offset);
             offset += sizeof(ElfW(Dyn))) {
            if (entry->d_tag == DT_NULL) {
                break;
            }
            if (entry->d_tag == tag) {
                return entry->d_un.d_val;
            }
        }
        return 0;
    }

    /**
     * @brief Convert a dynamic pointer tag to its mapped range.
     * @param tag Tag holding either a relocated or relative pointer.
     * @return Remaining readable bytes, or an empty view when absent or invalid.
     */
    [[nodiscard]] Bytes Table(std::intptr_t tag) const noexcept {
        const auto value = Tag(tag);
        if (value == 0) {
            return {};
        }

        // Loaders relocate some or all pointer tags in place.
        const auto absolute = Region(value);
        if (!absolute.empty() || value > std::numeric_limits<std::uintptr_t>::max() - bias_) {
            return absolute;
        }
        return Region(bias_ + value);
    }
};

/**
 * @brief Find the loaded program headers associated with a native loader handle.
 * @param handle Borrowed ELF loader handle.
 * @return Bounded image view, or empty if the loader cannot identify the image.
 */
std::optional<Image> GetImage(void* handle) noexcept {
    link_map* map = nullptr;
    if (dlinfo(handle, RTLD_DI_LINKMAP, &map) != 0 || !map || !map->l_ld) {
        return std::nullopt;
    }

    // The dynamic table address identifies the loaded object without reopening its path.
    const auto dynamicAddress = reinterpret_cast<std::uintptr_t>(map->l_ld);
    if (dynamicAddress < map->l_addr) {
        return std::nullopt;
    }
    Image image{map->l_addr, {}, {}};
    auto  find = [map, dynamicAddress, &image](const dl_phdr_info& info) noexcept {
        if (info.dlpi_addr != map->l_addr) {
            return 0;
        }
        for (const auto& header : std::span(info.dlpi_phdr, info.dlpi_phnum)) {
            if (header.p_type == PT_DYNAMIC && header.p_vaddr == dynamicAddress - info.dlpi_addr) {
                image.headers_    = {info.dlpi_phdr, info.dlpi_phnum};
                const auto region = image.Region(dynamicAddress);
                if (header.p_memsz <= region.size()) {
                    image.dynamic_ = region.first(header.p_memsz);
                }
                return 1;
            }
        }
        return 0;
    };
    dl_iterate_phdr(
        [](dl_phdr_info* info, std::size_t, void* context) noexcept {
            return (*static_cast<const decltype(find)*>(context))(*info);
        },
        &find);
    return image.dynamic_.empty() ? std::nullopt : std::optional(image);
}

/**
 * @brief Determine the symbol count from GNU hash buckets and their final chain.
 * @param table Bounded GNU hash table.
 * @return Number of dynamic symbols, or empty for malformed metadata.
 */
std::optional<std::size_t> CountGnuSymbols(Bytes table) noexcept {
    // Four 32-bit header words precede the native-width bloom words and bucket array.
    constexpr std::size_t kHeaderBytes = 4 * sizeof(std::uint32_t);
    const auto            bucketCount  = Read<std::uint32_t>(table, 0);
    const auto            firstHashed  = Read<std::uint32_t>(table, sizeof(std::uint32_t));
    const auto            bloomCount   = Read<std::uint32_t>(table, 2 * sizeof(std::uint32_t));
    if (!bucketCount || !firstHashed || !bloomCount || table.size() < kHeaderBytes ||
        *bloomCount > (table.size() - kHeaderBytes) / sizeof(ElfW(Addr))) {
        return std::nullopt;
    }
    const auto buckets = table.subspan(kHeaderBytes + *bloomCount * sizeof(ElfW(Addr)));
    if (*bucketCount > buckets.size() / sizeof(std::uint32_t)) {
        return std::nullopt;
    }

    // GNU hash groups dynsym entries by bucket, so the largest bucket starts the last chain.
    std::uint32_t last = 0;
    for (std::size_t i = 0; i < *bucketCount; ++i) {
        const auto bucket = *Read<std::uint32_t>(buckets, i * sizeof(std::uint32_t));
        last              = std::max(last, bucket);
    }
    if (last == 0) {
        return *firstHashed;
    }
    if (last < *firstHashed) {
        return std::nullopt;
    }
    const auto chains = buckets.subspan(*bucketCount * sizeof(std::uint32_t));
    for (std::size_t i = last - *firstHashed; i < chains.size() / sizeof(std::uint32_t); ++i) {
        if ((*Read<std::uint32_t>(chains, i * sizeof(std::uint32_t)) & 1u) != 0) {
            if (i >= std::numeric_limits<std::size_t>::max() - *firstHashed) {
                return std::nullopt;
            }
            return *firstHashed + i + 1;
        }
    }
    return std::nullopt;
}

/**
 * @brief Read version names defined by this image.
 * @param table Bounded DT_VERDEF table.
 * @param count Number of version definitions from DT_VERDEFNUM.
 * @param strings Bounded dynamic string table.
 * @return Borrowed version names by index, or empty for malformed metadata.
 */
std::optional<std::unordered_map<unsigned, std::string_view>>
ReadVersions(Bytes table, std::size_t count, Bytes strings) {
    std::unordered_map<unsigned, std::string_view> versions;
    // Each definition links to its first auxiliary record, which supplies the version name.
    for (std::size_t i = 0; i < count; ++i) {
        const auto def = Read<ElfW(Verdef)>(table);
        if (!def) {
            return std::nullopt;
        }
        const auto aux  = Read<ElfW(Verdaux)>(table, def->vd_aux);
        const auto name = aux ? ReadString(strings, aux->vda_name) : std::nullopt;
        if (!name) {
            return std::nullopt;
        }
        versions.emplace(def->vd_ndx, *name);
        if (i + 1 < count) {
            if (def->vd_next < sizeof(ElfW(Verdef)) || def->vd_next > table.size()) {
                return std::nullopt;
            }
            table = table.subspan(def->vd_next);
        }
    }
    return versions;
}

/**
 * @brief Classify an export using the ELF symbol type and, for untyped code, its segment.
 * @param image Loaded image.
 * @param symbol Defined dynamic symbol.
 * @return Function, data or unknown.
 */
ExportKind Classify(const Image& image, const ElfW(Sym) & symbol) noexcept {
    switch (ELF64_ST_TYPE(symbol.st_info)) {
    case STT_FUNC:
    case STT_GNU_IFUNC: return ExportKind::FUNCTION;
    case STT_OBJECT:
    case STT_TLS:       return ExportKind::DATA;
    case STT_NOTYPE:
        if (symbol.st_shndx < SHN_LORESERVE &&
            symbol.st_value <= std::numeric_limits<std::uintptr_t>::max() - image.bias_ &&
            !image.Region(image.bias_ + symbol.st_value, PF_X).empty()) {
            return ExportKind::FUNCTION;
        }
        break;
    }
    return ExportKind::UNKNOWN;
}

}  // namespace

/**
 * @brief Enumerate defined, externally visible entries of the mapped dynamic symbol table.
 * @param handle Borrowed ELF loader handle, or null for an empty library.
 * @return Owned export records, or a diagnostic about invalid loader metadata.
 */
Result<std::vector<Export>> ReadExports(void* handle) {
    if (!handle) {
        return Result<std::vector<Export>>::Failure(kLibraryNotLoaded);
    }
    constexpr auto     kInvalid       = "Invalid or unsupported ELF dynamic export metadata";
    constexpr unsigned kVersionIndex  = 0x7fff;
    constexpr unsigned kVersionHidden = 0x8000;
    const auto         image          = GetImage(handle);
    if (!image) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }

    // Dynamic symbols remain available when the image has no section headers.
    const auto                       sysv = image->Table(DT_HASH);
    const std::optional<std::size_t> count =
        sysv.empty() ? CountGnuSymbols(image->Table(DT_GNU_HASH))
                     : std::optional<std::size_t>(Read<std::uint32_t>(sysv, sizeof(std::uint32_t)));
    const auto symbols = image->Table(DT_SYMTAB);
    const auto strings = image->Table(DT_STRTAB);
    const auto strSize = image->Tag(DT_STRSZ);
    const auto versym  = image->Table(DT_VERSYM);
    if (!count || image->Tag(DT_SYMENT) != sizeof(ElfW(Sym)) ||
        *count > symbols.size() / sizeof(ElfW(Sym)) || strSize > strings.size() ||
        (!versym.empty() && *count > versym.size() / sizeof(ElfW(Half)))) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }

    const auto names    = strings.first(strSize);
    const auto versions = ReadVersions(image->Table(DT_VERDEF), image->Tag(DT_VERDEFNUM), names);
    if (!versions) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }

    // Ignore imports, local entries and symbols with hidden or internal visibility.
    std::vector<Export> exports;
    for (std::size_t i = 1; i < *count; ++i) {
        const auto symbol     = *Read<ElfW(Sym)>(symbols, i * sizeof(ElfW(Sym)));
        const auto binding    = ELF64_ST_BIND(symbol.st_info);
        const auto visibility = ELF64_ST_VISIBILITY(symbol.st_other);
        if (symbol.st_shndx == SHN_UNDEF || symbol.st_name == 0 ||
            (binding != STB_GLOBAL && binding != STB_WEAK && binding != STB_GNU_UNIQUE) ||
            (visibility != STV_DEFAULT && visibility != STV_PROTECTED)) {
            continue;
        }

        const auto name = ReadString(names, symbol.st_name);
        if (!name) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        if (name->empty()) {
            continue;
        }
        std::string version;
        bool        isDefault = true;
        if (!versym.empty()) {
            const auto entry = *Read<ElfW(Half)>(versym, i * sizeof(ElfW(Half)));
            const auto index = entry & kVersionIndex;
            if (const auto found = versions->find(index); index > 1 && found != versions->end()) {
                version   = found->second;
                isDefault = (entry & kVersionHidden) == 0;
            }
        }
        exports.push_back(
            {std::string(*name),
             std::nullopt,
             std::move(version),
             Classify(*image, symbol),
             isDefault});
    }
    return Result<std::vector<Export>>::Success(std::move(exports));
}

}  // namespace XOS::Dll::Detail
