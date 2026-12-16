/**
 * Android application bridge for non-exportable, hardware-backed H2 device keys.
 */
package xos.hardwarecode;

import android.content.Context;
import android.os.Build;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyInfo;
import android.security.keystore.KeyProperties;
import android.system.Os;

import java.security.KeyFactory;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.MessageDigest;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.SecureRandom;
import java.security.Signature;
import java.security.spec.ECGenParameterSpec;

public final class HardwareKey {
    private HardwareKey() {}

    /**
     * Call once after loading the host library and before any native hardware-code calls.
     */
    public static synchronized boolean Initialize(Context context) {
        try {
            Os.setenv("XOS_HARDWARE_CODE_DIR", context.getNoBackupFilesDir().getAbsolutePath(), true);
            return Bind();
        } catch (Exception failure) {
            return false;
        }
    }

    private static native boolean Bind();

    /**
     * Returns the SHA-256 fingerprint only after checking key provenance and live possession.
     * The caller supplies the exact product digest. A verification never regenerates a key.
     */
    @SuppressWarnings("deprecation")
    private static synchronized byte[] Prove(byte[] scope, boolean enroll) {
        if (scope == null || scope.length != 32) {
            return null;
        }
        try {
            final String provider = "AndroidKeyStore";
            final String alias = "XOS.H2." + android.util.Base64.encodeToString(scope,
                    android.util.Base64.NO_WRAP | android.util.Base64.URL_SAFE);
            KeyStore store = KeyStore.getInstance(provider);
            store.load(null);
            if (!store.containsAlias(alias)) {
                if (!enroll) {
                    return null;
                }
                KeyPairGenerator generator = KeyPairGenerator.getInstance("EC", provider);
                generator.initialize(new KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_SIGN)
                        .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                        .setDigests(KeyProperties.DIGEST_SHA256)
                        .build());
                generator.generateKeyPair();
            }

            PrivateKey key = (PrivateKey) store.getKey(alias, null);
            KeyInfo info = KeyFactory.getInstance("EC", provider).getKeySpec(key, KeyInfo.class);
            if (info.getOrigin() != KeyProperties.ORIGIN_GENERATED || info.getKeySize() != 256) {
                return null;
            }
            if (Build.VERSION.SDK_INT >= 31) {
                int level = info.getSecurityLevel();
                if (level != KeyProperties.SECURITY_LEVEL_TRUSTED_ENVIRONMENT &&
                        level != KeyProperties.SECURITY_LEVEL_STRONGBOX) {
                    return null;
                }
            } else if (!info.isInsideSecureHardware()) {
                return null;
            }

            byte[] challenge = new byte[32];
            new SecureRandom().nextBytes(challenge);
            Signature signer = Signature.getInstance("SHA256withECDSA");
            signer.initSign(key);
            signer.update(challenge);
            byte[] proof = signer.sign();
            PublicKey publicKey = store.getCertificate(alias).getPublicKey();
            Signature verifier = Signature.getInstance("SHA256withECDSA");
            verifier.initVerify(publicKey);
            verifier.update(challenge);
            if (!verifier.verify(proof)) {
                return null;
            }
            return MessageDigest.getInstance("SHA-256").digest(publicKey.getEncoded());
        } catch (Exception failure) {
            return null;
        }
    }
}
