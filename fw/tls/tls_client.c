/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room SHA-256, HMAC-SHA256, AES-128-GCM, and TLS 1.2 record layer */

#include "pano5250_mem.h"
#include "pano5250_tls.h"

/* ---------------------------------------------------------------------- */
/* SHA-256 (FIPS-180-4)                                                   */
/* ---------------------------------------------------------------------- */
static uint32_t rotr32(uint32_t x, uint32_t n)
{
    return (x >> n) | (x << (32u - n));
}

static const uint32_t sha_k[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static void sha256_compress(uint32_t h[8], const uint8_t blk[64])
{
    uint32_t w[64], a, b, c, d, e, f, g, hh, t1, t2;
    int i;
    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)blk[i * 4] << 24) | ((uint32_t)blk[i * 4 + 1] << 16) |
               ((uint32_t)blk[i * 4 + 2] << 8) | (uint32_t)blk[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3];
    e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        t1 = hh + S1 + ch + sha_k[i] + w[i];
        t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

void pano5250_sha256(const uint8_t *data, uint32_t len, uint8_t out[32])
{
    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    uint8_t blk[64];
    uint32_t pos = 0u, rem, i;
    uint64_t bits = (uint64_t)len * 8u;

    while (len - pos >= 64u) {
        sha256_compress(h, data + pos);
        pos += 64u;
    }
    rem = len - pos;
    memset(blk, 0, sizeof(blk));
    if (rem > 0u) memcpy(blk, data + pos, rem);
    blk[rem] = 0x80u;
    if (rem > 55u) {
        sha256_compress(h, blk);
        memset(blk, 0, sizeof(blk));
    }
    for (i = 0u; i < 8u; i++) {
        blk[63u - i] = (uint8_t)(bits >> (i * 8u));
    }
    sha256_compress(h, blk);
    for (i = 0u; i < 8u; i++) {
        out[i * 4u]      = (uint8_t)(h[i] >> 24);
        out[i * 4u + 1u] = (uint8_t)(h[i] >> 16);
        out[i * 4u + 2u] = (uint8_t)(h[i] >> 8);
        out[i * 4u + 3u] = (uint8_t)(h[i]);
    }
}

void pano5250_hmac_sha256(const uint8_t *key, uint32_t key_len,
                          const uint8_t *data, uint32_t data_len,
                          uint8_t out[32])
{
    uint8_t kpad[64], buf[1024], inner[32];
    uint32_t i;
    memset(kpad, 0, sizeof(kpad));
    if (key_len > 64u) pano5250_sha256(key, key_len, kpad);
    else if (key_len > 0u) memcpy(kpad, key, key_len);

    for (i = 0u; i < 64u; i++) buf[i] = (uint8_t)(kpad[i] ^ 0x36u);
    if (data_len > sizeof(buf) - 64u) data_len = sizeof(buf) - 64u;
    if (data_len > 0u) memcpy(buf + 64u, data, data_len);
    pano5250_sha256(buf, 64u + data_len, inner);

    for (i = 0u; i < 64u; i++) buf[i] = (uint8_t)(kpad[i] ^ 0x5Cu);
    memcpy(buf + 64u, inner, 32u);
    pano5250_sha256(buf, 96u, out);
}

/* ---------------------------------------------------------------------- */
/* AES-128 & AES-128-GCM                                                  */
/* ---------------------------------------------------------------------- */
static const uint8_t aes_sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static uint8_t xtime(uint8_t a)
{
    return (uint8_t)((a & 0x80u) ? ((uint8_t)(a << 1) ^ 0x1Bu) : (uint8_t)(a << 1));
}

void pano5250_aes128_encrypt_block(const uint8_t key[16],
                                   const uint8_t in[16],
                                   uint8_t out[16])
{
    static const uint8_t rcon[10] = { 0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1B,0x36 };
    uint8_t rk[16], st[16], t[16];
    int r, i;
    memcpy(rk, key, 16);
    for (i = 0; i < 16; i++) st[i] = (uint8_t)(in[i] ^ rk[i]);

    for (r = 0; r < 10; r++) {
        /* ShiftRows + SubBytes */
        t[0]  = aes_sbox[st[0]];  t[1]  = aes_sbox[st[5]];
        t[2]  = aes_sbox[st[10]]; t[3]  = aes_sbox[st[15]];
        t[4]  = aes_sbox[st[4]];  t[5]  = aes_sbox[st[9]];
        t[6]  = aes_sbox[st[14]]; t[7]  = aes_sbox[st[3]];
        t[8]  = aes_sbox[st[8]];  t[9]  = aes_sbox[st[13]];
        t[10] = aes_sbox[st[2]];  t[11] = aes_sbox[st[7]];
        t[12] = aes_sbox[st[12]]; t[13] = aes_sbox[st[1]];
        t[14] = aes_sbox[st[6]];  t[15] = aes_sbox[st[11]];

        if (r < 9) {
            for (i = 0; i < 16; i += 4) {
                uint8_t a0 = t[i], a1 = t[i+1], a2 = t[i+2], a3 = t[i+3];
                uint8_t tx = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                st[i]   = (uint8_t)(a0 ^ tx ^ xtime((uint8_t)(a0 ^ a1)));
                st[i+1] = (uint8_t)(a1 ^ tx ^ xtime((uint8_t)(a1 ^ a2)));
                st[i+2] = (uint8_t)(a2 ^ tx ^ xtime((uint8_t)(a2 ^ a3)));
                st[i+3] = (uint8_t)(a3 ^ tx ^ xtime((uint8_t)(a3 ^ a0)));
            }
        } else {
            memcpy(st, t, 16);
        }

        /* Next round key */
        rk[0] ^= (uint8_t)(aes_sbox[rk[13]] ^ rcon[r]);
        rk[1] ^= aes_sbox[rk[14]];
        rk[2] ^= aes_sbox[rk[15]];
        rk[3] ^= aes_sbox[rk[12]];
        for (i = 4; i < 16; i++) rk[i] ^= rk[i - 4];
        for (i = 0; i < 16; i++) st[i] ^= rk[i];
    }
    memcpy(out, st, 16);
}

