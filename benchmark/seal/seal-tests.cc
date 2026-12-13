/**
 * @file seal-tests.cc
 * @brief Detached signature checks for binary input and host-owned keys.
 */

#include "../../components/seal/seal.h"
#include "../../components/seal/signed-string.h"

/**
 * @brief Rejects wrong keys, modified bytes and invalid signature lengths.
 * @return Zero on success or the failing stage number.
 * @throws std::exception On allocation or provider failure.
 */
int main() {
    /*
     * Include embedded zeros and high bytes to detect text conversions.
     */
    const auto         keys      = XOS::Seal::GenerateKeyPair();
    const auto         other     = XOS::Seal::GenerateKeyPair();
    XOS::Crypto::Bytes data      = {0, 255, 13, 10, 0};
    auto               signature = XOS::Seal::Sign(data, keys.private_key_);
    if (!XOS::Seal::Verify(data, keys.public_key_, signature) ||
        XOS::Seal::Verify(data, other.public_key_, signature)) {
        return 1;
    }

    /*
     * Change the payload and the signature independently.
     */
    data.front() ^= 1;
    if (XOS::Seal::Verify(data, keys.public_key_, signature)) {
        return 2;
    }
    data.front() ^= 1;
    signature.back() ^= 1;
    if (XOS::Seal::Verify(data, keys.public_key_, signature)) {
        return 3;
    }

    /*
     * Neither truncation nor an extra byte is a valid signature encoding.
     */
    signature.back() ^= 1;
    signature.push_back(0);
    if (XOS::Seal::Verify(data, keys.public_key_, signature)) {
        return 4;
    }
    signature.resize(signature.size() - 2);
    if (XOS::Seal::Verify(data, keys.public_key_, signature)) {
        return 5;
    }

    /*
     * Exercise empty, UTF-8 and embedded NUL messages with unrelated keys.
     */
    using XOS::Seal::SignedString;
    for (const auto text :
         {std::string_view{}, std::string_view("你好.世界"), std::string_view("A\0B", 3)}) {
        /*
         * A valid empty message must remain distinct from failed verification.
         */
        const auto token = SignedString::Sign(text, keys.private_key_);
        if (!SignedString::Verify(token, keys.public_key_) ||
            SignedString::VerifyAndExtract(token, keys.public_key_) != text ||
            SignedString::ExtractUnverified(token) != text ||
            SignedString::VerifyAndExtract(token, other.public_key_)) {
            return 6;
        }

        /*
         * A damaged signature may still allow a preview, never a trusted result.
         */
        auto damaged   = token;
        damaged.back() = damaged.back() == 'A' ? 'B' : 'A';
        if (SignedString::VerifyAndExtract(damaged, keys.public_key_) ||
            SignedString::ExtractUnverified(damaged) != text ||
            SignedString::ExtractUnverified(token + ".")) {
            return 7;
        }
    }
    return 0;
}
