/**
 * @file device-key.cc
 * @brief Proves possession of a product-specific Linux TPM 2.0 primary signing key.
 */

#include "../../device-key.h"

#include <algorithm>

#include <tss2/tss2_esys.h>
#include <tss2/tss2_tctildr.h>

namespace XOS::HardwareCode::Detail {
namespace {

/**
 * @brief Owns a single TPM resource-manager connection and all ESAPI outputs.
 */
struct Session {
    /**
     * @brief Device transport, ESAPI context and transient primary handle in dependency order.
     */
    TSS2_TCTI_CONTEXT* transport_ = nullptr;
    ESYS_CONTEXT*      context_   = nullptr;
    ESYS_TR            handle_    = ESYS_TR_NONE;

    /**
     * @brief Public area, random challenge and proof allocated by the ESAPI library.
     */
    TPM2B_PUBLIC*   public_    = nullptr;
    TPM2B_DIGEST*   challenge_ = nullptr;
    TPMT_SIGNATURE* signature_ = nullptr;

    /**
     * @brief Flushes the transient key before closing the transport on every path.
     */
    ~Session() {
        Esys_Free(signature_);
        Esys_Free(challenge_);
        Esys_Free(public_);
        if (context_) {
            if (handle_ != ESYS_TR_NONE) {
                Esys_FlushContext(context_, handle_);
            }
            Esys_Finalize(&context_);
        }
        if (transport_) {
            Tss2_TctiLdr_Finalize(&transport_);
        }
    }
};

/**
 * @brief Recreates a transient primary derived from the owner seed and product digest.
 * @param session Open connection receiving the transient handle and public coordinates.
 * @param scope Stable digest used as primary derivation input.
 * @return True only when the TPM accepted the fixed signing template.
 */
[[nodiscard]] bool DerivePrimary(Session& session, const Code& scope) noexcept {
    /*
     * Bind to the TPM and parent hierarchy. The caller cannot supply private material.
     */
    TPM2B_PUBLIC input{};
    auto&        area     = input.publicArea;
    area.type             = TPM2_ALG_ECC;
    area.nameAlg          = TPM2_ALG_SHA256;
    area.objectAttributes = TPMA_OBJECT_FIXEDTPM | TPMA_OBJECT_FIXEDPARENT |
                            TPMA_OBJECT_SENSITIVEDATAORIGIN | TPMA_OBJECT_USERWITHAUTH |
                            TPMA_OBJECT_SIGN_ENCRYPT | TPMA_OBJECT_NODA;
    area.parameters.eccDetail.symmetric.algorithm          = TPM2_ALG_NULL;
    area.parameters.eccDetail.scheme.scheme                = TPM2_ALG_ECDSA;
    area.parameters.eccDetail.scheme.details.ecdsa.hashAlg = TPM2_ALG_SHA256;
    area.parameters.eccDetail.curveID                      = TPM2_ECC_NIST_P256;
    area.parameters.eccDetail.kdf.scheme                   = TPM2_ALG_NULL;
    area.unique.ecc.x.size                                 = 32;
    std::copy(scope.begin(), scope.end(), area.unique.ecc.x.buffer);

    /*
     * No owner secret is stored. A protected hierarchy fails closed without prompting.
     */
    const TPM2B_SENSITIVE_CREATE sensitive{};
    const TPM2B_DATA             outside{};
    const TPML_PCR_SELECTION     selection{};
    return Esys_CreatePrimary(
               session.context_,
               ESYS_TR_RH_OWNER,
               ESYS_TR_PASSWORD,
               ESYS_TR_NONE,
               ESYS_TR_NONE,
               &sensitive,
               &input,
               &outside,
               &selection,
               &session.handle_,
               &session.public_,
               nullptr,
               nullptr,
               nullptr) == TSS2_RC_SUCCESS;
}
}

/**
 * @brief Signs a new challenge through the kernel resource manager without persistent handles.
 * @param scope Digest selecting the product-specific primary.
 * @param enroll No persistent provisioning is necessary for deterministic primary keys.
 * @return Public point digest after successful verification or no value on failure.
 */
std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept {
    static_cast<void>(enroll);

    /*
     * Pin the kernel device transport. Never use an environment-selected network simulator.
     */
    Session session;
    if (Tss2_TctiLdr_Initialize("device:/dev/tpmrm0", &session.transport_) != TSS2_RC_SUCCESS ||
        Esys_Initialize(&session.context_, session.transport_, nullptr) != TSS2_RC_SUCCESS ||
        !DerivePrimary(session, scope) ||
        Esys_GetRandom(
            session.context_, ESYS_TR_NONE, ESYS_TR_NONE, ESYS_TR_NONE, 32, &session.challenge_) !=
            TSS2_RC_SUCCESS ||
        session.challenge_->size != 32) {
        return {};
    }

    /*
     * Use the fixed ECDSA scheme on the unrestricted signing key.
     */
    TPMT_SIG_SCHEME scheme{};
    scheme.scheme = TPM2_ALG_NULL;
    TPMT_TK_HASHCHECK validation{};
    validation.tag       = TPM2_ST_HASHCHECK;
    validation.hierarchy = TPM2_RH_NULL;
    if (Esys_Sign(
            session.context_,
            session.handle_,
            ESYS_TR_PASSWORD,
            ESYS_TR_NONE,
            ESYS_TR_NONE,
            session.challenge_,
            &scheme,
            &validation,
            &session.signature_) != TSS2_RC_SUCCESS ||
        Esys_VerifySignature(
            session.context_,
            session.handle_,
            ESYS_TR_NONE,
            ESYS_TR_NONE,
            ESYS_TR_NONE,
            session.challenge_,
            session.signature_,
            nullptr) != TSS2_RC_SUCCESS) {
        return {};
    }

    /*
     * Normalize short coordinates to the fixed uncompressed P-256 point representation.
     */
    const auto& point = session.public_->publicArea.unique.ecc;
    if (!point.x.size || !point.y.size || point.x.size > 32 || point.y.size > 32) {
        return {};
    }

    /*
     * Hash only the public point, excluding all transient object metadata.
     */
    std::array<std::uint8_t, 65> bytes{4};
    std::copy_n(point.x.buffer, point.x.size, bytes.begin() + 33 - point.x.size);
    std::copy_n(point.y.buffer, point.y.size, bytes.end() - point.y.size);
    Code digest{};
    if (!ComputeSha256(bytes, digest)) {
        return {};
    }
    return digest;
}
}
