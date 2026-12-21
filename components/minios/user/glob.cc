/**
 * @file glob.cc
 * @brief Component-wise pathname expansion with one open stream per search.
 */

#include "user/include/glob.h"

#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fnmatch.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/stat.h"

#include <stdint.h>

namespace {

using ErrorHandler = int (*)(const char*, int);

/**
 * @brief Extends a caller's list without giving up completed matches on allocation failure.
 */
class Results {
public:

    /**
     * @brief Borrows the result descriptor for one call or one intermediate component.
     * @param paths Empty or previously completed result set.
     */
    explicit Results(glob_t& paths) noexcept : paths_(paths), capacity_(paths.gl_pathc) {
    }

    /**
     * @brief Joins one path and publishes it together with its terminator.
     * @param parent Prefix including its separators.
     * @param name Decoded literal component or matching entry.
     * @param slashes Number of trailing path separators.
     * @param flags Expansion options.
     * @param handler Optional callback for failed resolution.
     * @param verbatim True when no additional metadata lookup is needed.
     * @return Zero to continue or a glob error to stop.
     */
    int Add(
        const char*  parent,
        const char*  name,
        size_t       slashes,
        int          flags,
        ErrorHandler handler,
        bool         verbatim = false) noexcept {
        const size_t prefix = strlen(parent);
        const size_t length = strlen(name);
        if (prefix > SIZE_MAX - length - 2 || slashes > SIZE_MAX - prefix - length - 2) {
            return GLOB_NOSPACE;
        }
        auto* path = static_cast<char*>(malloc(prefix + length + slashes + 2));
        if (!path) {
            return GLOB_NOSPACE;
        }
        memcpy(path, parent, prefix);
        memcpy(path + prefix, name, length + 1);
        const size_t size = prefix + length;
        if (!verbatim) {
            /*
             * A final link is a match even if its target is absent. A following
             * separator instead requires resolution to an existing directory.
             */
            struct stat status{};
            if (slashes ? stat(path, &status) : lstat(path, &status)) {
                const int error  = errno;
                const int result = SearchError(path, error, flags, handler);
                free(path);
                return result;
            }
            if (slashes && !S_ISDIR(status.st_mode)) {
                free(path);
                return 0;
            }
            if (!slashes && (flags & GLOB_MARK) && size && path[size - 1] != '/') {
                bool directory = S_ISDIR(status.st_mode);
                if (S_ISLNK(status.st_mode)) {
                    if (!stat(path, &status)) {
                        directory = S_ISDIR(status.st_mode);
                    } else if (const int error = SearchError(path, errno, flags, handler)) {
                        free(path);
                        return error;
                    }
                }
                if (directory) {
                    slashes = 1;
                }
            }
        }
        memset(path + size, '/', slashes);
        path[size + slashes] = '\0';
        if (paths_.gl_pathc == capacity_ && !Grow()) {
            free(path);
            return GLOB_NOSPACE;
        }
        const auto slot           = paths_.gl_offs + paths_.gl_pathc++;
        paths_.gl_pathv[slot]     = path;
        paths_.gl_pathv[slot + 1] = nullptr;
        return 0;
    }

    /**
     * @brief Reports traversal failures while treating absent components as nonmatches.
     * @param path Path involved in the search.
     * @param error Saved filesystem error.
     * @param flags Expansion options.
     * @param handler Optional error callback.
     * @return Zero to skip, GLOB_NOSPACE on exhaustion or GLOB_ABORTED to stop.
     */
    static int SearchError(const char* path, int error, int flags, ErrorHandler handler) noexcept {
        if (error == ENOENT || error == ENOTDIR) {
            return 0;
        }
        if ((handler && handler(path, error)) || (flags & GLOB_ERR)) {
            return GLOB_ABORTED;
        }
        return error == ENOMEM ? GLOB_NOSPACE : 0;
    }

private:

    /**
     * @brief Owned strings and pointer vector returned to the caller.
     */
    glob_t& paths_;

    /**
     * @brief Usable entries excluding offsets and the null sentinel.
     */
    size_t capacity_;

