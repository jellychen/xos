/**
 * @file dynamic-loader.cc
 * @brief Eager local ELF64 loading for native PIE and AArch64 shared objects.
 */

#include "user/include/dlfcn.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/stdlib.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"
#include "user/elf-program.h"
#include "user/tls-binding.h"
#include "user/tls-block.h"
#include "user/elf-symbol.h"
#include "user/elf-relocation.h"
#include "user/elf-span.h"
#include "kernel/text.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using namespace XOS::MiniOS::Detail::Elf;
constexpr size_t kPage     = 4096;
constexpr size_t kMaxImage = 16 * 1024 * 1024;

/**
 * @brief One local library. Metadata is read only after relocation and protection.
 */
struct Library {
    /**
     * @brief Next module in the loader registry.
     */
    Library* next_;

    /**
     * @brief Importer used to track the dependency chain.
     */
    Library* loading_parent_;

    /**
     * @brief Ordered module search scope for symbol resolution.
     */
    Library** scope_;

    /**
     * @brief Direct dependency count at the front of the scope.
     */
    size_t direct_;

    /**
     * @brief Total number of dependencies visible to lookup.
     */
    size_t visible_;

    /**
     * @brief Outstanding explicit opens of the module.
     */
    unsigned opens_;

    /**
     * @brief Entry location from the executable header.
     */
    size_t entry_;

    /**
     * @brief Program header describing the TLS template.
     */
    Program tls_;

    /**
     * @brief Per-thread instances of the TLS template.
     */
    TlsBlock* blocks_;

    /**
     * @brief Descriptor arguments retained for imported TLS symbols.
     */
    TlsBinding<Library>* bindings_;

    /**
     * @brief References keeping the module loaded.
     */
    unsigned references_;

    /**
     * @brief Terminated path identifying the module.
     */
    char path_[256];

    /**
     * @brief Mapped image used for range validation.
     */
    Span image_;

    /**
     * @brief Dynamic symbol table in the mapped image.
     */
    Symbol* symbols_;

    /**
     * @brief Number of dynamic symbols available.
     */
    size_t count_;

    /**
     * @brief Dynamic string table addressed by name offsets.
     */
    char* strings_;

    /**
     * @brief Valid extent of the string table in bytes.
     */
    size_t bytes_;
};

constinit Library*        g_loaded = nullptr;
constinit pthread_mutex_t g_lock   = PTHREAD_MUTEX_INITIALIZER;

/**
 * @brief The unused pointer-sized TLS field between errno and the heap cache.
 */
const char*& Error() noexcept {
    return *reinterpret_cast<const char**>(reinterpret_cast<uintptr_t>(MiniOSErrno()) + 8);
}

/**
 * @brief Rounds checked small virtual addresses to a page boundary.
 */
size_t Round(size_t bytes) noexcept {
    return (bytes + kPage - 1) & ~(kPage - 1);
}

/**
 * @brief Checks that a byte range belongs to a single loaded segment with the requested rights.
 */
bool Contains(
    const Program* plan,
    size_t         count,
    uint64_t       offset,
    uint64_t       bytes,
    unsigned       flags) noexcept {
    for (size_t i = 0; i < count; ++i) {
        const auto& segment = plan[i];
        if (segment.type_ == 1 && (segment.flags_ & flags) == flags && offset >= segment.address_ &&
            bytes <= segment.memory_ && offset - segment.address_ <= segment.memory_ - bytes) {
            return true;
        }
    }
    return false;
}

Library*        Acquire(const char* path, Library* parent, bool pie) noexcept;
void            Release(Library* lib) noexcept;
extern "C" void MiniOSTlsResolver();

/**
 * @brief Keep direct references first, then add transitive imports breadth first.
 */
bool Append(Library& lib, Library* dependency) noexcept {
    for (size_t i = 0; i < lib.visible_; ++i) {
        if (lib.scope_[i] == dependency) {
            return true;
        }
    }
    auto** scope =
        static_cast<Library**>(realloc(lib.scope_, sizeof(Library*) * (lib.visible_ + 1)));
    if (!scope) {
        return false;
    }

    lib.scope_            = scope;
    scope[lib.visible_++] = dependency;
    return true;
}

/**
 * @brief Resolve plain sonames relative to the loading file without consulting the environment.
 */