static void ghash_mul(uint8_t x[16], const uint8_t h[16])
{
    uint8_t z[16], v[16];
    int i, j;
    memset(z, 0, 16);
    memcpy(v, h, 16);
    for (i = 0; i < 128; i++) {
        if ((x[i >> 3] >> (7 - (i & 7))) & 1u) {
            for (j = 0; j < 16; j++) z[j] ^= v[j];
        }
        {
            uint8_t lsb = (uint8_t)(v[15] & 1u);
            for (j = 15; j > 0; j--) {
                v[j] = (uint8_t)((v[j] >> 1) | ((v[j - 1] & 1u) << 7));
            }
            v[0] >>= 1;
            if (lsb) v[0] ^= 0xE1u;
        }
    }
    memcpy(x, z, 16);
}

static void ghash_update(uint8_t y[16], const uint8_t h[16], const uint8_t *data, uint32_t len)
{
    uint32_t pos = 0u, j;
    while (pos < len) {
        uint32_t chunk = (len - pos >= 16u) ? 16u : (len - pos);
        for (j = 0u; j < chunk; j++) y[j] ^= data[pos + j];
        ghash_mul(y, h);
        pos += chunk;
    }
}

static void aes_ctr_xor(const uint8_t key[16], const uint8_t j0[16],
                        const uint8_t *in, uint32_t len, uint8_t *out)
{
    uint8_t ctr[16], ks[16];
    uint32_t pos = 0u, i, c = 2u;
    memcpy(ctr, j0, 12);
    while (pos < len) {
        uint32_t chunk = (len - pos >= 16u) ? 16u : (len - pos);
        ctr[12] = (uint8_t)(c >> 24);
        ctr[13] = (uint8_t)(c >> 16);
        ctr[14] = (uint8_t)(c >> 8);
        ctr[15] = (uint8_t)(c);
        pano5250_aes128_encrypt_block(key, ctr, ks);
        for (i = 0u; i < chunk; i++) out[pos + i] = (uint8_t)(in[pos + i] ^ ks[i]);
        pos += chunk;
        c++;
    }
}

