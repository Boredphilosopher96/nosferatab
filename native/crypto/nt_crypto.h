/* C ABI for the keys and ciphers of crypto.subtle: BoringSSL, the library that Chromium uses.
 *
 * Nothing is kept between calls. A private key is a PrivateKeyInfo (PKCS #8) and a public key is a
 * SubjectPublicKeyInfo, both in DER, as nt_crypto_import and the functions that make keys return them.
 *
 * A function that fills `out` returns how many bytes it wrote, or one of nt_crypto_error. */
#ifndef NT_CRYPTO_H
#define NT_CRYPTO_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NT_API __attribute__((visibility("default")))

enum nt_crypto_error {
  NT_CRYPTO_FAILED = -1,
  NT_CRYPTO_BAD_DATA = -2, /* the bytes aren't a key of that kind */
  NT_CRYPTO_BAD_POINT = -3, /* an elliptic curve key that doesn't fit together */
  NT_CRYPTO_OTHER_CURVE = -4,
  NT_CRYPTO_REPEATS = -5, /* the counter is too short for the text */
  NT_CRYPTO_NO_ROOM = -6
};
enum nt_crypto_kind { NT_CRYPTO_RSA, NT_CRYPTO_P256, NT_CRYPTO_P384, NT_CRYPTO_P521, NT_CRYPTO_ED25519, NT_CRYPTO_X25519 };
enum nt_crypto_hash { NT_CRYPTO_SHA1, NT_CRYPTO_SHA256, NT_CRYPTO_SHA384, NT_CRYPTO_SHA512 };

/* A new private key. `bits` and `exponent` are for RSA. */
NT_API int64_t nt_crypto_generate(uint32_t kind, uint32_t bits, uint32_t exponent, uint8_t *out, size_t cap);
/* The public key of a private one. */
NT_API int64_t nt_crypto_public(const uint8_t *key, size_t len, uint8_t *out, size_t cap);

/* Checks a key that comes from outside and writes it in the usual form. NT_CRYPTO_RAW is a public key
 * only: a point as X9.62 has it, or the 32 bytes of Ed25519 and X25519. */
enum nt_crypto_format { NT_CRYPTO_RAW, NT_CRYPTO_PKCS8, NT_CRYPTO_SPKI };
NT_API int64_t nt_crypto_import(uint32_t kind, uint32_t format, const uint8_t *data, size_t len, uint8_t *out, size_t cap);

/* The numbers that make up a key, as in a JWK, each after its length in two bytes, high byte first.
 * RSA: n e, and of a private key also d p q dp dq qi. Curves: x y, and d. Ed25519 and X25519: x, and d.
 * The numbers of RSA have no zeros in front, the others have the full length. */
NT_API int64_t nt_crypto_take_apart(uint32_t is_private, const uint8_t *key, size_t len, uint8_t *out, size_t cap);
/* Makes a key from its numbers, and checks it. */
NT_API int64_t nt_crypto_put_together(uint32_t kind, uint32_t is_private, const uint8_t *parts, size_t len, uint8_t *out, size_t cap);

/* RSA signs with PKCS #1 1.5 when `salt` is negative, and otherwise with PSS and a salt of that many
 * bytes. A signature of a curve is r and s in their full length. Ed25519 has no use for `hash`. */
NT_API int64_t nt_crypto_sign(const uint8_t *key, size_t key_len, uint32_t hash, int64_t salt, const uint8_t *data, size_t len, uint8_t *out, size_t cap);
/* 1 when the signature is right, 0 when it isn't. */
NT_API int64_t nt_crypto_verify(const uint8_t *key, size_t key_len, uint32_t hash, int64_t salt, const uint8_t *signature, size_t signature_len,
                                const uint8_t *data, size_t len);

/* RSA-OAEP: opens with a private key, or seals with a public one. */
NT_API int64_t nt_crypto_oaep(uint32_t opens, const uint8_t *key, size_t key_len, uint32_t hash, const uint8_t *label, size_t label_len,
                              const uint8_t *data, size_t len, uint8_t *out, size_t cap);
/* The secret that two keys of the same curve agree on. */
NT_API int64_t nt_crypto_agree(const uint8_t *key, size_t key_len, const uint8_t *peer, size_t peer_len, uint8_t *out, size_t cap);

/* AES with a key of 16 or 32 bytes. `iv` has 16 bytes for CBC and CTR, and any number but none for GCM.
 * `size` is the length of the counter in bits for CTR, and of the tag in bytes for GCM. `extra` is for
 * GCM. The output is at most 16 bytes longer than the input. */
enum nt_crypto_mode { NT_CRYPTO_CBC, NT_CRYPTO_CTR, NT_CRYPTO_GCM, NT_CRYPTO_KW };
NT_API int64_t nt_crypto_aes(uint32_t mode, uint32_t opens, const uint8_t *key, size_t key_len, const uint8_t *iv, size_t iv_len, uint32_t size,
                             const uint8_t *extra, size_t extra_len, const uint8_t *data, size_t len, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
