/**
 * @file main.cc
 * @brief Command line key management, file and string signatures.
 */

#include "seal.h"
#include "signed-string.h"

#include <array>

#include <cstdio>
#include <exception>
#include <stdexcept>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace XOS::Seal {
namespace {

/**
 * @brief Reads an exact byte string from standard input and emits only the result.
 * @param command Selected string operation.
 * @param key PEM path, unused for unverified extraction.
 * @return Zero on success or one for invalid input or failed authentication.
 * @throws std::exception On signing, allocation or stream failure.
 */
int RunString(const Path& command, const Path& key) {
#ifdef _WIN32
    /*
     * Preserve CRLF and embedded control bytes across Windows pipes.
     */
    if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1) {
        throw std::runtime_error("cannot switch to binary streams");
    }
#endif

    /*
     * Read until EOF without treating line endings or zero bytes as delimiters.
     */
    std::array<char, 8192> chunk;
    std::string            input;
    while (const auto count = std::fread(chunk.data(), 1, chunk.size(), stdin)) {
        input.append(chunk.data(), count);
    }
    if (std::ferror(stdin)) {
        throw std::runtime_error("cannot read standard input");
    }

    /*
     * Only the explicit preview command may release unauthenticated bytes.
     */
    std::optional<std::string> output;
    if (command == "sign-string") {
        output = SignedString::Sign(input, key);
    } else if (command == "extract-unverified") {
        output = SignedString::ExtractUnverified(input);
    } else {
        output = SignedString::VerifyAndExtract(input, key);
    }
    if (!output) {
        return 1;
    }

    /*
     * No newline or status text may become part of the returned data.
     */
    if (std::fwrite(output->data(), 1, output->size(), stdout) != output->size() ||
        std::fflush(stdout) != 0) {
        throw std::runtime_error("cannot write standard output");
    }
    return 0;
}

/**
 * @brief Dispatches commands without opening outputs before signing or verification.
 * @param count Number of native arguments including the program name.
 * @param args Borrowed process arguments.
 * @return Zero on success, one on mismatch or two for usage errors.
 * @throws std::exception On file, key or provider errors.
 */
int Run(int count, Path::value_type** args) {
    /*
     * Command names are ASCII on every platform.
     */
    const Path command = count > 1 ? Path(args[1]) : Path();
    if (count == 3 && (command == "sign-string" || command == "verify-string")) {
        return RunString(command, args[2]);
    }
    if (count == 2 && command == "extract-unverified") {
        return RunString(command, {});
    }
    if (count == 4 && command == "keygen") {
        GenerateKeyPair(args[2], args[3]);
    } else if (count == 4 && command == "sign") {
        SignFile(args[3], args[2]);
    } else if (count == 5 && command == "sign") {
        SignFile(args[3], args[2], args[4]);
    } else if (count == 5 && command == "verify") {
        return VerifyFile(args[3], args[2], args[4]) ? 0 : 1;
    } else {
        std::fputs(
            "seal keygen PRIVATE PUBLIC\n"
            "seal sign PRIVATE FILE [SIG]\n"
            "seal verify PUBLIC FILE SIG\n"
            "seal sign-string PRIVATE < text > token\n"
            "seal verify-string PUBLIC < token > text\n"
            "seal extract-unverified < token > preview\n"
            "sign writes FILE.sig by default. verify requires a binary SIG file.\n",
            stderr);
        return command == "--help" ? 0 : 2;
    }
    return 0;
}

}
}

#ifdef _WIN32
#define SEAL_ENTRY wmain
#else
#define SEAL_ENTRY main
#endif

/**
 * @brief Reports errors without disclosing key contents.
 * @param count Process argument count.
 * @param args Native argument array.
 * @return Command status or two on operational failure.
 */
int SEAL_ENTRY(int count, std::filesystem::path::value_type** args) {
    try {
        /*
         * Report failed checks separately from write errors.
         */
        const int status = XOS::Seal::Run(count, args);
        if (status == 1) {
            std::fputs("verification failed\n", stderr);
        }
        if (status == 0 && count >= 4) {
            std::puts("OK");
        }
        return status;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "seal: %s\n", error.what());
        return 2;
    }
}