static void compute_gcm_tag(const uint8_t key[16], const uint8_t iv[12],
                            const uint8_t *aad, uint32_t aad_len,
                            const uint8_t *ct, uint32_t ct_len,
                            uint8_t tag[16])
{
    uint8_t zero[16], h[16], j0[16], s[16], lens[16], ej0[16];
    uint64_t ab = (uint64_t)aad_len * 8u;
    uint64_t cb = (uint64_t)ct_len * 8u;
    int i;
    memset(zero, 0, 16);
    memset(s, 0, 16);
    pano5250_aes128_encrypt_block(key, zero, h);
    memcpy(j0, iv, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    ghash_update(s, h, aad, aad_len);
    ghash_update(s, h, ct, ct_len);
    for (i = 0; i < 8; i++) {
        lens[7 - i]  = (uint8_t)(ab >> (i * 8));
        lens[15 - i] = (uint8_t)(cb >> (i * 8));
    }
    ghash_update(s, h, lens, 16);
    pano5250_aes128_encrypt_block(key, j0, ej0);
    for (i = 0; i < 16; i++) tag[i] = (uint8_t)(s[i] ^ ej0[i]);
}

int pano5250_aes128_gcm_encrypt(const uint8_t key[16], const uint8_t iv[12],
                                const uint8_t *aad, uint32_t aad_len,
                                const uint8_t *pt, uint32_t pt_len,
                                uint8_t *ct, uint8_t tag[16])
{
    uint8_t j0[16];
    memcpy(j0, iv, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    if (pt_len > 0u) aes_ctr_xor(key, j0, pt, pt_len, ct);
    compute_gcm_tag(key, iv, aad, aad_len, ct, pt_len, tag);
    return 0;
}

int pano5250_aes128_gcm_decrypt(const uint8_t key[16], const uint8_t iv[12],
                                const uint8_t *aad, uint32_t aad_len,
                                const uint8_t *ct, uint32_t ct_len,
                                const uint8_t tag[16], uint8_t *pt)
{
    uint8_t calc[16], j0[16], diff = 0u;
    int i;
    compute_gcm_tag(key, iv, aad, aad_len, ct, ct_len, calc);
    for (i = 0; i < 16; i++) diff |= (uint8_t)(calc[i] ^ tag[i]);
    if (diff != 0u) return -1;
    memcpy(j0, iv, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    if (ct_len > 0u) aes_ctr_xor(key, j0, ct, ct_len, pt);
    return 0;
}

/* ---------------------------------------------------------------------- */
/* TLS 1.2 Record Layer & Certificate Pinning (TN5250S Port 992)          */
/* ---------------------------------------------------------------------- */
void tls12_init(tls12_session_t *s, const uint8_t c_key[16], const uint8_t s_key[16],
                const uint8_t c_iv[4], const uint8_t s_iv[4])
{
    memset(s, 0, sizeof(*s));
    memcpy(s->client_key, c_key, 16);
    memcpy(s->server_key, s_key, 16);
    memcpy(s->client_iv, c_iv, 4);
    memcpy(s->server_iv, s_iv, 4);
}

void tls12_set_cert_pin(tls12_session_t *s, const uint8_t sha256_pin[32])
{
    memcpy(s->pin_sha256, sha256_pin, 32);
    s->pin_enabled = 1u;
}

int tls12_verify_cert_pin(const tls12_session_t *s, const uint8_t *cert_der, uint32_t cert_len)
{
    uint8_t digest[32], diff = 0u;
    int i;
    if (!s->pin_enabled) return 0;
    pano5250_sha256(cert_der, cert_len, digest);
    for (i = 0; i < 32; i++) diff |= (uint8_t)(digest[i] ^ s->pin_sha256[i]);
    return (diff == 0u) ? 0 : -1;
}

static void make_aad(uint64_t seq, uint8_t type, uint16_t len, uint8_t aad[13])
{
    int i;
    for (i = 0; i < 8; i++) aad[7 - i] = (uint8_t)(seq >> (i * 8));
    aad[8]  = type;
    aad[9]  = 0x03u;
    aad[10] = 0x03u; /* TLS 1.2 */
    aad[11] = (uint8_t)(len >> 8);
    aad[12] = (uint8_t)(len & 0xFFu);
}

int tls12_wrap_record(tls12_session_t *s, uint8_t content_type,
                      const uint8_t *pt, uint16_t pt_len,
                      uint8_t *rec_out, uint16_t rec_max)
{
    uint8_t iv[12], aad[13], tag[16];
    uint16_t frag_len = (uint16_t)(8u + pt_len + 16u);
    int i;
    if ((uint32_t)5u + frag_len > rec_max) return -1;

    rec_out[0] = content_type;
    rec_out[1] = 0x03u;
    rec_out[2] = 0x03u;
    rec_out[3] = (uint8_t)(frag_len >> 8);
    rec_out[4] = (uint8_t)(frag_len & 0xFFu);
    for (i = 0; i < 8; i++) rec_out[5 + 7 - i] = (uint8_t)(s->tx_seq >> (i * 8));

    memcpy(iv, s->client_iv, 4);
    memcpy(iv + 4, rec_out + 5, 8);
    make_aad(s->tx_seq, content_type, pt_len, aad);
    pano5250_aes128_gcm_encrypt(s->client_key, iv, aad, 13u, pt, pt_len, rec_out + 13, tag);
    memcpy(rec_out + 13 + pt_len, tag, 16);
    s->tx_seq++;
    return (int)(5u + frag_len);
}

int tls12_unwrap_record(tls12_session_t *s, const uint8_t *rec, uint16_t rec_len,
                        uint8_t *content_type_out, uint8_t *pt_out, uint16_t pt_max)
{
    uint8_t iv[12], aad[13];
    uint16_t frag_len, pt_len;
    if (rec_len < 29u) return -1;
    frag_len = (uint16_t)(((uint16_t)rec[3] << 8) | rec[4]);
    if (frag_len < 24u || (uint16_t)(5u + frag_len) > rec_len) return -2;
    pt_len = (uint16_t)(frag_len - 24u);
    if (pt_len > pt_max) return -3;

    memcpy(iv, s->server_iv, 4);
    memcpy(iv + 4, rec + 5, 8);
    make_aad(s->rx_seq, rec[0], pt_len, aad);
    if (pano5250_aes128_gcm_decrypt(s->server_key, iv, aad, 13u,
                                    rec + 13, pt_len, rec + 13 + pt_len, pt_out) != 0) {
        return -4;
    }
    if (content_type_out) *content_type_out = rec[0];
    s->rx_seq++;
    return (int)pt_len;
}