    /**
     * @brief Grows the vector geometrically and initializes any leading slots.
     * @return False when the byte count overflows or storage cannot be acquired.
     */
    bool Grow() noexcept {
        constexpr size_t limit = SIZE_MAX / sizeof(char*);
        if (paths_.gl_offs >= limit - 1 || capacity_ >= limit - paths_.gl_offs - 1) {
            return false;
        }
        const size_t available = limit - paths_.gl_offs - 1;
        const size_t target    = capacity_ ? capacity_ * 2 : 4;
        const size_t next      = target < available ? target : available;
        auto**       vector    = static_cast<char**>(
            realloc(paths_.gl_pathv, (paths_.gl_offs + next + 1) * sizeof(char*)));
        if (!vector) {
            return false;
        }
        if (!capacity_) {
            memset(vector, 0, paths_.gl_offs * sizeof(char*));
        }
        paths_.gl_pathv = vector;
        capacity_       = next;
        return true;
    }
};

/**
 * @brief Scans one parent and releases its stream on success and every failure path.
 * @param output Destination for matching paths.
 * @param parent Directory prefix including separators, empty for current directory.
 * @param pattern Single encoded component.
 * @param slashes Following separator count.
 * @param flags Expansion options.
 * @param handler Optional traversal error callback.
 * @return Zero or the first fatal glob error.
 */
int Scan(
    Results&     output,
    const char*  parent,
    const char*  pattern,
    size_t       slashes,
    int          flags,
    ErrorHandler handler) noexcept {
    const char* directory = *parent ? parent : ".";
    DIR*        stream    = opendir(directory);
    if (!stream) {
        return Results::SearchError(directory, errno, flags, handler);
    }
    const int options = FNM_PERIOD | ((flags & GLOB_NOESCAPE) ? FNM_NOESCAPE : 0);
    int       result  = 0;
    while (!result) {
        errno               = 0;
        const dirent* entry = readdir(stream);
        if (!entry) {
            if (errno) {
                result = Results::SearchError(directory, errno, flags, handler);
            }
            break;
        }
        const char* name = entry->d_name;
        if (strcmp(name, ".") && strcmp(name, "..") && !fnmatch(pattern, name, options)) {
            /*
             * The stream already proves existence. Resolve metadata only when
             * a directory is required or its name may need a trailing slash.
             */
            result =
                output.Add(parent, name, slashes, flags, handler, !slashes && !(flags & GLOB_MARK));
        }
    }
    static_cast<void>(closedir(stream));
    return result;
}

/**
 * @brief Identifies unescaped operators and decodes components needing no directory scan.
 * @param component Writable pattern segment.
 * @param escape True when a backslash quotes the next character.
 * @return True if the original segment must be matched with fnmatch.
 */
bool Prepare(char* component, bool escape) noexcept {
    for (const char* cursor = component; *cursor; ++cursor) {
        if (escape && *cursor == '\\' && cursor[1]) {
            ++cursor;
        } else if (*cursor == '*' || *cursor == '?' || *cursor == '[') {
            return true;
        }
    }
    if (escape) {
        char* write = component;
        while (*component) {
            if (*component == '\\' && component[1]) {
                ++component;
            }
            *write++ = *component++;
        }
        *write = '\0';
    }
    return false;
}

/**
 * @brief Expands levels iteratively so path depth does not consume thread stack space.
 * @param pattern Mutable copy of the original pattern.
 * @param flags Expansion options.
 * @param handler Optional traversal error callback.
 * @param matches Output for the final component only.
 * @return Zero or a glob error, leaving completed final matches intact.
 */
int Expand(char* pattern, int flags, ErrorHandler handler, glob_t& matches) noexcept {
    const bool escape = !(flags & GLOB_NOESCAPE);
    if (escape) {
        /*
         * An escaped slash still separates components. Preserve all other
         * escapes until the individual component has been classified.
         */
        char* output = pattern;
        for (const char* read = pattern; *read; ++read) {
            if (*read == '\\' && read[1]) {
                if (read[1] != '/') {
                    *output++ = '\\';
                }
                ++read;
            }
            *output++ = *read;
        }
        *output = '\0';
    }

    char*      segment = pattern + strspn(pattern, "/");
    const bool root    = segment != pattern;
    if (!*segment) {
        return root ? Results(matches).Add("", pattern, 0, flags, handler) : 0;
    }
    glob_t parents{};
    int    error = 0;
    if (root) {
        error = Results(parents).Add("", "", segment - pattern, flags, handler, true);
    }
    while (*segment && !error) {
        char*        end     = segment + strcspn(segment, "/");
        const size_t slashes = strspn(end, "/");
        char*        next    = end + slashes;
        *end                 = '\0';
        const bool   scan    = Prepare(segment, escape);
        glob_t       children{};
        Results      output(*next ? children : matches);
        const size_t count = parents.gl_pathc ? parents.gl_pathc : 1;
        for (size_t i = 0; i < count && !error; ++i) {
            const char* parent = parents.gl_pathc ? parents.gl_pathv[i] : "";
            error              = scan ? Scan(output, parent, segment, slashes, flags, handler)
                                      : output.Add(parent, segment, slashes, flags, handler);
        }
        globfree(&parents);
        parents = children;
        if (!parents.gl_pathc) {
            break;
        }
        segment = next;
    }
    globfree(&parents);
    return error;
}

/**
 * @brief Restores a max heap after replacing its root.
 * @param paths Slice of this call's matches.
 * @param index Root of the affected subtree.
 * @param count Number of unsorted paths.
 */
void Sift(char** paths, size_t index, size_t count) noexcept {
    char* value = paths[index];
    while (index < count / 2) {
        size_t child = 2 * index + 1;
        if (child + 1 < count && strcoll(paths[child], paths[child + 1]) < 0) {
            ++child;
        }
        if (strcoll(value, paths[child]) >= 0) {
            break;
        }
        paths[index] = paths[child];
        index        = child;
    }
    paths[index] = value;
}

}  // namespace

