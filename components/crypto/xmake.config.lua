-- Set an entry to false to omit its XOS::Crypto APIs and implementation.
CRYPTO_ALGORITHMS = {
    hash           = true, -- Standalone digests, XOFs and streaming hash APIs
    mac            = true, -- HMAC and other provider MACs
    cipher         = true, -- Symmetric ciphers, including AEAD
    pbkdf2         = true, -- PBKDF2
    hkdf           = true, -- HKDF
    scrypt         = true, -- scrypt
    argon2         = true, -- Argon2d, Argon2i and Argon2id
    signature      = true, -- Signing and verification
    rsa_cipher     = true, -- RSA encryption, decryption and message recovery
    diffie_hellman = true, -- Stateful finite-field DH and MODP groups
    ecdh           = true, -- Stateful ECDH and SEC 1 point conversion
    key_agreement  = true, -- Shared secret derivation from key objects
    kem            = true, -- Key encapsulation and decapsulation
    prime          = true, -- Prime generation and primality tests
}
