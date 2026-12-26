// See nt_crypto.h. The steps follow Chromium's components/webcrypto/algorithms.
#include "nt_crypto.h"

#include <climits>
#include <cstring>
#include <iterator>

#include <openssl/aead.h>
#include <openssl/aes.h>
#include <openssl/bn.h>
#include <openssl/bytestring.h>
#include <openssl/cipher.h>
#include <openssl/digest.h>
#include <openssl/ec.h>
#include <openssl/ec_key.h>
#include <openssl/ecdh.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/mem.h>
#include <openssl/nid.h>
#include <openssl/rsa.h>

namespace {

using bssl::UniquePtr;

// The library notes its errors for the thread. Nobody reads them, so each call leaves none.
struct Forget {
  ~Forget() { ERR_clear_error(); }
};

const EVP_PKEY_ALG *algorithm(uint32_t kind) {
  switch (kind) {
    case NT_CRYPTO_RSA: return EVP_pkey_rsa();
    case NT_CRYPTO_P256: return EVP_pkey_ec_p256();
    case NT_CRYPTO_P384: return EVP_pkey_ec_p384();
    case NT_CRYPTO_P521: return EVP_pkey_ec_p521();
    case NT_CRYPTO_ED25519: return EVP_pkey_ed25519();
    case NT_CRYPTO_X25519: return EVP_pkey_x25519();
    default: return nullptr;
  }
}
const EC_GROUP *group(uint32_t kind) {
  switch (kind) {
    case NT_CRYPTO_P256: return EC_group_p256();
    case NT_CRYPTO_P384: return EC_group_p384();
    case NT_CRYPTO_P521: return EC_group_p521();
    default: return nullptr;
  }
}
const EVP_MD *digest(uint32_t hash) {
  switch (hash) {
    case NT_CRYPTO_SHA1: return EVP_sha1();
    case NT_CRYPTO_SHA256: return EVP_sha256();
    case NT_CRYPTO_SHA384: return EVP_sha384();
    case NT_CRYPTO_SHA512: return EVP_sha512();
    default: return nullptr;
  }
}

UniquePtr<EVP_PKEY> read_key(bool is_private, const uint8_t *data, size_t len) {
  const EVP_PKEY_ALG *const all[] = {EVP_pkey_rsa(), EVP_pkey_ec_p256(), EVP_pkey_ec_p384(), EVP_pkey_ec_p521(), EVP_pkey_ed25519(), EVP_pkey_x25519()};
  return UniquePtr<EVP_PKEY>(is_private ? EVP_PKEY_from_private_key_info(data, len, all, std::size(all)) : EVP_PKEY_from_subject_public_key_info(data, len, all, std::size(all)));
}

int64_t copy_out(const uint8_t *data, size_t len, uint8_t *out, size_t cap) {
  if (len > cap) return NT_CRYPTO_NO_ROOM;
  if (len > 0) memcpy(out, data, len);
  return static_cast<int64_t>(len);
}
int64_t copy_out(const CBB *cbb, uint8_t *out, size_t cap) { return copy_out(CBB_data(cbb), CBB_len(cbb), out, cap); }
int64_t write_key(bool is_private, const EVP_PKEY *key, uint8_t *out, size_t cap) {
  bssl::ScopedCBB cbb;
  if (!key || !CBB_init(cbb.get(), 512) || !(is_private ? EVP_marshal_private_key(cbb.get(), key) : EVP_marshal_public_key(cbb.get(), key))) return NT_CRYPTO_FAILED;
  return copy_out(cbb.get(), out, cap);
}

bool add_number(CBB *all, const BIGNUM *n, size_t size) {
  CBB part;
  return n && CBB_add_u16_length_prefixed(all, &part) && BN_bn2cbb_padded(&part, size, n) && CBB_flush(all);
}
bool add_number(CBB *all, const BIGNUM *n) { return n && add_number(all, n, BN_num_bytes(n)); }
bool add_bytes(CBB *all, const uint8_t *data, size_t len) {
  CBB part;
  return CBB_add_u16_length_prefixed(all, &part) && CBB_add_bytes(&part, data, len) && CBB_flush(all);
}
UniquePtr<BIGNUM> next_number(CBS *all) {
  CBS part;
  if (!CBS_get_u16_length_prefixed(all, &part)) return nullptr;
  return UniquePtr<BIGNUM>(BN_bin2bn(CBS_data(&part), CBS_len(&part), nullptr));
}

size_t field_size(const EC_GROUP *g) { return (EC_GROUP_get_degree(g) + 7) / 8; }

// A signature of a curve is a DER sequence for EVP and two numbers for scripts.
int64_t from_der(const EC_KEY *key, const uint8_t *der, size_t len, uint8_t *out, size_t cap) {
  const size_t size = BN_num_bytes(EC_GROUP_get0_order(EC_KEY_get0_group(key)));
  UniquePtr<ECDSA_SIG> sig(ECDSA_SIG_from_bytes(der, len));
  if (!sig) return NT_CRYPTO_FAILED;
  if (cap < 2 * size) return NT_CRYPTO_NO_ROOM;
  if (!BN_bn2bin_padded(out, size, ECDSA_SIG_get0_r(sig.get())) || !BN_bn2bin_padded(out + size, size, ECDSA_SIG_get0_s(sig.get()))) return NT_CRYPTO_FAILED;
  return static_cast<int64_t>(2 * size);
}

bool set_padding(EVP_PKEY_CTX *ctx, const EVP_PKEY *key, const EVP_MD *md, int64_t salt) {
  if (EVP_PKEY_id(key) != EVP_PKEY_RSA || salt < 0) return true;
  return salt <= INT_MAX && EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PSS_PADDING) && EVP_PKEY_CTX_set_rsa_mgf1_md(ctx, md) && EVP_PKEY_CTX_set_rsa_pss_saltlen(ctx, static_cast<int>(salt));
}

