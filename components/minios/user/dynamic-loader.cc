/**
 * @file dynamic-loader.cc
 * @brief Eager local ELF64 loading for self-contained AArch64 shared objects.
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
    Library* next_;
    unsigned references_;
    char     path_[256];
    Span     image_;
    Symbol*  symbols_;
    size_t   count_;
    char*    strings_;
    size_t   bytes_;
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

/**
 * @brief Applies only AArch64 data and jump-slot relocations to writable segments.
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
        if (!type) {
            continue;
        }
        auto* output = lib.image_.At<uint64_t>(entry.target_);
        if (!output || !Contains(plan, count, entry.target_, sizeof(*output), 2)) {
            return false;
        }
        const unsigned index = entry.info_ >> 32;
        uint64_t       value = reinterpret_cast<uintptr_t>(lib.image_.data_);
        if (type == 1027 && !index) {
            // R_AARCH64_RELATIVE uses the load bias alone.
        } else if ((type == 257 || type == 1025 || type == 1026) && index < lib.count_) {
            const auto& symbol = lib.symbols_[index];
            if (!symbol.section_ || symbol.address_ >= lib.image_.size_ ||
                (symbol.info_ & 15) > 2) {
                return false;
            }
            value += symbol.address_;
        } else {
            return false;
        }
        *output = value + entry.addend_;
    }
    return true;
}

/**
 * @brief Validates the dynamic table, resolves local symbols and seals all load segments.
 */
bool Load(Library& lib, Span file) noexcept {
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
    const Program* dynamic = nullptr;
    size_t         size    = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto& p = plan[i];
        if (p.type_ == 2) {
            dynamic = &p;
        }
        if (p.type_ == 3 || p.type_ == 7) {
            return false;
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
        // Dependencies, constructors, REL/RELR and text relocations need other loader stages.
        if (tag == 1 || tag == 12 || tag == 13 || tag == 17 || tag == 22 || tag == 25 ||
            tag == 26 || tag == 32 || tag == 36) {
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
 * @brief Drops partially built or fully loaded library storage.
 */
void Destroy(Library* lib) noexcept {
    if (lib->image_.data_) {
        munmap(lib->image_.data_, lib->image_.size_);
    }
    free(lib);
}

}  // namespace

extern "C" char* dlerror() noexcept {
    const char* message = Error();
    Error()             = nullptr;
    return const_cast<char*>(message);
}

extern "C" void* dlopen(const char* path, int flags) noexcept {
    if (!path || flags != RTLD_NOW) {
        Error() = "a library path and RTLD_NOW are required";
        return nullptr;
    }
    size_t length = 0;
    while (path[length] && length < 255) {
        ++length;
    }
    if (!length || path[length]) {
        Error() = "invalid library path";
        return nullptr;
    }
    pthread_mutex_lock(&g_lock);
    for (auto* lib = g_loaded; lib; lib = lib->next_) {
        if (MatchesText(path, lib->path_)) {
            ++lib->references_;
            pthread_mutex_unlock(&g_lock);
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
    Library* lib = nullptr;
    if (bytes != MAP_FAILED) {
        lib = static_cast<Library*>(calloc(1, sizeof(Library)));
        if (lib &&
            !Load(*lib, {static_cast<unsigned char*>(bytes), static_cast<size_t>(st.st_size)})) {
            Destroy(lib);
            lib = nullptr;
        }
        munmap(bytes, st.st_size);
    }
    if (!lib) {
        Error() = "unable to open or relocate AArch64 shared object";
    } else {
        __builtin_memcpy(lib->path_, path, length + 1);
        lib->references_ = 1;
        lib->next_       = g_loaded;
        g_loaded         = lib;
    }
    pthread_mutex_unlock(&g_lock);
    return lib;
}

extern "C" void* dlsym(void* handle, const char* name) noexcept {
    pthread_mutex_lock(&g_lock);
    void* found = nullptr;
    for (Library* lib = g_loaded; lib; lib = lib->next_) {
        if (lib != handle || !name) {
            continue;
        }
        for (size_t i = 1; i < lib->count_; ++i) {
            const Symbol& symbol = lib->symbols_[i];
            if (symbol.section_ && symbol.info_ >> 4 && (symbol.info_ & 15) <= 2 &&
                (symbol.visibility_ & 3) != 2 && symbol.name_ < lib->bytes_ &&
                symbol.address_ < lib->image_.size_ &&
                MatchesText(name, lib->strings_ + symbol.name_)) {
                found = lib->image_.data_ + symbol.address_;
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (!found) {
        Error() = "symbol not found in open library";
    }
    return found;
}

extern "C" int dlclose(void* handle) noexcept {
    pthread_mutex_lock(&g_lock);
    Library** link = &g_loaded;
    while (*link && *link != handle) {
        link = &(*link)->next_;
    }
    Library* lib = *link;
    if (lib && !--lib->references_) {
        *link = lib->next_;
        Destroy(lib);
    }
    pthread_mutex_unlock(&g_lock);
    if (!lib) {
        Error() = "library is not open";
        return -1;
    }
    return 0;
}
