/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit tests for M7 SHA-256, HMAC, AES-128-GCM, and TLS 1.2 */

#include <stdio.h>
#include <string.h>
#include "pano5250_tls.h"

static int fails = 0;

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fails++;
    }
}

int main(void)
{
    /* 1. NIST FIPS-180-4 SHA-256("abc") */
    {
        static const uint8_t exp[32] = {
            0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
            0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
        };
        uint8_t got[32];
        pano5250_sha256((const uint8_t *)"abc", 3u, got);
        check("SHA-256 abc", memcmp(got, exp, 32) == 0);
    }

    /* 2. RFC 4231 HMAC-SHA256 Test Case 2 (key="Jefe", data="what do ya want for nothing?") */
    {
        static const uint8_t exp[32] = {
            0x5b,0xdc,0xc1,0x46,0xbf,0x60,0x75,0x4e,0x6a,0x04,0x24,0x26,0x08,0x95,0x75,0xc7,
            0x5a,0x00,0x3f,0x08,0x9d,0x27,0x39,0x83,0x9d,0xec,0x58,0xb9,0x64,0xec,0x38,0x43
        };
        uint8_t got[32];
        const char *msg = "what do ya want for nothing?";
        pano5250_hmac_sha256((const uint8_t *)"Jefe", 4u, (const uint8_t *)msg, 28u, got);
        check("HMAC-SHA256 RFC4231 TC2", memcmp(got, exp, 32) == 0);
    }

    /* 3. NIST FIPS-197 AES-128 block vector */
    {
        static const uint8_t key[16] = {
            0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c
        };
        static const uint8_t pt[16] = {
            0x32,0x43,0xf6,0xa8,0x88,0x5a,0x30,0x8d,0x31,0x31,0x98,0xa2,0xe0,0x37,0x07,0x34
        };
        static const uint8_t exp[16] = {
            0x39,0x25,0x84,0x1d,0x02,0xdc,0x09,0xfb,0xdc,0x11,0x85,0x97,0x19,0x6a,0x0b,0x32
        };
        uint8_t ct[16];
        pano5250_aes128_encrypt_block(key, pt, ct);
        check("AES-128 FIPS-197", memcmp(ct, exp, 16) == 0);
    }

    /* 4. NIST AES-128-GCM Test Case 2 (zero key, zero IV, 16B zero PT) */
    {
        static const uint8_t key[16] = {0};
        static const uint8_t iv[12]  = {0};
        static const uint8_t pt[16]  = {0};
        static const uint8_t exp_ct[16] = {
            0x03,0x88,0xda,0xce,0x60,0xb6,0xa3,0x92,0xf3,0x28,0xc2,0xb9,0x71,0xb2,0xfe,0x78
        };
        static const uint8_t exp_tag[16] = {
            0xab,0x6e,0x47,0xd4,0x2c,0xec,0x13,0xbd,0xf5,0x3a,0x67,0xb2,0x12,0x57,0xbd,0xdf
        };
        uint8_t ct[16], tag[16], dec[16];
        pano5250_aes128_gcm_encrypt(key, iv, NULL, 0, pt, 16, ct, tag);
        check("AES-128-GCM TC2 CT", memcmp(ct, exp_ct, 16) == 0);
        check("AES-128-GCM TC2 Tag", memcmp(tag, exp_tag, 16) == 0);
        check("AES-128-GCM TC2 Decrypt", pano5250_aes128_gcm_decrypt(key, iv, NULL, 0, ct, 16, tag, dec) == 0);
        tag[0] ^= 1u;
        check("AES-128-GCM Tamper Reject", pano5250_aes128_gcm_decrypt(key, iv, NULL, 0, ct, 16, tag, dec) != 0);
    }

    /* 5. TLS 1.2 cert fingerprint pin + TN5250S encrypted record round-trip */
    {
        tls12_session_t cli, srv;
        uint8_t key[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
        uint8_t iv[4]   = {0xA0,0xB0,0xC0,0xD0};
        uint8_t cert[8] = "AS400CRT";
        uint8_t pin[32];
        uint8_t rec[128], pt_out[64], ctype = 0;
        int rlen, plen;

        pano5250_sha256(cert, 8, pin);
        tls12_init(&cli, key, key, iv, iv);
        tls12_init(&srv, key, key, iv, iv);
        tls12_set_cert_pin(&cli, pin);
        check("Cert pin accept", tls12_verify_cert_pin(&cli, cert, 8) == 0);
        cert[0] ^= 1u;
        check("Cert pin reject", tls12_verify_cert_pin(&cli, cert, 8) != 0);

        rlen = tls12_wrap_record(&cli, TLS_REC_APPDATA, (const uint8_t *)"TN5250S!", 8, rec, sizeof(rec));
        plen = tls12_unwrap_record(&srv, rec, (uint16_t)rlen, &ctype, pt_out, sizeof(pt_out));
        check("TLS12 record round-trip", plen == 8 && ctype == TLS_REC_APPDATA && memcmp(pt_out, "TN5250S!", 8) == 0);
    }

    printf("Pano5250 M7 TLS & Crypto test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
