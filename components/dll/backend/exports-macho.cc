/**
 * @file exports-macho.cc
 * @brief Parses the export trie and legacy symbol table of the loadable Mach-O slice.
 */

#include "platform.h"

#if __has_include(<mach-o/utils.h>)
#include "darwin-image.h"
#include "image-bytes.h"

#include <cstdint>
#include <exception>
#include <limits>
#include <system_error>

#include <mach-o/nlist.h>
#include <mach-o/utils.h>

namespace XOS::Dll::Detail {

namespace {

/**
 * @brief Reports a malformed load command or export record.
 */
constexpr auto kInvalid = "Invalid Mach-O export metadata";

/**
 * @brief Retains a pending node and its full symbol prefix for iterative trie traversal.
 */
struct TrieEntry {
    /**
     * @brief Node offset relative to the start of the export trie.
     */
    std::size_t offset_;

    /**
     * @brief Complete native symbol spelling up to this node.
     */
    std::string name_;
};

/**
 * @brief Read an unsigned LEB128 value and advance the view.
 * @param bytes Remaining bytes in the operand's containing region.
 * @return Decoded integer, or empty on truncation or overflow.
 */
std::optional<std::uint64_t> TakeUleb(Bytes& bytes) noexcept {
    // A 64-bit value can occupy at most ten bytes; only one bit fits in the final byte.
    for (std::uint64_t value = 0, shift = 0; shift < 64 && !bytes.empty(); shift += 7) {
        const auto byte = std::to_integer<unsigned>(bytes.front());
        bytes           = bytes.subspan(1);
        if (shift == 63 && byte > 1) {
            break;
        }
        value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) {
            return value;
        }
    }
    return std::nullopt;
}

/**
 * @brief Infer a defined symbol's kind from its section attributes.
 * @param section Section containing the symbol.
 * @return Function for instructions or symbol stubs, otherwise data.
 */
ExportKind Classify(const section_64& section) noexcept {
    if ((section.flags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS)) != 0 ||
        (section.flags & SECTION_TYPE) == S_SYMBOL_STUBS) {
        return ExportKind::FUNCTION;
    }
    return ExportKind::DATA;
}

/**
 * @brief Decode the terminal payload of a Mach-O export trie node.
 * @param terminal Byte range declared for this terminal.
 * @param base Preferred image address added to regular export offsets.
 * @param sections Mach-O sections in load command order.
 * @return Export kind, or empty if the payload is malformed.
 */
std::optional<ExportKind> DecodeTerminal(
    Bytes                          terminal,
    std::uint64_t                  base,
    const std::vector<section_64>& sections) noexcept {
    const auto flags = TakeUleb(terminal);
    const auto value = TakeUleb(terminal);
    if (!flags || !value) {
        return std::nullopt;
    }

    // Reexports encode a dylib ordinal and an optional imported name in place of an address.
    if ((*flags & EXPORT_SYMBOL_FLAGS_REEXPORT) != 0) {
        return ReadString(terminal, 0) ? std::optional(ExportKind::UNKNOWN) : std::nullopt;
    }
    if ((*flags & EXPORT_SYMBOL_FLAGS_STUB_AND_RESOLVER) != 0) {
        return TakeUleb(terminal) ? std::optional(ExportKind::FUNCTION) : std::nullopt;
    }
    if ((*flags & EXPORT_SYMBOL_FLAGS_KIND_MASK) != EXPORT_SYMBOL_FLAGS_KIND_REGULAR) {
        return ExportKind::DATA;
    }
    if (*value > std::numeric_limits<std::uint64_t>::max() - base) {
        return std::nullopt;
    }

    // The trie supplies a VM offset but does not distinguish code from ordinary data.
    const auto address = base + *value;
    for (const auto& section : sections) {
        if (address >= section.addr && address - section.addr < section.size) {
            return Classify(section);
        }
    }
    return ExportKind::UNKNOWN;
}

/**
 * @brief Convert the file spelling into the name accepted by dlsym.
 * @param name Nonempty string from the image's export metadata.
 * @return Borrowed name without the Mach-O ABI prefix.
 */
std::string_view LoaderName(std::string_view name) noexcept {
    if (name.starts_with('_')) {
        name.remove_prefix(1);
    }
    return name;
}

/**
 * @brief Enumerate symbols encoded in the compressed export trie.
 * @param trie Bounded export trie.
 * @param base Preferred image address.
 * @param sections Mach-O sections in load command order.
 * @return Owned exports, or a format error.
 */
