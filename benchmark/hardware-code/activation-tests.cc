/**
 * @file activation-tests.cc
 * @brief Tests real issuer signatures against isolated simulated machine and key states.
 */

#include "../../components/hardware-code/activation.h"
#include "../../components/hardware-code/device-key.h"

#include <algorithm>
#include <cstdio>

namespace XOS::HardwareCode {
namespace {

/**
 * @brief Test-only machine, proven key and operation counters for one sequential test.
 */
Code                machine{1};
std::optional<Code> deviceKey = Code{2};
unsigned            proofs    = 0;
unsigned            creations = 0;

}

/**
 * @brief Supplies a controllable local identity independent of the physical test runner.
 * @param product Stable product namespace.
 * @param hash Borrowed provider unused by this fixture.
 * @return Current fixture machine.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    static_cast<void>(product);
    static_cast<void>(hash);
    return machine;
}

namespace Detail {

/**
 * @brief Records whether authentication reached the hardware boundary.
 * @param scope Product key namespace.
 * @param enroll Whether key creation was allowed.
 * @return Simulated public key digest or no value when the device is unavailable.
 */
std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept {
    static_cast<void>(scope);
    ++proofs;
    if (enroll) {
        ++creations;
    }
    return deviceKey;
}
}
}

/**
 * @brief Verifies authentic, forged, malformed, cross-product and cloned licenses.
 * @return Zero on success or the first failed stage.
 * @throws std::exception On test issuer setup or signing failure.
 */
int main() {
    using namespace XOS::HardwareCode;

    /*
     * Only an explicit enrollment may provision the key.
     */
    constexpr std::string_view kProduct = "pet.pro";
    const auto                 request  = Enroll(kProduct);
    if (!request || !IsRequestFor(kProduct, *request) || creations != 1 || Enroll("") ||
        IsRequestFor("pet.basic", *request)) {
        return 1;
    }

    /*
     * The simulated issuer uses the production RSA-PSS implementation.
     */
    const auto keys      = XOS::Seal::GenerateKeyPair();
    const auto signature = XOS::Seal::Sign(*request, keys.private_key_);
    if (!Verify(kProduct, *request, signature, keys.public_key_) || creations != 1 || proofs != 2) {
        return 2;
    }

    /*
     * Every byte of the envelope must be authenticated before a device operation.
     */
    for (std::size_t index = 0; index < request->size(); ++index) {
        /*
         * Reset all other bytes to isolate each mutation.
         */
        auto modified = *request;
        modified[index] ^= 1;
        if (Verify(kProduct, modified, signature, keys.public_key_)) {
            return 3;
        }
    }

    /*
     * Neither an alternate issuer nor malformed signature lengths can trigger a challenge.
     */
    const auto other  = XOS::Seal::GenerateKeyPair();
    auto       forged = signature;
    forged[0] ^= 1;
    if (Verify(kProduct, *request, forged, keys.public_key_) ||
        Verify(kProduct, *request, signature, other.public_key_) ||
        Verify("pet.basic", *request, signature, keys.public_key_) ||
        Verify(kProduct, *request, {}, keys.public_key_) || proofs != 2) {
        return 4;
    }

    /*
     * Reject structurally invalid requests even when signed by a trusted issuer.
     */
    auto blank = *request;
    std::fill(blank.begin() + 68, blank.end(), 0);
    if (IsRequestFor(kProduct, blank) ||
        Verify(kProduct, blank, XOS::Seal::Sign(blank, keys.private_key_), keys.public_key_) ||
        proofs != 2) {
        return 5;
    }

    /*
     * Cloning either the machine or the license alone must be insufficient.
     */
    machine[0] ^= 8;
    if (Verify(kProduct, *request, signature, keys.public_key_) || proofs != 2) {
        return 6;
    }
    machine[0] ^= 8;
    deviceKey = Code{3};
    if (Verify(kProduct, *request, signature, keys.public_key_)) {
        return 7;
    }
    deviceKey.reset();
    if (Verify(kProduct, *request, signature, keys.public_key_) || creations != 1 ||
        Enroll(kProduct)) {
        return 8;
    }
    /*
     * Exercise the public text workflow without retaining the original request at verification.
     */
    if (!Apply(kProduct).empty()) {
        return 9;
    }
    deviceKey              = Code{2};
    const auto application = Apply(kProduct);
    const auto activation  = Issue(kProduct, application, keys.private_key_);
    if (application.size() != 134 || activation.size() != 647 ||
        !Verify(kProduct, activation, keys.public_key_) ||
        !Issue("pet.basic", application, keys.private_key_).empty() ||
        !Issue(kProduct, "", keys.private_key_).empty()) {
        return 10;
    }

    /*
     * Reject framing errors, noncanonical text, wrong credentials and signature edits early.
     */
    const auto before  = proofs;
    auto       changed = activation;
    changed.back()     = changed.back() == 'A' ? 'B' : 'A';
    if (Verify(kProduct, changed, keys.public_key_) ||
        Verify(kProduct, activation + " ", keys.public_key_) ||
        Verify(kProduct, activation.substr(1), keys.public_key_) ||
        Verify(kProduct, activation, other.public_key_) ||
        Verify("pet.basic", activation, keys.public_key_)) {
        return 11;
    }
    changed                     = activation;
    changed[application.size()] = ':';
    if (Verify(kProduct, changed, keys.public_key_)) {
        return 12;
    }
    changed    = activation;
    changed[0] = '!';
    if (Verify(kProduct, changed, keys.public_key_) || proofs != before ||
        !Issue(kProduct, changed.substr(0, application.size()), keys.private_key_).empty()) {
        return 13;
    }
    deviceKey = Code{3};
    if (Verify(kProduct, activation, keys.public_key_)) {
        return 14;
    }
    std::puts("H2 issuer, tamper, scope, clone and missing-key tests passed");
    return 0;
}
