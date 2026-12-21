/**
 * @file pattern-model.cc
 * @brief Compares the native matcher with a bounded exhaustive language model.
 */

#include "user/include/fnmatch.h"

#include <cstdio>

namespace {

/**
 * @brief Token spellings, input alphabet and maximum generated lengths.
 */
constexpr const char* kTokens[] =
    {"a", "A", ".", "/", "*", "?", "[!a]", "[[:digit:]]", "[A-C]", "\\*", "[.-1]"};
constexpr char     kBytes[] = "aA1./*\\";
constexpr unsigned kDepth   = 3;

/**
 * @brief Counts full comparisons, including empty input and all sixteen option combinations.
 */
unsigned g_checks = 0;

/**
 * @brief Computes one-character membership directly for the fixed token vocabulary.
 * @param token Index into the generation alphabet.
 * @param byte Input byte.
 * @param fold True for case-independent matches.
 * @return Predicted membership without using the matcher parser.
 */
bool Accept(unsigned token, char byte, bool fold) noexcept {
    switch (token) {
    case 0:  return byte == 'a' || (fold && byte == 'A');
    case 1:  return byte == 'A' || (fold && byte == 'a');
    case 2:  return byte == '.';
    case 3:  return byte == '/';
    case 5:  return true;
    case 6:  return byte != 'a' && (!fold || byte != 'A');
    case 7:  return byte >= '0' && byte <= '9';
    case 8:  return (byte >= 'A' && byte <= 'C') || (fold && byte >= 'a' && byte <= 'c');
    case 9:  return byte == '*';
    default: return byte >= '.' && byte <= '1';
    }
}

/**
 * @brief Enumerates all possible star partitions instead of using the production retry cursor.
 * @param tokens Unconsumed token sequence.
 * @param count Number of remaining tokens.
 * @param text Unconsumed candidate string.
 * @param flags Matching options.
 * @param leading True at the start of the string or a pathname component.
 * @return Whether at least one complete decomposition accepts the input.
 */
bool Predict(
    const unsigned* tokens,
    unsigned        count,
    const char*     text,
    int             flags,
    bool            leading = true) noexcept {
    if (!count) {
        return !*text;
    }
    const bool     path  = flags & FNM_PATHNAME;
    const unsigned token = *tokens;
    if (leading && *text == '.' && (flags & FNM_PERIOD) && token != 2) {
        return false;
    }
    if (token == 4 || (token == 9 && (flags & FNM_NOESCAPE))) {
        if (token == 9 && *text++ != '\\') {
            return false;
        }
        for (;;) {
            if (Predict(tokens + 1, count - 1, text, flags, false)) {
                return true;
            }
            if (!*text || (path && *text == '/')) {
                return false;
            }
            ++text;
        }
    }
    const bool slash = path && *text == '/';
    return *text && (!slash || token == 3) && Accept(token, *text, flags & FNM_CASEFOLD) &&
           Predict(tokens + 1, count - 1, text + 1, flags, slash);
}

/**
 * @brief Generates candidate strings and checks the return value for each flag set.
 * @param tokens Generated token indices.
 * @param count Length in tokens.
 * @param pattern Concatenated token spellings.
 * @param text Writable candidate buffer.
 * @param size Current candidate length.
 * @return False on the first disagreement.
 */
bool Strings(
    const unsigned* tokens,
    unsigned        count,
    const char*     pattern,
    char*           text,
    unsigned        size) noexcept {
    text[size] = '\0';
    for (int flags = 0; flags < 16; ++flags) {
        const int expected = Predict(tokens, count, text, flags) ? 0 : FNM_NOMATCH;
        const int actual   = fnmatch(pattern, text, flags);
        if (actual != expected) {
            std::printf(
                "pattern <%s> input <%s> flags %d expected %d got %d\n",
                pattern,
                text,
                flags,
                expected,
                actual);
            return false;
        }
        ++g_checks;
    }
    if (size < kDepth) {
        for (unsigned i = 0; kBytes[i]; ++i) {
            text[size] = kBytes[i];
            if (!Strings(tokens, count, pattern, text, size + 1)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Generates patterns as tokens, independent of the production expression parser.
 * @param tokens Writable token indices.
 * @param count Number already generated.
 * @param pattern Buffer for the expanded spelling.
 * @param size Length of the spelling in bytes.
 * @return True after all prefixes and their extensions pass.
 */
bool Patterns(unsigned* tokens, unsigned count, char* pattern, unsigned size) noexcept {
    char text[kDepth + 1];
    pattern[size] = '\0';
    if (!Strings(tokens, count, pattern, text, 0)) {
        return false;
    }
    if (count < kDepth) {
        for (unsigned i = 0; i < sizeof(kTokens) / sizeof(*kTokens); ++i) {
            tokens[count] = i;
            unsigned next = size;
            for (const char* token = kTokens[i]; *token; ++token) {
                pattern[next++] = *token;
            }
            if (!Patterns(tokens, count + 1, pattern, next)) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

/**
 * @brief Checks every pair of generated inputs and prints the number exercised.
 * @return Zero when the independent predictions agree.
 */
int main() {
    unsigned tokens[kDepth]{};
    char     pattern[kDepth * sizeof("[[:digit:]]") + 1]{};
    if (!Patterns(tokens, 0, pattern, 0)) {
        return 1;
    }
    std::printf("Pattern partitions: %u comparisons PASS\n", g_checks);
}