int64_t cipher(const EVP_CIPHER *c, bool opens, const uint8_t *key, const uint8_t *iv, const uint8_t *data, size_t len, uint8_t *out, size_t cap) {
  bssl::ScopedEVP_CIPHER_CTX ctx;
  size_t body = 0, rest = 0;
  if (!EVP_CipherInit_ex(ctx.get(), c, nullptr, key, iv, opens ? 0 : 1) || !EVP_CipherUpdate_ex(ctx.get(), out, &body, cap, data, len) ||
      !EVP_CipherFinal_ex2(ctx.get(), out + body, &rest, cap - body)) {
    return NT_CRYPTO_FAILED;
  }
  return static_cast<int64_t>(body + rest);
}

// Only the last `bits` bits of the block count up, and they start again at 0, while the library's counter
// has all 128 bits. So a text during which the counter starts again is done in two parts.
int64_t counter_mode(const EVP_CIPHER *c, const uint8_t *key, const uint8_t *iv, uint32_t bits, const uint8_t *data, size_t len, uint8_t *out, size_t cap) {
  using Wide = unsigned __int128;
  const size_t blocks = len / AES_BLOCK_SIZE + (len % AES_BLOCK_SIZE != 0);
  size_t first = len;
  uint8_t again[AES_BLOCK_SIZE];
  if (bits < 128) {
    Wide block = 0;
    for (size_t i = 0; i < AES_BLOCK_SIZE; i++) block = block << 8 | iv[i];
    const Wide count = Wide{1} << bits, at = block & (count - 1);
    if (blocks > count) return NT_CRYPTO_REPEATS;
    if (count - at < blocks) {
      first = static_cast<size_t>(count - at) * AES_BLOCK_SIZE;
      block -= at;
      for (size_t i = AES_BLOCK_SIZE; i-- > 0; block >>= 8) again[i] = static_cast<uint8_t>(block);
    }
  }
  const int64_t head = cipher(c, false, key, iv, data, first, out, cap);
  if (head < 0 || first == len) return head;
  const int64_t tail = cipher(c, false, key, again, data + first, len - first, out + first, cap - first);
  return tail < 0 ? tail : head + tail;
}

}  // namespace