/**
 * @brief Expands a pathname and sorts only this call's newly generated paths.
 * @param pattern Original pattern retained for GLOB_NOCHECK.
 * @param flags Expansion, quoting and ordering options.
 * @param errfunc Optional traversal error callback.
 * @param pglob Output descriptor or previous results for GLOB_APPEND.
 * @return Zero on success or a glob error with any partial results preserved.
 */
extern "C" int glob(const char* pattern, int flags, ErrorHandler errfunc, glob_t* pglob) noexcept {
    if (!(flags & GLOB_APPEND)) {
        pglob->gl_pathc = 0;
        pglob->gl_pathv = nullptr;
        if (!(flags & GLOB_DOOFFS)) {
            pglob->gl_offs = 0;
        }
    }
    const size_t start = pglob->gl_pathc;
    char*        copy  = strdup(pattern);
    if (!copy) {
        return GLOB_NOSPACE;
    }
    int error = Expand(copy, flags, errfunc, *pglob);
    free(copy);
    size_t count = pglob->gl_pathc - start;
    if (!count && !error) {
        return flags & GLOB_NOCHECK ? Results(*pglob).Add("", pattern, 0, flags, errfunc, true)
                                    : GLOB_NOMATCH;
    }
    if (!(flags & GLOB_NOSORT) && count > 1) {
        char** paths = pglob->gl_pathv + pglob->gl_offs + start;
        for (size_t i = count / 2; i; --i) {
            Sift(paths, i - 1, count);
        }
        while (--count) {
            char* top    = paths[0];
            paths[0]     = paths[count];
            paths[count] = top;
            Sift(paths, 0, count);
        }
    }
    return error;
}

/**
 * @brief Releases the full list, including partial results, without changing errno.
 * @param pglob Descriptor returned by glob.
 */
extern "C" void globfree(glob_t* pglob) noexcept {
    const int saved = errno;
    for (size_t i = 0; i < pglob->gl_pathc; ++i) {
        free(pglob->gl_pathv[pglob->gl_offs + i]);
    }
    free(pglob->gl_pathv);
    *pglob = {};
    errno  = saved;
}