Result<std::vector<Export>>
ReadTrie(Bytes trie, std::uint64_t base, const std::vector<section_64>& sections) {
    std::vector<Export>    exports;
    std::vector<TrieEntry> pending{
        {0, {}}
    };
    std::vector<bool> visited(trie.size());

    // Use an explicit stack, so deeply nested names cannot exhaust the call stack.
    while (!pending.empty()) {
        auto node = std::move(pending.back());
        pending.pop_back();
        if (node.offset_ >= trie.size() || visited[node.offset_]) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        visited[node.offset_]   = true;
        auto       bytes        = trie.subspan(node.offset_);
        const auto terminalSize = TakeUleb(bytes);
        // A child count must follow even when the node has no terminal payload.
        if (!terminalSize || *terminalSize >= bytes.size()) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        if (*terminalSize != 0) {
            const auto kind = DecodeTerminal(bytes.first(*terminalSize), base, sections);
            const auto name = LoaderName(node.name_);
            if (!kind || name.empty()) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
            exports.push_back({std::string(name), std::nullopt, {}, *kind});
        }

        bytes               = bytes.subspan(*terminalSize);
        const auto children = std::to_integer<unsigned>(bytes.front());
        bytes               = bytes.subspan(1);
        // Every outgoing edge contributes a string suffix and the next node's trie offset.
        for (unsigned i = 0; i < children; ++i) {
            const auto suffix = ReadString(bytes, 0);
            if (!suffix || suffix->empty()) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
            bytes             = bytes.subspan(suffix->size() + 1);
            const auto offset = TakeUleb(bytes);
            if (!offset || *offset >= trie.size()) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
            auto name = node.name_;
            name.append(*suffix);
            pending.push_back({static_cast<std::size_t>(*offset), std::move(name)});
        }
    }
    return Result<std::vector<Export>>::Success(std::move(exports));
}

/**
 * @brief Enumerate external definitions in a legacy image without an export trie.
 * @param image Bytes of the selected Mach-O slice.
 * @param table Symbol and string table offsets.
 * @param sections Mach-O sections in load command order.
 * @return Owned exports, or a format error.
 */
Result<std::vector<Export>>
ReadSymbols(Bytes image, const symtab_command& table, const std::vector<section_64>& sections) {
    if (table.symoff > image.size() ||
        table.nsyms > (image.size() - table.symoff) / sizeof(nlist_64) ||
        table.stroff > image.size() || table.strsize > image.size() - table.stroff) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }
    const auto          strings = image.subspan(table.stroff, table.strsize);
    std::vector<Export> exports;

    // A legacy symbol table also contains local and undefined names.
    for (std::size_t i = 0; i < table.nsyms; ++i) {
        const auto symbol = *Read<nlist_64>(image, table.symoff + i * sizeof(nlist_64));
        const auto type   = symbol.n_type & N_TYPE;
        if ((symbol.n_type & (N_STAB | N_PEXT | N_EXT)) != N_EXT ||
            (type != N_SECT && type != N_ABS && type != N_INDR)) {
            continue;
        }
        const auto nativeName = ReadString(strings, symbol.n_un.n_strx);
        if (!nativeName) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        const auto name = LoaderName(*nativeName);
        if (name.empty()) {
            continue;
        }
        auto kind = ExportKind::UNKNOWN;
        if (type == N_SECT && symbol.n_sect > 0 && symbol.n_sect <= sections.size()) {
            kind = Classify(sections[symbol.n_sect - 1]);
        } else if (type == N_ABS) {
            kind = ExportKind::DATA;
        }
        exports.push_back({std::string(name), std::nullopt, {}, kind});
    }
    return Result<std::vector<Export>>::Success(std::move(exports));
}

/**
 * @brief Locate the export trie, symbol table and section metadata for one native slice.
 * @param image Bounded bytes of a loadable 64-bit Mach-O slice.
 * @return Owned exports, or a format error.
 */