extern "C" {

int64_t nt_crypto_generate(uint32_t kind, uint32_t bits, uint32_t exponent, uint8_t *out, size_t cap) {
  const Forget forget;
  if (kind != NT_CRYPTO_RSA) {
    const EVP_PKEY_ALG *alg = algorithm(kind);
    return alg ? write_key(true, UniquePtr<EVP_PKEY>(EVP_PKEY_generate_from_alg(alg)).get(), out, cap) : NT_CRYPTO_FAILED;
  }
  UniquePtr<RSA> rsa(RSA_new());
  UniquePtr<BIGNUM> e(BN_new());
  UniquePtr<EVP_PKEY> key(EVP_PKEY_new());
  if (!rsa || !e || !key || !BN_set_word(e.get(), exponent) || !RSA_generate_key_ex(rsa.get(), static_cast<int>(bits), e.get(), nullptr) ||
      !EVP_PKEY_set1_RSA(key.get(), rsa.get())) {
    return NT_CRYPTO_FAILED;
  }
  return write_key(true, key.get(), out, cap);
}

int64_t nt_crypto_public(const uint8_t *key, size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  return write_key(false, read_key(true, key, len).get(), out, cap);
}

int64_t nt_crypto_import(uint32_t kind, uint32_t format, const uint8_t *data, size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  const EVP_PKEY_ALG *alg = algorithm(kind);
  if (!alg) return NT_CRYPTO_FAILED;
  const EC_GROUP *curve = group(kind);
  if (format == NT_CRYPTO_RAW) {
    if (!curve) return write_key(false, UniquePtr<EVP_PKEY>(EVP_PKEY_from_raw_public_key(alg, data, len)).get(), out, cap);
    UniquePtr<EC_KEY> ec(EC_KEY_new());
    UniquePtr<EC_POINT> point(EC_POINT_new(curve));
    UniquePtr<EVP_PKEY> key(EVP_PKEY_new());
    if (!ec || !point || !key || !EC_KEY_set_group(ec.get(), curve)) return NT_CRYPTO_FAILED;
    if (!EC_POINT_oct2point(curve, point.get(), data, len, nullptr)) return NT_CRYPTO_BAD_DATA;
    if (!EC_KEY_set_public_key(ec.get(), point.get())) return NT_CRYPTO_FAILED;
    if (!EC_KEY_check_key(ec.get())) return NT_CRYPTO_BAD_POINT;
    if (!EVP_PKEY_set1_EC_KEY(key.get(), ec.get())) return NT_CRYPTO_FAILED;
    return write_key(false, key.get(), out, cap);
  }
  const bool is_private = format == NT_CRYPTO_PKCS8;
  UniquePtr<EVP_PKEY> key = read_key(is_private, data, len);
  if (!key || EVP_PKEY_id(key.get()) != (curve ? EVP_PKEY_EC : kind == NT_CRYPTO_RSA ? EVP_PKEY_RSA : kind == NT_CRYPTO_ED25519 ? EVP_PKEY_ED25519 : EVP_PKEY_X25519)) return NT_CRYPTO_BAD_DATA;
  if (curve) {
    // A private key may leave out its public part. Once read it has one, which exports then show.
    EC_KEY *ec = EVP_PKEY_get0_EC_KEY(key.get());
    EC_KEY_set_enc_flags(ec, EC_KEY_get_enc_flags(ec) & ~EC_PKEY_NO_PUBKEY);
    if (!EC_KEY_check_key(ec)) return NT_CRYPTO_BAD_POINT;
    if (EC_GROUP_get_curve_name(EC_KEY_get0_group(ec)) != EC_GROUP_get_curve_name(curve)) return NT_CRYPTO_OTHER_CURVE;
  } else if (kind == NT_CRYPTO_RSA && is_private && !RSA_check_key(EVP_PKEY_get0_RSA(key.get()))) {
    return NT_CRYPTO_BAD_DATA;
  }
  return write_key(is_private, key.get(), out, cap);
}

int64_t nt_crypto_take_apart(uint32_t is_private, const uint8_t *data, size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  UniquePtr<EVP_PKEY> key = read_key(is_private, data, len);
  bssl::ScopedCBB all;
  if (!key || !CBB_init(all.get(), 512)) return NT_CRYPTO_FAILED;
  if (const RSA *rsa = EVP_PKEY_get0_RSA(key.get())) {
    if (!add_number(all.get(), RSA_get0_n(rsa)) || !add_number(all.get(), RSA_get0_e(rsa))) return NT_CRYPTO_FAILED;
    if (is_private) {
      for (const BIGNUM *n : {RSA_get0_d(rsa), RSA_get0_p(rsa), RSA_get0_q(rsa), RSA_get0_dmp1(rsa), RSA_get0_dmq1(rsa), RSA_get0_iqmp(rsa)}) {
        if (!add_number(all.get(), n)) return NT_CRYPTO_FAILED;
      }
    }
  } else if (const EC_KEY *ec = EVP_PKEY_get0_EC_KEY(key.get())) {
    const EC_GROUP *curve = EC_KEY_get0_group(ec);
    const size_t size = field_size(curve);
    UniquePtr<BIGNUM> x(BN_new()), y(BN_new());
    if (!x || !y || !EC_POINT_get_affine_coordinates_GFp(curve, EC_KEY_get0_public_key(ec), x.get(), y.get(), nullptr) || !add_number(all.get(), x.get(), size) || !add_number(all.get(), y.get(), size) ||
        (is_private && !add_number(all.get(), EC_KEY_get0_private_key(ec), size))) {
      return NT_CRYPTO_FAILED;
    }
  } else {
    uint8_t bytes[32];
    size_t size = sizeof(bytes);
    if (!EVP_PKEY_get_raw_public_key(key.get(), bytes, &size) || !add_bytes(all.get(), bytes, size)) return NT_CRYPTO_FAILED;
    if (is_private && (!EVP_PKEY_get_raw_private_key(key.get(), bytes, &size) || !add_bytes(all.get(), bytes, size))) return NT_CRYPTO_FAILED;
    OPENSSL_cleanse(bytes, sizeof(bytes));
  }
  return copy_out(all.get(), out, cap);
}

int64_t nt_crypto_put_together(uint32_t kind, uint32_t is_private, const uint8_t *parts, size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  CBS all;
  CBS_init(&all, parts, len);
  UniquePtr<EVP_PKEY> key(EVP_PKEY_new());
  if (!key) return NT_CRYPTO_FAILED;
  if (kind == NT_CRYPTO_RSA) {
    UniquePtr<BIGNUM> n[8];
    const size_t count = is_private ? 8 : 2;
    for (size_t i = 0; i < count; i++) {
      n[i] = next_number(&all);
      if (!n[i]) return NT_CRYPTO_FAILED;
    }
    UniquePtr<RSA> rsa(is_private ? RSA_new_private_key(n[0].get(), n[1].get(), n[2].get(), n[3].get(), n[4].get(), n[5].get(), n[6].get(), n[7].get()) : RSA_new_public_key(n[0].get(), n[1].get()));
    if (!rsa) return is_private ? NT_CRYPTO_BAD_DATA : NT_CRYPTO_FAILED;
    if (!EVP_PKEY_set1_RSA(key.get(), rsa.get())) return NT_CRYPTO_FAILED;
  } else if (const EC_GROUP *curve = group(kind)) {
    UniquePtr<EC_KEY> ec(EC_KEY_new());
    UniquePtr<BIGNUM> x = next_number(&all), y = next_number(&all);
    if (!ec || !x || !y || !EC_KEY_set_group(ec.get(), curve)) return NT_CRYPTO_FAILED;
    if (!EC_KEY_set_public_key_affine_coordinates(ec.get(), x.get(), y.get())) return NT_CRYPTO_BAD_DATA;
    if (is_private) {
      UniquePtr<BIGNUM> d = next_number(&all);
      if (!d || !EC_KEY_set_private_key(ec.get(), d.get())) return NT_CRYPTO_FAILED;
    }
    if (!EC_KEY_check_key(ec.get())) return NT_CRYPTO_BAD_POINT;
    if (!EVP_PKEY_set1_EC_KEY(key.get(), ec.get())) return NT_CRYPTO_FAILED;
  } else {
    const EVP_PKEY_ALG *alg = algorithm(kind);
    CBS x, d;
    if (!alg || !CBS_get_u16_length_prefixed(&all, &x)) return NT_CRYPTO_FAILED;
    if (!is_private) return write_key(false, UniquePtr<EVP_PKEY>(EVP_PKEY_from_raw_public_key(alg, CBS_data(&x), CBS_len(&x))).get(), out, cap);
    if (!CBS_get_u16_length_prefixed(&all, &d)) return NT_CRYPTO_FAILED;
    key.reset(EVP_PKEY_from_raw_private_key(alg, CBS_data(&d), CBS_len(&d)));
    uint8_t own[32];
    size_t size = sizeof(own);
    if (!key || !EVP_PKEY_get_raw_public_key(key.get(), own, &size)) return NT_CRYPTO_FAILED;
    if (!CBS_mem_equal(&x, own, size)) return NT_CRYPTO_BAD_DATA;
  }
  return write_key(is_private, key.get(), out, cap);
}

int64_t nt_crypto_sign(const uint8_t *data, size_t key_len, uint32_t hash, int64_t salt, const uint8_t *text, size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  UniquePtr<EVP_PKEY> key = read_key(true, data, key_len);
  if (!key) return NT_CRYPTO_FAILED;
  const EVP_MD *md = EVP_PKEY_id(key.get()) == EVP_PKEY_ED25519 ? nullptr : digest(hash);
  bssl::ScopedEVP_MD_CTX ctx;
  EVP_PKEY_CTX *options = nullptr;
  size_t size = cap;
  if (!EVP_DigestSignInit(ctx.get(), &options, md, nullptr, key.get()) || !set_padding(options, key.get(), md, salt)) return NT_CRYPTO_FAILED;
  const EC_KEY *ec = EVP_PKEY_get0_EC_KEY(key.get());
  if (!ec) return EVP_DigestSign(ctx.get(), out, &size, text, len) ? static_cast<int64_t>(size) : NT_CRYPTO_FAILED;
  uint8_t der[256];
  size = sizeof(der);
  return EVP_DigestSign(ctx.get(), der, &size, text, len) ? from_der(ec, der, size, out, cap) : NT_CRYPTO_FAILED;
}

int64_t nt_crypto_verify(const uint8_t *data, size_t key_len, uint32_t hash, int64_t salt, const uint8_t *signature, size_t signature_len, const uint8_t *text, size_t len) {
  const Forget forget;
  UniquePtr<EVP_PKEY> key = read_key(false, data, key_len);
  if (!key) return NT_CRYPTO_FAILED;
  const EVP_MD *md = EVP_PKEY_id(key.get()) == EVP_PKEY_ED25519 ? nullptr : digest(hash);
  bssl::ScopedEVP_MD_CTX ctx;
  EVP_PKEY_CTX *options = nullptr;
  if (!EVP_DigestVerifyInit(ctx.get(), &options, md, nullptr, key.get()) || !set_padding(options, key.get(), md, salt)) return NT_CRYPTO_FAILED;
  const EC_KEY *ec = EVP_PKEY_get0_EC_KEY(key.get());
  if (!ec) return EVP_DigestVerify(ctx.get(), signature, signature_len, text, len) == 1;
  const size_t size = BN_num_bytes(EC_GROUP_get0_order(EC_KEY_get0_group(ec)));
  if (signature_len != 2 * size) return 0;
  UniquePtr<ECDSA_SIG> sig(ECDSA_SIG_new());
  UniquePtr<BIGNUM> r(BN_bin2bn(signature, size, nullptr)), s(BN_bin2bn(signature + size, size, nullptr));
  if (!sig || !r || !s || !ECDSA_SIG_set0(sig.get(), r.get(), s.get())) return NT_CRYPTO_FAILED;
  (void)r.release();
  (void)s.release();
  uint8_t *der = nullptr;
  size_t der_len = 0;
  if (!ECDSA_SIG_to_bytes(&der, &der_len, sig.get())) return NT_CRYPTO_FAILED;
  const UniquePtr<uint8_t> owned(der);
  return EVP_DigestVerify(ctx.get(), der, der_len, text, len) == 1;
}

int64_t nt_crypto_oaep(uint32_t opens, const uint8_t *data, size_t key_len, uint32_t hash, const uint8_t *label, size_t label_len, const uint8_t *text, size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  UniquePtr<EVP_PKEY> key = read_key(opens, data, key_len);
  if (!key) return NT_CRYPTO_FAILED;
  UniquePtr<EVP_PKEY_CTX> ctx(EVP_PKEY_CTX_new(key.get(), nullptr));
  const EVP_MD *md = digest(hash);
  if (!ctx || !(opens ? EVP_PKEY_decrypt_init(ctx.get()) : EVP_PKEY_encrypt_init(ctx.get())) || !EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_OAEP_PADDING) ||
      !EVP_PKEY_CTX_set_rsa_oaep_md(ctx.get(), md) || !EVP_PKEY_CTX_set_rsa_mgf1_md(ctx.get(), md)) {
    return NT_CRYPTO_FAILED;
  }
  if (label_len > 0) {
    UniquePtr<uint8_t> copy(static_cast<uint8_t *>(OPENSSL_memdup(label, label_len)));
    if (!copy || !EVP_PKEY_CTX_set0_rsa_oaep_label(ctx.get(), copy.get(), label_len)) return NT_CRYPTO_FAILED;
    (void)copy.release();
  }
  size_t size = cap;
  const int done = opens ? EVP_PKEY_decrypt(ctx.get(), out, &size, text, len) : EVP_PKEY_encrypt(ctx.get(), out, &size, text, len);
  return done ? static_cast<int64_t>(size) : NT_CRYPTO_FAILED;
}

