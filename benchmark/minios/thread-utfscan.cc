/**
 * @file thread-utfscan.cc
 * @brief Wide assignments from UTF-8 strings and byte streams.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/locale.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/wchar.h"

namespace {

constexpr char kText[] = "\xe4\xb8\xad\xf0\x9f\x98\x80!";

/**
 * @brief Separates field width in characters from the number of input bytes.
 */
void Cycle() noexcept {
    int     count = -1;
    wchar_t word[4]{};
    char    next = 0;
    if (sscanf(kText, "%2ls%n%c", word, &count, &next) != 2 || word[0] != 0x4e2d ||
        word[1] != 0x1f600 || word[2] || count != 7 || next != '!' ||
        sscanf(kText, "%*lc%lc%n", word, &count) != 1 || word[0] != 0x1f600 || count != 7) {
        _exit(179);
    }
}

/**
 * @brief Keeps an entire nonmatching character available without seeking the source.
 */
void Scansets() noexcept {
    constexpr char kNeighbors[] = "\xe4\xb8\xad\xe4\xb8\xae!";
    wchar_t        word[4]{};
    wchar_t        next  = 0;
    int            count = -1;
    if (sscanf(kNeighbors, "%l[\u4e2d]%n%lc", word, &count, &next) != 2 || count != 3 ||
        word[0] != 0x4e2d || word[1] || next != 0x4e2e ||
        sscanf(kNeighbors, "%l[^\u4e2e]%n", word, &count) != 1 || count != 3 ||
        sscanf(kNeighbors, "%l[\u4e2c-\u4e2e]%n", word, &count) != 1 || count != 6 ||
        word[1] != 0x4e2e) {
        _exit(183);
    }

#if MINIOS_MODULE_memstream
    char  source[] = "\xe4\xb8\xad\xe4\xb8\xae!";
    auto* memory   = fmemopen(source, sizeof(source) - 1, "r");
    if (!memory || fscanf(memory, "%l[\u4e2d]%n", word, &count) != 1 || count != 3 ||
        ftell(memory) != 3 || fseek(memory, 0, SEEK_CUR) || fscanf(memory, "%lc", &next) != 1 ||
        next != 0x4e2e || fgetc(memory) != '!' || fclose(memory)) {
        _exit(186);
    }
#endif

    int descriptors[2]{};
    if (pipe(descriptors) || write(descriptors[1], kText, 8) != 8 || close(descriptors[1])) {
        _exit(184);
    }
    auto* input = fdopen(descriptors[0], "r");
    char  bytes[5]{};
    if (!input || setvbuf(input, nullptr, _IONBF, 0) ||
        fscanf(input, "%l[\u4e2d]%n", word, &count) != 1 || count != 3 ||
        ungetc('x', input) != 'x' || fgetc(input) != 'x' || fread(bytes, 1, 5, input) != 5 ||
        memcmp(bytes, kText + 3, 5) || fgetc(input) != EOF || !feof(input) || fclose(input)) {
        _exit(185);
    }
}

}  // namespace

/**
 * @brief Checks allocated fields, invalid tails and stream position after a multibyte match.
 */
extern "C" [[noreturn]] void _start() noexcept {
    wchar_t* word  = nullptr;
    int      count = -1;
    if (!setlocale(LC_CTYPE, "C.UTF-8") || sscanf(kText, "%ml[^!]%n", &word, &count) != 1 ||
        count != 7 || !word || word[0] != 0x4e2d || word[1] != 0x1f600 || word[2]) {
        _exit(180);
    }
    free(word);
    word           = nullptr;
    wchar_t letter = L'!';
    char    first  = 0;
    if (sscanf("\xff", "%lc", &letter) != EOF || errno != EILSEQ || letter != L'!' ||
        sscanf("\xf0\x9f", "%mls", &word) != EOF || errno != EILSEQ || word ||
        sscanf("x\xc0", "%c%lc", &first, &letter) != 1 || errno != EILSEQ || first != 'x') {
        _exit(181);
    }

    constexpr char kPath[] = "/utfscan";
    auto*          stream  = fopen(kPath, "w+");
    wchar_t        pair[2]{};
    if (!stream || fwrite(kText, 1, 8, stream) != 8 || fseek(stream, 0, SEEK_SET) ||
        fscanf(stream, "%2lc%n", pair, &count) != 1 || count != 7 || pair[0] != 0x4e2d ||
        pair[1] != 0x1f600 || fgetc(stream) != '!' || fclose(stream) || unlink(kPath)) {
        _exit(182);
    }
    Scansets();
    MeasureCycles("utfscan", Cycle);
    _exit(80);
}
