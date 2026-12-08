/**
 * @file aes-gcm.cc
 * @brief Implements AES forward rounds and GCM using FIPS 197 and NIST SP 800-38D.
 */

#include "aes-gcm.h"

#include <algorithm>
#include <array>
#include <bit>

namespace XOS::Memberlist::Detail {

namespace {

// AES block width, GCM tag width and schedule capacity for AES-256.
constexpr std::size_t kBlockSize = 16;
constexpr std::size_t kTagSize   = 16;
constexpr std::size_t kSchedule  = 240;

/**
 * @brief Stores AES state or a 128-bit GCM block in wire order.
 */
using Block = std::array<std::uint8_t, kBlockSize>;

/**
 * @brief Stores enough AES round keys for all supported key lengths.
 */
using RoundKeys = std::array<std::uint8_t, kSchedule>;

/**
 * @brief Multiplies an AES field element by x without a lookup table.
 * @param value Field element to double.
 * @return Reduced product under the AES polynomial.
 */
std::uint8_t DoubleByte(std::uint8_t value) {
    return static_cast<std::uint8_t>((value << 1) ^ (0x1b & -(value >> 7)));
}

/**
 * @brief Multiplies two GF(2^8) elements with a fixed instruction path.
 * @param left First field element.
 * @param right Second field element.
 * @return Reduced product in the AES field.
 */
std::uint8_t FieldByte(std::uint8_t left, std::uint8_t right) {
    std::uint8_t result = 0;
    for (unsigned bit = 0; bit < 8; ++bit) {
        result ^= static_cast<std::uint8_t>(left & -(right & 1));
        left = DoubleByte(left);
        right >>= 1;
    }
    return result;
}

/**
 * @brief Implements SubBytes as an inversion and affine transformation.
 * @param byte Input AES state byte.
 * @return Substitution byte without secret-indexed memory access.
 */
std::uint8_t Substitute(std::uint8_t byte) {
    // The exponentiation chain uses x^254, with zero mapping to zero before the affine step.
    const auto p2      = FieldByte(byte, byte);
    const auto p3      = FieldByte(p2, byte);
    const auto p6      = FieldByte(p3, p3);
    const auto p12     = FieldByte(p6, p6);
    const auto p15     = FieldByte(p12, p3);
    const auto p30     = FieldByte(p15, p15);
    const auto p60     = FieldByte(p30, p30);
    const auto p120    = FieldByte(p60, p60);
    const auto p240    = FieldByte(p120, p120);
    const auto p252    = FieldByte(p240, p12);
    const auto inverse = FieldByte(p252, p2);
    return inverse ^ std::rotl(inverse, 1) ^ std::rotl(inverse, 2) ^ std::rotl(inverse, 3) ^
           std::rotl(inverse, 4) ^ 0x63;
}

/**
 * @brief Expands an AES key into sequential forward round keys.
 * @param key AES-128, AES-192 or AES-256 key.
 * @param rounds Number of AES rounds for this key.
 * @return Byte-indexed round keys.
 */
RoundKeys ExpandKey(std::span<const std::uint8_t> key, unsigned rounds) {
    RoundKeys schedule{};
    std::copy(key.begin(), key.end(), schedule.begin());
    std::uint8_t roundConstant = 1;
    for (std::size_t offset = key.size(); offset < kBlockSize * (rounds + 1); offset += 4) {
        std::array<std::uint8_t, 4> word;
        std::copy_n(schedule.begin() + offset - word.size(), word.size(), word.begin());
        if (offset % key.size() == 0) {
            std::rotate(word.begin(), word.begin() + 1, word.end());
            for (auto& byte : word) {
                byte = Substitute(byte);
            }
            word.front() ^= roundConstant;
            roundConstant = DoubleByte(roundConstant);
        } else if (key.size() == 32 && offset % key.size() == 16) {
            for (auto& byte : word) {
                byte = Substitute(byte);
            }
        }
        for (std::size_t index = 0; index < word.size(); ++index) {
            schedule[offset + index] = schedule[offset + index - key.size()] ^ word[index];
        }
    }
    return schedule;
}

/**
 * @brief Encrypts a single AES block with an expanded schedule.
 * @param input Plaintext block.
 * @param schedule Prepared forward round keys.
 * @param rounds Number of AES rounds.
 * @return Encrypted block.
 */
Block EncryptBlock(const Block& input, const RoundKeys& schedule, unsigned rounds) {
    Block state{};
    for (std::size_t index = 0; index < state.size(); ++index) {
        state[index] = input[index] ^ schedule[index];
    }
    for (unsigned round = 1; round <= rounds; ++round) {
        Block shifted{};
        for (unsigned column = 0; column < 4; ++column) {
            // AES stores columns contiguously and rotates row r left r places.
            const auto offset = column * 4;
            for (unsigned row = 0; row < 4; ++row) {
                shifted[offset + row] = Substitute(state[((column + row) & 3) * 4 + row]);
            }
            if (round != rounds) {
                const auto a   = shifted[offset];
                const auto b   = shifted[offset + 1];
                const auto c   = shifted[offset + 2];
                const auto d   = shifted[offset + 3];
                const auto sum = static_cast<std::uint8_t>(a ^ b ^ c ^ d);
                shifted[offset] ^= sum ^ DoubleByte(a ^ b);
                shifted[offset + 1] ^= sum ^ DoubleByte(b ^ c);
                shifted[offset + 2] ^= sum ^ DoubleByte(c ^ d);
                shifted[offset + 3] ^= sum ^ DoubleByte(d ^ a);
            }
        }
        for (std::size_t index = 0; index < state.size(); ++index) {
            state[index] = shifted[index] ^ schedule[round * kBlockSize + index];
        }
    }
    return state;
}

/**
 * @brief Converts a network-order GCM block to a high and low half.
 * @param block Input bytes.
 * @return Big-endian value of each half.
 */
std::array<std::uint64_t, 2> ReadHalves(const Block& block) {
    std::array<std::uint64_t, 2> halves{};
    for (std::size_t index = 0; index < block.size(); ++index) {
        halves[index / 8] = (halves[index / 8] << 8) | block[index];
    }
    return halves;
}

/**
 * @brief Packs the high and low half of a GCM block.
 * @param halves High and low values.
 * @return Bytes in network order.
 */
Block WriteHalves(const std::array<std::uint64_t, 2>& halves) {
    Block result{};
    for (std::size_t index = 0; index < result.size(); ++index) {
        result[index] = static_cast<std::uint8_t>(halves[index / 8] >> (56 - 8 * (index % 8)));
    }
    return result;
}

/**
 * @brief Adds a block to GHASH and multiplies by its hash subkey.
 * @param accumulator Current GHASH accumulator, mutated in place.
 * @param input Block to absorb.
 * @param key Hash subkey in network bit order.
 */
void HashBlock(Block& accumulator, const Block& input, const Block& key) {
    for (std::size_t index = 0; index < input.size(); ++index) {
        accumulator[index] ^= input[index];
    }
    const auto                   bits    = ReadHalves(accumulator);
    auto                         product = ReadHalves(key);
    std::array<std::uint64_t, 2> result{};
    for (const auto half : bits) {
        for (int bit = 63; bit >= 0; --bit) {
            const auto take = std::uint64_t{0} - ((half >> bit) & 1);
            result[0] ^= product[0] & take;
            result[1] ^= product[1] & take;
            const auto reduction = std::uint64_t{0} - (product[1] & 1);
            product[1]           = (product[1] >> 1) | (product[0] << 63);
            product[0]           = (product[0] >> 1) ^ (0xe100000000000000ULL & reduction);
        }
    }
    accumulator = WriteHalves(result);
}

/**
 * @brief Absorbs bytes into GHASH, padding only the last partial block.
 * @param hash Current accumulator.
 * @param input Bytes to authenticate.
 * @param hashKey AES encryption of the zero block.
 */
void HashData(Block& hash, std::span<const std::uint8_t> input, const Block& hashKey) {
    while (!input.empty()) {
        Block      block{};
        const auto count = std::min(block.size(), input.size());
        std::copy_n(input.begin(), count, block.begin());
        HashBlock(hash, block, hashKey);
        input = input.subspan(count);
    }
}

/**
 * @brief Builds the 96-bit-nonce initial GCM counter block.
 * @param nonce Transmitted IV.
 * @return J0 as defined by SP 800-38D.
 */
Block InitialCounter(std::span<const std::uint8_t, 12> nonce) {
    Block counter{};
    std::copy(nonce.begin(), nonce.end(), counter.begin());
    counter.back() = 1;
    return counter;
}

/**
 * @brief Encrypts or decrypts the payload via AES counter mode.
 * @param input Plaintext or ciphertext input.
 * @param initial Initial counter block to increment before first use.
 * @param schedule Expanded AES key.
 * @param rounds Number of AES rounds.
 * @return Bytes XORed with the AES counter stream.
 */
Bytes ApplyCounter(
    std::span<const std::uint8_t> input,
    const Block&                  initial,
    const RoundKeys&              schedule,
    unsigned                      rounds) {
    Bytes         output(input.size());
    auto          counter = initial;
    std::uint32_t index   = 2;
    for (std::size_t offset = 0; offset < input.size(); offset += counter.size()) {
        // Only the low 32 bits of the nonce-based counter advance.
        for (unsigned byte = 0; byte < 4; ++byte) {
            counter[12 + byte] = static_cast<std::uint8_t>(index >> (24 - byte * 8));
        }
        ++index;
        const auto mask  = EncryptBlock(counter, schedule, rounds);
        const auto count = std::min(mask.size(), input.size() - offset);
        for (std::size_t byte = 0; byte < count; ++byte) {
            output[offset + byte] = input[offset + byte] ^ mask[byte];
        }
    }
    return output;
}

/**
 * @brief Computes the untruncated GCM tag over associated data and ciphertext.
 * @param ciphertext Encrypted message.
 * @param aad Associated data.
 * @param initial Initial counter block.
 * @param schedule Expanded AES key.
 * @param rounds Number of AES rounds.
 * @return Authentication tag.
 */
Block MakeTag(
    std::span<const std::uint8_t> ciphertext,
    std::span<const std::uint8_t> aad,
    const Block&                  initial,
    const RoundKeys&              schedule,
    unsigned                      rounds) {
    Block      hash{};
    const auto hashKey = EncryptBlock({}, schedule, rounds);
    HashData(hash, aad, hashKey);
    HashData(hash, ciphertext, hashKey);
    const auto length = WriteHalves(
        {static_cast<std::uint64_t>(aad.size()) * 8,
         static_cast<std::uint64_t>(ciphertext.size()) * 8});
    HashBlock(hash, length, hashKey);
    const auto encryptedCounter = EncryptBlock(initial, schedule, rounds);
    for (std::size_t index = 0; index < hash.size(); ++index) {
        hash[index] ^= encryptedCounter[index];
    }
    return hash;
}

/**
 * @brief Validates the supported key widths and the GCM counter space.
 * @param key AES key.
 * @param size Ciphertext or plaintext length in bytes.
 * @return True when the key and counter can be used.
 */
bool IsValid(std::span<const std::uint8_t> key, std::size_t size) {
    return (key.size() == 16 || key.size() == 24 || key.size() == 32) && size <= 64 * 1024 * 1024;
}

}

/**
 * @brief Authenticates and encrypts a plaintext with AES-GCM.
 * @param key Key of 16, 24 or 32 bytes.
 * @param nonce Unique nonce used for this message.
 * @param input Plaintext source.
 * @param aad Associated data in transmission order.
 * @return Ciphertext and tag, or nullopt on invalid sizes.
 */
std::optional<Bytes> Seal(
    std::span<const std::uint8_t>     key,
    std::span<const std::uint8_t, 12> nonce,
    std::span<const std::uint8_t>     input,
    std::span<const std::uint8_t>     aad) {
    if (!IsValid(key, input.size())) {
        return std::nullopt;
    }
    const auto rounds   = static_cast<unsigned>(key.size() / 4 + 6);
    const auto schedule = ExpandKey(key, rounds);
    const auto initial  = InitialCounter(nonce);
    auto       output   = ApplyCounter(input, initial, schedule, rounds);
    const auto tag      = MakeTag(output, aad, initial, schedule, rounds);
    output.insert(output.end(), tag.begin(), tag.end());
    return output;
}

/**
 * @brief Validates a GCM tag before releasing any plaintext.
 * @param key Key of 16, 24 or 32 bytes.
 * @param nonce Packet nonce.
 * @param input Ciphertext and its authentication tag.
 * @param aad Associated data in transmission order.
 * @return Plaintext, or nullopt when input cannot be authenticated.
 */
std::optional<Bytes> Open(
    std::span<const std::uint8_t>     key,
    std::span<const std::uint8_t, 12> nonce,
    std::span<const std::uint8_t>     input,
    std::span<const std::uint8_t>     aad) {
    if (input.size() < kTagSize || !IsValid(key, input.size() - kTagSize)) {
        return std::nullopt;
    }
    const auto ciphertext  = input.first(input.size() - kTagSize);
    const auto receivedTag = input.last<kTagSize>();
    const auto rounds      = static_cast<unsigned>(key.size() / 4 + 6);
    const auto schedule    = ExpandKey(key, rounds);
    const auto initial     = InitialCounter(nonce);
    const auto tag         = MakeTag(ciphertext, aad, initial, schedule, rounds);

    // Compare every tag byte before branching on authentication.
    unsigned difference = 0;
    for (std::size_t index = 0; index < tag.size(); ++index) {
        difference |= tag[index] ^ receivedTag[index];
    }
    if (difference != 0) {
        return std::nullopt;
    }
    return ApplyCounter(ciphertext, initial, schedule, rounds);
}

}