bool Dependencies(Library& lib, const uint64_t* tags) noexcept {
    for (size_t i = 0; tags[i]; i += 2) {
        if (tags[i] != 1) {
            continue;
        }
        if (tags[i + 1] >= lib.bytes_) {
            return false;
        }

        const auto* name = lib.strings_ + tags[i + 1];
        char        path[sizeof(lib.path_)]{};
        size_t      prefix = 0;
        for (size_t k = 0; lib.path_[k]; ++k) {
            if (lib.path_[k] == '/') {
                prefix = k + 1;
            }
        }
        __builtin_memcpy(path, lib.path_, prefix);
        if (!*name) {
            return false;
        }
        while (*name) {
            if (*name == '/' || prefix + 1 >= sizeof(path)) {
                return false;
            }
            path[prefix++] = *name++;
        }
        auto* child = Acquire(path, &lib, false);
        if (!child) {
            return false;
        }

        const bool added = Append(lib, child);
        if (lib.direct_ == lib.visible_) {
            Release(child);
        }
        if (!added) {
            return false;
        }

        lib.direct_ = lib.visible_;
    }
    for (size_t i = 0; i < lib.visible_; ++i) {
        const auto& dep = *lib.scope_[i];
        for (size_t j = 0; j < dep.direct_; ++j) {
            if (!Append(lib, dep.scope_[j])) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Search visible definitions and remember which image owns a TLS offset.
 */
const Symbol* Lookup(Library& root, const char* name, Library*& owner) noexcept {
    for (size_t n = 0; n <= root.visible_; ++n) {
        auto& lib = n ? *root.scope_[n - 1] : root;
        for (size_t i = 1; i < lib.count_; ++i) {
            const Symbol&  sym        = lib.symbols_[i];
            const unsigned type       = sym.info_ & 15;
            const auto     visibility = sym.visibility_ & 3;
            if (sym.section_ && sym.info_ >> 4 && (type <= 2 || type == 6) &&
                (visibility == 0 || visibility == 3) && sym.name_ < lib.bytes_ &&
                sym.address_ < (type == 6 ? lib.tls_.memory_ : lib.image_.size_) &&
                MatchesText(name, lib.strings_ + sym.name_)) {
                owner = &lib;
                return &sym;
            }
        }
    }
    return nullptr;
}

/**
 * @brief Apply AArch64 RELA records only to writable ranges of the importing image.
 */
bool Relocate(
    Library&       lib,
    const Program* plan,
    size_t         count,
    size_t         address,
    size_t         bytes) noexcept {
    if (!bytes) {
        return true;
    }
    if (bytes % sizeof(Relocation) || !Contains(plan, count, address, bytes, 4)) {
        return false;
    }

    const auto* records = lib.image_.At<Relocation>(address, bytes / sizeof(Relocation));
    if (!records) {
        return false;
    }
    for (size_t i = 0; i < bytes / sizeof(Relocation); ++i) {
        const Relocation entry = records[i];
        const unsigned   type  = entry.info_;
        const unsigned   index = entry.info_ >> 32;
        if (!type) {
            continue;
        }

        const size_t words  = type == 1031 ? 2 : 1;
        auto*        output = lib.image_.At<uint64_t>(entry.target_, words);
        if (!output || !Contains(plan, count, entry.target_, sizeof(*output) * words, 2)) {
            return false;
        }
        if (type == 1027 && !index) {
            *output = reinterpret_cast<uintptr_t>(lib.image_.data_) + entry.addend_;
            continue;
        }
        if (index >= lib.count_) {
            return false;
        }
        Library*    owner = &lib;
        const auto* sym   = &lib.symbols_[index];
        if (index && !sym->section_) {
            if (sym->name_ >= lib.bytes_) {
                return false;
            }

            const auto* def = Lookup(lib, lib.strings_ + sym->name_, owner);
            if (!def) {
                if ((sym->info_ >> 4) != 2 || type == 1031) {
                    return false;
                }
                *output = entry.addend_;
                continue;
            }
            sym = def;
        }
        if (type == 1031) {
            const size_t offset = sym->address_ + entry.addend_;
            if ((index && (sym->info_ & 15) != 6) || offset >= owner->tls_.memory_) {
                return false;
            }
            using Binding = TlsBinding<Library>;
            auto* binding = static_cast<Binding*>(malloc(sizeof(Binding)));
            if (!binding) {
                return false;
            }
            *binding      = {lib.bindings_, owner, offset};
            lib.bindings_ = binding;
            output[0]     = reinterpret_cast<uintptr_t>(&MiniOSTlsResolver);
            output[1]     = reinterpret_cast<uintptr_t>(binding);
        } else if (
            (type == 257 || type == 1025 || type == 1026) && index && (sym->info_ & 15) <= 2 &&
            sym->address_ < owner->image_.size_) {
            *output =
                reinterpret_cast<uintptr_t>(owner->image_.data_) + sym->address_ + entry.addend_;
        } else {
            return false;
        }
    }
    return true;
}

/**
 * @brief Validates the dynamic table, resolves local symbols and seals all load segments.
 */
bool Load(Library& lib, Span file, bool pie) noexcept {
    auto* header = file.At<uint16_t>(0, 32);
    if (!header || *file.At<uint32_t>(0) != 0x464c457f || header[2] != 0x0102 || header[8] != 3 ||
        header[9] != 183 || header[27] != sizeof(Program)) {
        return false;
    }

    const size_t count = header[28];
    const auto*  plan  = file.At<Program>(*file.At<uint64_t>(32), count);
    if (!plan || !count || count > 128) {
        return false;
    }

    const Program* dynamic     = nullptr;
    bool           interpreter = false;
    size_t         size        = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto& p = plan[i];
        if (p.type_ == 2) {
            dynamic = &p;
        }
        if (p.type_ == 3) {
            if (!pie || interpreter) {
                return false;
            }
            interpreter = true;
        }
        if (p.type_ == 7) {
            if (lib.tls_.memory_ || !p.memory_ || p.bytes_ > p.memory_ || p.memory_ > kMaxImage ||
                p.alignment_ > kPage || (p.alignment_ & (p.alignment_ - 1)) ||
                !file.At<unsigned char>(p.offset_, p.bytes_)) {
                return false;
            }

            lib.tls_ = p;
        }
        if (p.type_ != 1 || !p.memory_) {
            continue;
        }
        if (p.address_ >= kMaxImage || p.memory_ > kMaxImage - p.address_ || p.bytes_ > p.memory_ ||
            !file.At<unsigned char>(p.offset_, p.bytes_) ||
            p.address_ % kPage != p.offset_ % kPage || p.address_ < size ||
            (p.flags_ != 4 && p.flags_ != 5 && p.flags_ != 6)) {
            return false;
        }
        size = Round(p.address_ + p.memory_);
    }
    lib.entry_ = *file.At<uint64_t>(24);
    if ((pie && (!interpreter || !Contains(plan, count, lib.entry_, 4, 5))) ||
        (lib.tls_.bytes_ && !Contains(plan, count, lib.tls_.address_, lib.tls_.bytes_, 4))) {
        return false;
    }
    if (!size || !dynamic || dynamic->bytes_ % 16 ||
        !Contains(plan, count, dynamic->address_, dynamic->bytes_, 4)) {
        return false;
    }
    void* memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
        return false;
    }

    lib.image_ = {static_cast<unsigned char*>(memory), size};
    for (size_t i = 0; i < count; ++i) {
        const auto& p = plan[i];
        if (p.type_ == 1 && p.bytes_ && p.memory_) {
            __builtin_memcpy(lib.image_.data_ + p.address_, file.data_ + p.offset_, p.bytes_);
        }
    }
    const auto* tags = lib.image_.At<uint64_t>(dynamic->address_, dynamic->bytes_ / 8);
    if (!tags) {
        return false;
    }
    uint64_t fields[36]{};
    bool     ended = false;
    for (size_t i = 0; i < dynamic->bytes_ / 8; i += 2) {
        const uint64_t tag = tags[i];
        if (!tag) {
            ended = true;
            break;
        }

        /*
         * Constructors, REL/RELR and text relocations need other loader stages.
         */
        if (tag == 12 || tag == 13 || tag == 17 || tag == 22 || tag == 25 || tag == 26 ||
            tag == 32 || tag == 36) {
            return false;
        }
        if (tag < 36) {
            fields[tag] = tags[i + 1];
        }
    }
    const auto* hash = lib.image_.At<uint32_t>(fields[4], 2);
    if (!ended || !fields[4] || !hash || !fields[5] || !fields[6] || !fields[10] ||
        fields[11] != sizeof(Symbol) || (fields[8] && fields[9] != sizeof(Relocation)) ||
        (fields[2] && fields[20] != 7)) {
        return false;
    }

    lib.count_   = hash[1];
    lib.bytes_   = fields[10];
    lib.symbols_ = lib.image_.At<Symbol>(fields[6], lib.count_);
    lib.strings_ = lib.image_.At<char>(fields[5], lib.bytes_);
    if (!lib.symbols_ || !lib.strings_ || !Contains(plan, count, fields[5], lib.bytes_, 4) ||
        !Contains(plan, count, fields[6], lib.count_ * sizeof(Symbol), 4) ||
        lib.strings_[lib.bytes_ - 1] || !Dependencies(lib, tags) ||
        !Relocate(lib, plan, count, fields[7], fields[8]) ||
        !Relocate(lib, plan, count, fields[23], fields[2]) || lib.strings_[lib.bytes_ - 1]) {
        return false;
    }
    if (mprotect(memory, size, PROT_NONE)) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto& p = plan[i];
        if (p.type_ == 1 && p.memory_) {
            const size_t base  = p.address_ & ~(kPage - 1);
            const int    flags = p.flags_ == 5   ? PROT_READ | PROT_EXEC
                                 : p.flags_ == 6 ? PROT_READ | PROT_WRITE
                                                 : PROT_READ;
            if (mprotect(lib.image_.data_ + base, Round(p.address_ + p.memory_) - base, flags)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Allocate a TLS template on first access and retain it until thread exit or unload.
 */
unsigned char* ThreadStorage(Library& lib) noexcept {
    int* key = MiniOSErrno();
    for (auto* block = lib.blocks_; block; block = block->next_) {
        if (block->thread_pointer_ == key) {
            return block->data_;
        }
    }
    const size_t alignment = lib.tls_.alignment_ < 16 ? 16 : lib.tls_.alignment_;
    const size_t bytes     = (lib.tls_.memory_ + alignment - 1) & ~(alignment - 1);
    auto*        block     = static_cast<TlsBlock*>(malloc(sizeof(TlsBlock)));
    if (!block) {
        return nullptr;
    }

    auto* data = static_cast<unsigned char*>(aligned_alloc(alignment, bytes));
    if (!data) {
        free(block);
        return nullptr;
    }
    if (lib.tls_.bytes_) {
        __builtin_memcpy(data, lib.image_.data_ + lib.tls_.address_, lib.tls_.bytes_);
    }
    __builtin_memset(data + lib.tls_.bytes_, 0, bytes - lib.tls_.bytes_);
    *block      = {lib.blocks_, key, data};
    lib.blocks_ = block;
    return data;
}

/**
 * @brief Remove a thread's instances, or all instances on final unload.
 */
void DropStorage(Library& lib, int* key) noexcept {
    auto** link = &lib.blocks_;
    while (*link) {
        auto* block = *link;
        if (!key || block->thread_pointer_ == key) {
            *link = block->next_;
            free(block->data_);
            free(block);
        } else {
            link = &block->next_;
        }
    }
}

/**
 * @brief Roll back dependency references even for a partially relocated library.
 */
void Destroy(Library* lib) noexcept {
    while (lib->bindings_) {
        auto* binding  = lib->bindings_;
        lib->bindings_ = binding->next_;
        free(binding);
    }
    DropStorage(*lib, nullptr);
    while (lib->direct_) {
        Release(lib->scope_[--lib->direct_]);
    }
    free(lib->scope_);
    if (lib->image_.data_) {
        munmap(lib->image_.data_, lib->image_.size_);
    }
    free(lib);
}

void Release(Library* lib) noexcept {
    if (!--lib->references_) {
        auto** link = &g_loaded;
        while (*link != lib) {
            link = &(*link)->next_;
        }
        *link = lib->next_;
        Destroy(lib);
    }
}

/**
 * @brief Reject cycles before opening a file and cap recursion on the small native stack.
 */
Library* Acquire(const char* path, Library* parent, bool pie) noexcept {
    size_t depth = 0;
    for (auto* node = parent; node; node = node->loading_parent_) {
        if (++depth >= 8 || MatchesText(node->path_, path)) {
            return nullptr;
        }
    }
    size_t length = 0;
    while (length < 255 && path[length]) {
        ++length;
    }
    if (!length || path[length]) {
        return nullptr;
    }
    for (auto* lib = g_loaded; lib; lib = lib->next_) {
        if (MatchesText(path, lib->path_)) {
            ++lib->references_;
            return lib;
        }
    }
    int         fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st{};
    void*       bytes = MAP_FAILED;
    if (fd >= 0) {
        if (!fstat(fd, &st) && st.st_size >= 64 && st.st_size <= static_cast<off_t>(kMaxImage)) {
            bytes = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        }
        close(fd);
    }
    if (bytes == MAP_FAILED) {
        return nullptr;
    }

    auto* lib = static_cast<Library*>(calloc(1, sizeof(Library)));
    if (lib) {
        __builtin_memcpy(lib->path_, path, length + 1);
        lib->loading_parent_ = parent;
        if (!Load(
                *lib, {static_cast<unsigned char*>(bytes), static_cast<size_t>(st.st_size)}, pie)) {
            Destroy(lib);
            lib = nullptr;
        } else {
            lib->loading_parent_ = nullptr;
            lib->references_     = 1;
            lib->next_           = g_loaded;
            g_loaded             = lib;
        }
    }
    munmap(bytes, st.st_size);
    return lib;
}

}  // namespace

extern "C" uintptr_t MiniOSTlsOffset(TlsBinding<Library>* binding) noexcept {
    pthread_mutex_lock(&g_lock);
    auto* storage = ThreadStorage(*binding->owner_);
    pthread_mutex_unlock(&g_lock);
    if (!storage) {
        _exit(127);
    }
    return reinterpret_cast<uintptr_t>(storage + binding->offset_) -
           reinterpret_cast<uintptr_t>(MiniOSErrno());
}

extern "C" void MiniOSReleaseDynamicTls() noexcept {
    pthread_mutex_lock(&g_lock);
    for (auto* lib = g_loaded; lib; lib = lib->next_) {
        DropStorage(*lib, MiniOSErrno());
    }
    pthread_mutex_unlock(&g_lock);
}

extern "C" int MiniOSRunPie(const char* path, int argc, char** argv, char** envp) noexcept {
    auto* lib = Acquire(path, nullptr, true);
    if (!lib) {
        return 127;
    }
    using Entry = int (*)(int, char**, char**);
    return reinterpret_cast<Entry>(lib->image_.data_ + lib->entry_)(argc, argv, envp);
}

extern "C" char* dlerror() noexcept {
    const char* message = Error();
    Error()             = nullptr;
    return const_cast<char*>(message);
}

extern "C" void* dlopen(const char* path, int flags) noexcept {
    pthread_mutex_lock(&g_lock);
    auto* lib = path && flags == RTLD_NOW ? Acquire(path, nullptr, false) : nullptr;
    if (lib) {
        ++lib->opens_;
    } else {
        Error() = "unable to open or relocate AArch64 shared object";
    }
    pthread_mutex_unlock(&g_lock);
    return lib;
}

extern "C" void* dlsym(void* handle, const char* name) noexcept {
    pthread_mutex_lock(&g_lock);
    void* found = nullptr;
    for (Library* lib = g_loaded; lib; lib = lib->next_) {
        if (lib != handle || !lib->opens_ || !name) {
            continue;
        }
        Library* owner = nullptr;
        if (const Symbol* symbol = Lookup(*lib, name, owner)) {
            auto* base = (symbol->info_ & 15) == 6 ? ThreadStorage(*owner) : owner->image_.data_;
            if (base) {
                found = base + symbol->address_;
            }
        }
        break;
    }
    pthread_mutex_unlock(&g_lock);
    if (!found) {
        Error() = "symbol not found in open library";
    }
    return found;
}

extern "C" int dlclose(void* handle) noexcept {
    pthread_mutex_lock(&g_lock);
    for (auto* lib = g_loaded; lib; lib = lib->next_) {
        if (lib == handle && lib->opens_) {
            --lib->opens_;
            Release(lib);
            pthread_mutex_unlock(&g_lock);
            return 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
    Error() = "library is not open";
    return -1;
}