int64_t nt_crypto_agree(const uint8_t *data, size_t key_len, const uint8_t *peer_data, size_t peer_len, uint8_t *out, size_t cap) {
  const Forget forget;
  UniquePtr<EVP_PKEY> key = read_key(true, data, key_len), peer = read_key(false, peer_data, peer_len);
  if (!key || !peer) return NT_CRYPTO_FAILED;
  UniquePtr<EVP_PKEY_CTX> ctx(EVP_PKEY_CTX_new(key.get(), nullptr));
  size_t size = cap;
  if (!ctx || !EVP_PKEY_derive_init(ctx.get()) || !EVP_PKEY_derive_set_peer(ctx.get(), peer.get()) || !EVP_PKEY_derive(ctx.get(), out, &size)) return NT_CRYPTO_FAILED;
  return static_cast<int64_t>(size);
}

int64_t nt_crypto_aes(uint32_t mode, uint32_t opens, const uint8_t *key, size_t key_len, const uint8_t *iv, size_t iv_len, uint32_t size, const uint8_t *extra, size_t extra_len, const uint8_t *data,
                      size_t len, uint8_t *out, size_t cap) {
  const Forget forget;
  const bool is_short = key_len == 16;
  if (!is_short && key_len != 32) return NT_CRYPTO_FAILED;
  if (mode == NT_CRYPTO_GCM) {
    bssl::ScopedEVP_AEAD_CTX ctx;
    size_t done = 0;
    if (!EVP_AEAD_CTX_init(ctx.get(), is_short ? EVP_aead_aes_128_gcm() : EVP_aead_aes_256_gcm(), key, key_len, size, nullptr)) return NT_CRYPTO_FAILED;
    const int right = opens ? EVP_AEAD_CTX_open(ctx.get(), out, &done, cap, iv, iv_len, data, len, extra, extra_len) : EVP_AEAD_CTX_seal(ctx.get(), out, &done, cap, iv, iv_len, data, len, extra, extra_len);
    return right ? static_cast<int64_t>(done) : NT_CRYPTO_FAILED;
  }
  if (mode == NT_CRYPTO_KW) {
    AES_KEY schedule;
    const int bits = static_cast<int>(key_len * 8);
    if ((opens ? AES_set_decrypt_key(key, bits, &schedule) : AES_set_encrypt_key(key, bits, &schedule)) != 0) return NT_CRYPTO_FAILED;
    if (cap < len + 8) return NT_CRYPTO_NO_ROOM;
    const int done = opens ? AES_unwrap_key(&schedule, nullptr, out, data, len) : AES_wrap_key(&schedule, nullptr, out, data, len);
    OPENSSL_cleanse(&schedule, sizeof(schedule));
    return done < 0 ? NT_CRYPTO_FAILED : done;
  }
  if (iv_len != AES_BLOCK_SIZE) return NT_CRYPTO_FAILED;
  if (mode == NT_CRYPTO_CBC) return cipher(is_short ? EVP_aes_128_cbc() : EVP_aes_256_cbc(), opens, key, iv, data, len, out, cap);
  return counter_mode(is_short ? EVP_aes_128_ctr() : EVP_aes_256_ctr(), key, iv, size, data, len, out, cap);
}

}  // extern "C"
