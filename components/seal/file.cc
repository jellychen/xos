/**
 * @file file.cc
 * @brief Path-based detached signing and verification.
 */

#include "seal.h"

#include "key-file.h"

#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace XOS::Seal {
namespace {

/**
 * @brief Reads an entire bounded input before parsing or modifying it.
 * @param path Input file name.
 * @param limit Maximum accepted byte count.
 * @return Owned file contents.
 * @throws std::exception On size, allocation or read failure.
 */
[[nodiscard]] Crypto::Bytes Read(const Path& path, std::uintmax_t limit) {
    /*
     * Size the buffer using the same stream used for reading.
     */
    std::ifstream        input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 0 || size > std::numeric_limits<std::streamsize>::max() ||
        static_cast<std::uintmax_t>(size) > limit) {
        throw std::runtime_error("unreadable or oversized input");
    }

    /*
     * Reject short reads and concurrent growth.
     */
    Crypto::Bytes bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if ((size && !input.read(reinterpret_cast<char*>(bytes.data()), size)) || input.peek() != EOF ||
        input.bad()) {
        throw std::runtime_error("incomplete or changing input");
    }
    return bytes;
}

/**
 * @brief Creates a key or signature without overwriting any existing file.
 * @param path New output in a trusted directory.
 * @param bytes Contents borrowed until close.
 * @throws std::exception On creation, write, permission or close failure.
 */
void Write(const Path& path, Crypto::ByteView bytes) {
    /*
     * Windows inherits the directory ACL. POSIX restricts access from creation.
     */
#ifdef _WIN32
    auto* stream = _wfopen(path.c_str(), L"wbx");
#else
    const int descriptor = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (descriptor < 0) {
        throw std::runtime_error("cannot create output, check permissions and existing files");
    }

    /*
     * Transfer the descriptor to stdio only on success.
     */
    auto* stream = fdopen(descriptor, "wb");
    if (!stream) {
        close(descriptor);
    }
#endif
    if (!stream) {
        throw std::runtime_error("cannot open new output");
    }

    /*
     * Always close the stream, including after a short write.
     */
    bool ok = bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), stream) == bytes.size();
    ok      = ok && std::fflush(stream) == 0;
    if (std::fclose(stream) != 0 || !ok) {
        throw std::runtime_error("output incomplete, discard the new file");
    }
}

/**
 * @brief PEM input limit in bytes for the fixed RSA profile.
 */
constexpr std::size_t kKeyLimit = 16384;

#ifdef _WIN32
// Reserve both names before writing either key. Roll back by handle so a failed
// attempt cannot delete a different file subsequently created at the same path.
class KeyOutput {
public:
    explicit KeyOutput(const Path& path)
        : handle_(CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr)) {
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw std::runtime_error("cannot create new key file");
        }
    }

    KeyOutput(const KeyOutput&) = delete;
    KeyOutput& operator=(const KeyOutput&) = delete;

    ~KeyOutput() {
        if (!committed_) {
            FILE_DISPOSITION_INFO disposition{TRUE};
            SetFileInformationByHandle(handle_, FileDispositionInfo, &disposition, sizeof(disposition));
        }
        CloseHandle(handle_);
    }

    void Store(Crypto::ByteView bytes) {
        DWORD written = 0;
        if (bytes.empty() || bytes.size() > kKeyLimit ||
            !WriteFile(handle_, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            written != bytes.size() || !FlushFileBuffers(handle_)) {
            throw std::runtime_error("cannot write complete key file");
        }
    }

    void Commit() noexcept { committed_ = true; }

private:
    HANDLE handle_;
    bool committed_ = false;
};
#endif

}

