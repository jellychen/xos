/**
 * @file environment.cc
 * @brief Process environment updates with separate borrowed and owned storage.
 */

#include "user/include/errno.h"
#include "user/include/stdlib.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

/*
 * Only strings created by setenv are owned. The startup stack and putenv
 * buffers belong to the caller, including when it replaces environ directly.
 */
struct Owned {
    /**
     * @brief Next environment allocation owned by the library.
     */
    Owned* next_;

    /**
     * @brief Storage for the environment assignment.
     */
    size_t bytes_;
};

constinit Owned* g_owned    = nullptr;
constinit char** g_vector   = nullptr;
constinit size_t g_capacity = 0;

size_t NameLength(const char* name) noexcept {
    size_t size = 0;
    while (name && name[size] && name[size] != '=') {
        ++size;
    }
    return size;
}

bool Matches(const char* entry, const char* name, size_t size) noexcept {
    for (size_t i = 0; i < size; ++i) {
        if (entry[i] != name[i]) {
            return false;
        }
    }
    return entry[size] == '=';
}

int Fail(int error) noexcept {
    errno = error;
    return -1;
}

bool Contains(const Owned& node, const char* value) noexcept {
    return reinterpret_cast<uintptr_t>(value) - reinterpret_cast<uintptr_t>(&node + 1) <
           node.bytes_;
}

/**
 * @brief A putenv buffer can itself be a substring returned by getenv.
 */
void Release(char* value) noexcept {
    for (auto** link = &g_owned; *link; link = &(*link)->next_) {
        if (!Contains(**link, value)) {
            continue;
        }
        for (auto** entry = environ; entry && *entry; ++entry) {
            if (Contains(**link, *entry)) {
                return;
            }
        }
        auto* removed = *link;
        *link         = removed->next_;
        free(removed);
        return;
    }
}

/**
 * @brief Publish only after all required allocations have succeeded.
 */
int Install(char* text, size_t length) noexcept {
    size_t count = 0;
    while (environ && environ[count]) {
        if (Matches(environ[count], text, length)) {
            auto* previous = environ[count];
            environ[count] = text;
            if (previous != text) {
                Release(previous);
            }
            return 0;
        }
        ++count;
    }
    if (environ != g_vector || count + 2 > g_capacity) {
        const size_t capacity = count + 2 + count / 2;
        auto**       next     = static_cast<char**>(malloc(capacity * sizeof(char*)));
        if (!next) {
            return Fail(ENOMEM);
        }
        if (count) {
            __builtin_memcpy(next, environ, count * sizeof(char*));
        }
        auto** old = g_vector;
        environ = g_vector = next;
        g_capacity         = capacity;
        free(old);
    }
    environ[count + 1] = nullptr;
    environ[count]     = text;
    return 0;
}
}  // namespace

extern "C" int setenv(const char* name, const char* value, int overwrite) noexcept {
    const size_t length = NameLength(name);
    if (!length || name[length] || !value) {
        return Fail(EINVAL);
    }
    if (!overwrite && getenv(name)) {
        return 0;
    }
    size_t size = 0;
    while (value[size]) {
        ++size;
    }
    if (size > SIZE_MAX - sizeof(Owned) - length - 2) {
        return Fail(ENOMEM);
    }

    auto* node = static_cast<Owned*>(malloc(sizeof(Owned) + length + size + 2));
    if (!node) {
        return Fail(ENOMEM);
    }

    auto* text = reinterpret_cast<char*>(node + 1);
    __builtin_memcpy(text, name, length);
    text[length] = '=';
    __builtin_memcpy(text + length + 1, value, size + 1);
    if (Install(text, length)) {
        free(node);
        return Fail(ENOMEM);
    }
    *node   = {g_owned, length + size + 2};
    g_owned = node;
    return 0;
}

extern "C" int putenv(char* assignment) noexcept {
    const size_t length = NameLength(assignment);
    if (!length) {
        return Fail(EINVAL);
    }

    return assignment[length] ? Install(assignment, length) : unsetenv(assignment);
}

extern "C" int unsetenv(const char* name) noexcept {
    const size_t length = NameLength(name);
    if (!length || name[length]) {
        return Fail(EINVAL);
    }

    /*
     * Compare all names before releasing any storage. The name argument
     * may point into a value being removed.
     */
    size_t kept  = 0;
    size_t count = 0;
    for (; environ && environ[count]; ++count) {
        if (!Matches(environ[count], name, length)) {
            auto* entry     = environ[count];
            environ[count]  = environ[kept];
            environ[kept++] = entry;
        }
    }
    if (kept < count) {
        auto* first   = environ[kept];
        environ[kept] = nullptr;
        Release(first);
        for (size_t i = kept + 1; i < count; ++i) {
            Release(environ[i]);
            environ[i] = nullptr;
        }
    }
    return 0;
}

extern "C" int clearenv() noexcept {
    environ = nullptr;
    while (g_owned) {
        auto* node = g_owned;
        g_owned    = node->next_;
        free(node);
    }
    free(g_vector);
    g_vector   = nullptr;
    g_capacity = 0;
    return 0;
}
