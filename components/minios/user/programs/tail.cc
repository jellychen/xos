/**
 * @file tail.cc
 * @brief Streams a suffix of lines through a demand-grown circular list.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/program-io.h"

namespace {

/**
 * @brief One reusable, length-delimited line including any embedded zeroes.
 */
struct Line {
    /**
     * @brief Next oldest node in the circular list.
     */
    Line* next_;

    /**
     * @brief Storage grown by getline and released after output.
     */
    char* data_;

    /**
     * @brief Allocated byte capacity.
     */
    size_t capacity_;

    /**
     * @brief Actual data length excluding the extra terminator.
     */
    size_t length_;
};

/**
 * @brief Retains only the requested suffix and releases every allocation on failure.
 */
bool Suffix(FILE* file, unsigned long count) noexcept {
    Line*  last     = nullptr;
    size_t used     = 0;
    char*  data     = nullptr;
    size_t capacity = 0;
    bool   success  = true;
    while (count) {
        const auto length = getline(&data, &capacity, file);
        if (length < 0) {
            success = feof(file) && !ferror(file);
            break;
        }
        if (used < count) {
            auto* node = static_cast<Line*>(calloc(1, sizeof(Line)));
            if (!node) {
                success = false;
                break;
            }
            node->next_ = last ? last->next_ : node;
            if (last) {
                last->next_ = node;
            }
            last = node;
            ++used;
        } else {
            last = last->next_;
        }

        /*
         * Swap out the oldest allocation for reuse on the next input line.
         * EOF must not overwrite the oldest retained line.
         */
        char*      spare = last->data_;
        const auto size  = last->capacity_;
        last->data_      = data;
        last->capacity_  = capacity;
        last->length_    = length;
        data             = spare;
        capacity         = size;
    }
    free(data);
    while (used) {
        auto* current = last->next_;
        last->next_   = current->next_;
        success       = success && XOS::MiniOS::User::WriteAll(1, current->data_, current->length_);
        free(current->data_);
        free(current);
        --used;
    }
    return success;
}

}  // namespace

/**
 * @brief Selects the final ten lines by default and supports a nonnegative -n count.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    int           index = 1;
    unsigned long count = 10;
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] == 'n') {
        const char* number = argv[index++] + 2;
        if (!*number && index < argc) {
            number = argv[index++];
        }
        char* end = nullptr;
        errno     = 0;
        count     = strtoul(number, &end, 10);
        if (errno || *end || *number < '0' || *number > '9') {
            static_cast<void>(XOS::MiniOS::User::Print(2, "usage: tail [-n NUMBER] [FILE]\n"));
            return 2;
        }
    }
    if (index < argc && MatchesText(argv[index], "--")) {
        ++index;
    }
    if (argc - index > 1) {
        return 2;
    }
    const auto* name = index == argc ? "-" : argv[index];
    FILE*       file = MatchesText(name, "-") ? stdin : fopen(name, "r");
    if (!file || !Suffix(file, count)) {
        XOS::MiniOS::User::ReportPathError("tail", name, errno);
        if (file && file != stdin) {
            fclose(file);
        }
        return 1;
    }
    return file != stdin && fclose(file) ? 1 : 0;
}