namespace Detail {

/**
 * @brief Reads a bounded private key without prompting for a password.
 * @param path Private key location.
 * @return Owned signing key.
 * @throws std::exception On read or decoding failure.
 */
[[nodiscard]] Crypto::KeyObject LoadPrivate(const Path& path) {
    return Crypto::CreatePrivateKey(Read(path, kKeyLimit));
}

/**
 * @brief Loads only the expected public PEM envelope.
 * @param path Trusted SPKI key location.
 * @return Owned verification key.
 * @throws std::exception On read or decoding failure.
 */
[[nodiscard]] Crypto::KeyObject LoadPublic(const Path& path) {
    /*
     * Require the public PEM envelope even though Crypto can derive a public key.
     */
    const auto pem = Read(path, kKeyLimit);
    if (pem.empty() || !std::string_view(reinterpret_cast<const char*>(pem.data()), pem.size())
                            .starts_with("-----BEGIN PUBLIC KEY-----")) {
        throw std::invalid_argument("expected a public key in SPKI PEM format");
    }

    return Crypto::CreatePublicKey(pem, "pem", "spki");
}

}

/**
 * @brief Creates a new unencrypted PEM pair in a trusted directory.
 * @param privateKey Private PKCS#8 PEM path.
 * @param publicKey Trusted public SPKI PEM path.
 * @throws std::exception On invalid input, existing output, I/O or cryptographic failure.
 */
void GenerateKeyPair(const Path& privateKey, const Path& publicKey) {
    /*
     * Avoid creating a partial pair for obvious path conflicts.
     */
    if (privateKey == publicKey || std::filesystem::exists(privateKey) ||
        std::filesystem::exists(publicKey)) {
        throw std::invalid_argument("choose two unused key paths");
    }

    /*
     * Export both keys before creating files.
     */
    const auto pair   = GenerateKeyPair();
    const auto secret = pair.private_key_.Export("pem", "pkcs8");
    const auto pem    = pair.public_key_.Export("pem", "spki");
#ifdef _WIN32
    KeyOutput privateOutput(privateKey);
    KeyOutput publicOutput(publicKey);
    privateOutput.Store(secret);
    publicOutput.Store(pem);
    privateOutput.Commit();
    publicOutput.Commit();
#else
    Write(privateKey, secret);
    Write(publicKey, pem);
#endif
}

/**
 * @brief Signs any file into a separate raw signature.
 * @param file Input file path.
 * @param privateKey Private PKCS#8 PEM path.
 * @param signature Detached signature path.
 * @throws std::exception On invalid input, existing output, I/O or cryptographic failure.
 */
void SignFile(const Path& file, const Path& privateKey, const Path& signature) {
    Write(signature, SignFile(file, Detail::LoadPrivate(privateKey)));
}

/**
 * @brief Checks a detached signature against the full file.
 * @param file Input file path.
 * @param publicKey Trusted public SPKI PEM path.
 * @param signature Detached signature path.
 * @return True on success. Any failure returns false.
 */
[[nodiscard]] bool
VerifyFile(const Path& file, const Path& publicKey, const Path& signature) noexcept {
    /*
     * Fail closed for missing inputs, invalid keys and provider errors.
     */
    try {
        return VerifyFile(file, Detail::LoadPublic(publicKey), signature);
    } catch (...) {
        return false;
    }
}

/**
 * @brief Creates an adjacent .sig file without changing the input.
 * @param file Input file path.
 * @param privateKey Private PKCS#8 PEM path.
 * @throws std::exception On input, signing or output failure.
 */
void SignFile(const Path& file, const Path& privateKey) {
    SignFile(file, privateKey, Path(file) += ".sig");
}

/**
 * @brief Checks the supplied binary signature using a public key held by the host.
 * @param file Input file path.
 * @param key Trusted RSA-3072 public key borrowed for this call.
 * @param signature Explicit path to the raw binary signature.
 * @return True only if the signature matches. All failures return false.
 */
[[nodiscard]] bool
VerifyFile(const Path& file, const Crypto::KeyObject& key, const Path& signature) noexcept {
    /*
     * Treat missing or malformed sidecars as verification failures.
     */
    try {
        return VerifyFile(file, key, Read(signature, kSignatureSize));
    } catch (...) {
        return false;
    }
}

}
