/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room TLS 1.2 / AES-128-GCM / SHA-256 / Cert Pin API */

#ifndef PANO5250_TLS_H
#define PANO5250_TLS_H

#include <stdint.h>

#define TLS_REC_CHANGE_CIPHER 20u
#define TLS_REC_ALERT         21u
#define TLS_REC_HANDSHAKE     22u
#define TLS_REC_APPDATA       23u

void pano5250_sha256(const uint8_t *data, uint32_t len, uint8_t out[32]);
void pano5250_hmac_sha256(const uint8_t *key, uint32_t key_len,
                          const uint8_t *data, uint32_t data_len,
                          uint8_t out[32]);
void pano5250_aes128_encrypt_block(const uint8_t key[16],
                                   const uint8_t in[16],
                                   uint8_t out[16]);
int pano5250_aes128_gcm_encrypt(const uint8_t key[16], const uint8_t iv[12],
                                const uint8_t *aad, uint32_t aad_len,
                                const uint8_t *pt, uint32_t pt_len,
                                uint8_t *ct, uint8_t tag[16]);
int pano5250_aes128_gcm_decrypt(const uint8_t key[16], const uint8_t iv[12],
                                const uint8_t *aad, uint32_t aad_len,
                                const uint8_t *ct, uint32_t ct_len,
                                const uint8_t tag[16], uint8_t *pt);

typedef struct {
    uint8_t  client_key[16];
    uint8_t  server_key[16];
    uint8_t  client_iv[4];
    uint8_t  server_iv[4];
    uint64_t tx_seq;
    uint64_t rx_seq;
    uint8_t  pin_sha256[32];
    uint8_t  pin_enabled;
} tls12_session_t;

void tls12_init(tls12_session_t *s, const uint8_t c_key[16], const uint8_t s_key[16],
                const uint8_t c_iv[4], const uint8_t s_iv[4]);
void tls12_set_cert_pin(tls12_session_t *s, const uint8_t sha256_pin[32]);
int tls12_verify_cert_pin(const tls12_session_t *s, const uint8_t *cert_der, uint32_t cert_len);
int tls12_wrap_record(tls12_session_t *s, uint8_t content_type,
                      const uint8_t *pt, uint16_t pt_len,
                      uint8_t *rec_out, uint16_t rec_max);
int tls12_unwrap_record(tls12_session_t *s, const uint8_t *rec, uint16_t rec_len,
                        uint8_t *content_type_out, uint8_t *pt_out, uint16_t pt_max);

#endif /* PANO5250_TLS_H */