Result<std::vector<Export>> ReadSlice(Bytes image) {
    const auto magic = Read<std::uint32_t>(image);
    if (magic == MH_MAGIC || magic == MH_CIGAM || magic == MH_CIGAM_64) {
        return Result<std::vector<Export>>::Failure(
            Error{ErrorCode::UNSUPPORTED, "Mach-O enumeration requires a native 64-bit slice"});
    }
    const auto header = Read<mach_header_64>(image);
    if (!header || header->magic != MH_MAGIC_64 ||
        header->sizeofcmds > image.size() - sizeof(mach_header_64)) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }

    std::vector<section_64>       sections;
    std::optional<symtab_command> symbols;
    std::uint64_t                 base           = 0;
    std::uint32_t                 trieOffset     = 0;
    std::uint32_t                 trieSize       = 0;
    bool                          hasTrieCommand = false;
    auto commands = image.subspan(sizeof(mach_header_64), header->sizeofcmds);
    for (std::uint32_t i = 0; i < header->ncmds; ++i) {
        const auto command = Read<load_command>(commands);
        if (!command || command->cmdsize < sizeof(load_command) ||
            command->cmdsize > commands.size()) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        const auto bytes = commands.first(command->cmdsize);
        commands         = commands.subspan(command->cmdsize);

        // New images may use a dedicated command; it takes precedence over legacy dyld info.
        if (command->cmd == LC_DYLD_EXPORTS_TRIE) {
            const auto info = Read<linkedit_data_command>(bytes);
            if (!info) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
            hasTrieCommand = true;
            trieOffset     = info->dataoff;
            trieSize       = info->datasize;
        } else if (
            (command->cmd == LC_DYLD_INFO || command->cmd == LC_DYLD_INFO_ONLY) &&
            !hasTrieCommand) {
            const auto info = Read<dyld_info_command>(bytes);
            if (!info) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
            trieOffset = info->export_off;
            trieSize   = info->export_size;
        } else if (command->cmd == LC_SYMTAB) {
            symbols = Read<symtab_command>(bytes);
            if (!symbols) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
        } else if (command->cmd == LC_SEGMENT_64) {
            const auto segment = Read<segment_command_64>(bytes);
            if (!segment ||
                segment->nsects > (bytes.size() - sizeof(*segment)) / sizeof(section_64)) {
                return Result<std::vector<Export>>::Failure(kInvalid);
            }
            if (std::strncmp(segment->segname, SEG_TEXT, sizeof(segment->segname)) == 0) {
                base = segment->vmaddr;
            }
            for (std::size_t j = 0; j < segment->nsects; ++j) {
                sections.push_back(
                    *Read<section_64>(bytes, sizeof(*segment) + j * sizeof(section_64)));
            }
        }
    }

    // A present but empty export table is authoritative, even if LC_SYMTAB has other names.
    if (trieSize != 0) {
        if (trieOffset > image.size() || trieSize > image.size() - trieOffset) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        return ReadTrie(image.subspan(trieOffset, trieSize), base, sections);
    }
    if (hasTrieCommand) {
        return Result<std::vector<Export>>::Success(std::vector<Export>{});
    }
    return symbols ? ReadSymbols(image, *symbols, sections)
                   : Result<std::vector<Export>>::Success(std::vector<Export>{});
}

}  // namespace

/**
 * @brief Enumerate the file-backed slice that dyld selects for the current process.
 * @param handle Native Darwin image owning the pinned file, or null for an empty library.
 * @return Owned exports, or a diagnostic including unavailable file-backed metadata.
 */
Result<std::vector<Export>> ReadExports(void* handle) {
    if (__builtin_available(macOS 13.0, iOS 16.0, tvOS 16.0, watchOS 8.0, visionOS 1.0, *)) {
        if (!handle) {
            return Result<std::vector<Export>>::Failure(kLibraryNotLoaded);
        }
        const auto& image = *static_cast<const DarwinImage*>(handle);
        if (image.file_ < 0) {
            return Result<std::vector<Export>>::Failure(
                Error{ErrorCode::UNSUPPORTED, "No verified file backing for Mach-O inspection"});
        }
        if (!image.HasUnmodifiedFile()) {
            return Result<std::vector<Export>>::Failure("Mach-O file changed after loading");
        }

        // The system selects the architecture and supplies bounds for thin and universal images.
        std::optional<Result<std::vector<Export>>> result;
        std::exception_ptr                         exception;
        auto*                                      output  = &result;
        auto*                                      failure = &exception;
        const int                                  error   = macho_best_slice_in_fd(
            image.file_, ^(const mach_header* header, std::uint64_t, std::size_t size) {
              // Let the C API release its mapping before rethrowing any allocation failure.
              try {
                  output->emplace(ReadSlice({reinterpret_cast<const std::byte*>(header), size}));
              } catch (...) {
                  *failure = std::current_exception();
              }
            });
        if (exception) {
            std::rethrow_exception(exception);
        }
        if (!image.HasUnmodifiedFile()) {
            return Result<std::vector<Export>>::Failure("Mach-O file changed during inspection");
        }
        if (error != 0) {
            const auto code = std::error_code(error, std::generic_category());
            const auto status =
                code == std::errc::no_such_file_or_directory || code == std::errc::not_supported
                    ? ErrorCode::UNSUPPORTED
                    : ErrorCode::FAILED;
            return Result<std::vector<Export>>::Failure(
                Error{status, std::string("Cannot read Mach-O image: ") + code.message()});
        }
        if (!result) {
            return Result<std::vector<Export>>::Failure(
                "Mach-O slice inspection returned no image");
        }
        return *std::move(result);
    }
    return Result<std::vector<Export>>::Failure(
        Error{ErrorCode::UNSUPPORTED, "The system does not provide Mach-O slice inspection"});
}

}  // namespace XOS::Dll::Detail

#else

namespace XOS::Dll::Detail {

/**
 * @brief Report that the SDK does not provide the Mach-O slice inspection API.
 * @param handle Unused native loader handle.
 * @return UNSUPPORTED while loading and symbol lookup remain available.
 */
Result<std::vector<Export>> ReadExports(void* /* handle */) {
    return Result<std::vector<Export>>::Failure(
        Error{ErrorCode::UNSUPPORTED, "The SDK does not provide Mach-O slice inspection"});
}

}  // namespace XOS::Dll::Detail

#endif
