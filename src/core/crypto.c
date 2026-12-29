#include "core.h"
#include <ctype.h>

#ifdef _WIN32
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__)
#include <uuid/uuid.h>
#else
#include <sys/sysmacros.h>
#endif

/* -------------------------------------------------------------------- DES */

static const int DES_IP[64] = {58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4,
                               62, 54, 46, 38, 30, 22, 14, 6, 64, 56, 48, 40, 32, 24, 16, 8,
                               57, 49, 41, 33, 25, 17, 9,  1, 59, 51, 43, 35, 27, 19, 11, 3,
                               61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7};
static const int DES_FP[64] = {40, 8, 48, 16, 56, 24, 64, 32, 39, 7, 47, 15, 55, 23, 63, 31,
                               38, 6, 46, 14, 54, 22, 62, 30, 37, 5, 45, 13, 53, 21, 61, 29,
                               36, 4, 44, 12, 52, 20, 60, 28, 35, 3, 43, 11, 51, 19, 59, 27,
                               34, 2, 42, 10, 50, 18, 58, 26, 33, 1, 41, 9, 49, 17, 57, 25};
static const int DES_E[48] = {32, 1,  2,  3,  4,  5,  4,  5,  6,  7,  8,  9,  8,  9,  10, 11,
                              12, 13, 12, 13, 14, 15, 16, 17, 16, 17, 18, 19, 20, 21, 20, 21,
                              22, 23, 24, 25, 24, 25, 26, 27, 28, 29, 28, 29, 30, 31, 32, 1};
static const int DES_P[32] = {16, 7, 20, 21, 29, 12, 28, 17, 1,  15, 23, 26, 5,  18, 31, 10,
                              2,  8, 24, 14, 32, 27, 3,  9,  19, 13, 30, 6,  22, 11, 4,  25};
static const int DES_PC1[56] = {57, 49, 41, 33, 25, 17, 9,  1,  58, 50, 42, 34, 26, 18,
                                10, 2,  59, 51, 43, 35, 27, 19, 11, 3,  60, 52, 44, 36,
                                63, 55, 47, 39, 31, 23, 15, 7,  62, 54, 46, 38, 30, 22,
                                14, 6,  61, 53, 45, 37, 29, 21, 13, 5,  28, 20, 12, 4};
static const int DES_PC2[48] = {14, 17, 11, 24, 1,  5,  3,  28, 15, 6,  21, 10, 23, 19, 12, 4,
                                26, 8,  16, 7,  27, 20, 13, 2,  41, 52, 31, 37, 47, 55, 30, 40,
                                51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32};
static const int DES_SHIFT[16] = {1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1};
static const unsigned char DES_S[8][64] = {
    {14, 4, 13, 1, 2, 15, 11, 8, 3, 10, 6, 12, 5, 9, 0, 7, 0, 15, 7, 4, 14, 2, 13, 1, 10, 6, 12, 11, 9, 5,
     3, 8, 4, 1, 14, 8, 13, 6, 2, 11, 15, 12, 9, 7, 3, 10, 5, 0, 15, 12, 8, 2, 4, 9, 1, 7, 5, 11, 3, 14,
     10, 0, 6, 13},
    {15, 1, 8, 14, 6, 11, 3, 4, 9, 7, 2, 13, 12, 0, 5, 10, 3, 13, 4, 7, 15, 2, 8, 14, 12, 0, 1, 10, 6, 9,
     11, 5, 0, 14, 7, 11, 10, 4, 13, 1, 5, 8, 12, 6, 9, 3, 2, 15, 13, 8, 10, 1, 3, 15, 4, 2, 11, 6, 7, 12,
     0, 5, 14, 9},
    {10, 0, 9, 14, 6, 3, 15, 5, 1, 13, 12, 7, 11, 4, 2, 8, 13, 7, 0, 9, 3, 4, 6, 10, 2, 8, 5, 14, 12, 11,
     15, 1, 13, 6, 4, 9, 8, 15, 3, 0, 11, 1, 2, 12, 5, 10, 14, 7, 1, 10, 13, 0, 6, 9, 8, 7, 4, 15, 14, 3,
     11, 5, 2, 12},
    {7, 13, 14, 3, 0, 6, 9, 10, 1, 2, 8, 5, 11, 12, 4, 15, 13, 8, 11, 5, 6, 15, 0, 3, 4, 7, 2, 12, 1, 10,
     14, 9, 10, 6, 9, 0, 12, 11, 7, 13, 15, 1, 3, 14, 5, 2, 8, 4, 3, 15, 0, 6, 10, 1, 13, 8, 9, 4, 5, 11,
     12, 7, 2, 14},
    {2, 12, 4, 1, 7, 10, 11, 6, 8, 5, 3, 15, 13, 0, 14, 9, 14, 11, 2, 12, 4, 7, 13, 1, 5, 0, 15, 10, 3, 9,
     8, 6, 4, 2, 1, 11, 10, 13, 7, 8, 15, 9, 12, 5, 6, 3, 0, 14, 11, 8, 12, 7, 1, 14, 2, 13, 6, 15, 0, 9,
     10, 4, 5, 3},
    {12, 1, 10, 15, 9, 2, 6, 8, 0, 13, 3, 4, 14, 7, 5, 11, 10, 15, 4, 2, 7, 12, 9, 5, 6, 1, 13, 14, 0, 11,
     3, 8, 9, 14, 15, 5, 2, 8, 12, 3, 7, 0, 4, 10, 1, 13, 11, 6, 4, 3, 2, 12, 9, 5, 15, 10, 11, 14, 1, 7,
     6, 0, 8, 13},
    {4, 11, 2, 14, 15, 0, 8, 13, 3, 12, 9, 7, 5, 10, 6, 1, 13, 0, 11, 7, 4, 9, 1, 10, 14, 3, 5, 12, 2, 15,
     8, 6, 1, 4, 11, 13, 12, 3, 7, 14, 10, 15, 6, 8, 0, 5, 9, 2, 6, 11, 13, 8, 1, 4, 10, 7, 9, 5, 0, 15,
     14, 2, 3, 12},
    {13, 2, 8, 4, 6, 15, 11, 1, 10, 9, 3, 14, 5, 0, 12, 7, 1, 15, 13, 8, 10, 3, 7, 4, 12, 5, 6, 11, 0, 14,
     9, 2, 7, 11, 4, 1, 9, 12, 14, 2, 0, 6, 10, 13, 15, 3, 5, 8, 2, 1, 14, 7, 4, 10, 8, 13, 15, 12, 9, 0,
     3, 5, 6, 11}};

/* Extract 1-based bit positions from a 64-bit big-endian bit string into the low bits of result. */
static uint64_t des_perm(uint64_t in, int in_bits, const int *table, int out_bits) {
    uint64_t out = 0;
    for (int i = 0; i < out_bits; i++) {
        int pos = table[i];
        uint64_t bit = (in >> (in_bits - pos)) & 1u;
        out = (out << 1) | bit;
    }
    return out;
}

static void des_subkeys(const unsigned char key[8], uint64_t sub[16]) {
    uint64_t k = 0;
    for (int i = 0; i < 8; i++)
        k = (k << 8) | key[i];
    uint64_t k56 = des_perm(k, 64, DES_PC1, 56);
    uint32_t c = (uint32_t)(k56 >> 28) & 0x0FFFFFFFu;
    uint32_t d = (uint32_t)(k56 & 0x0FFFFFFFu);
    for (int r = 0; r < 16; r++) {
        int s = DES_SHIFT[r];
        c = ((c << s) | (c >> (28 - s))) & 0x0FFFFFFFu;
        d = ((d << s) | (d >> (28 - s))) & 0x0FFFFFFFu;
        uint64_t cd = ((uint64_t)c << 28) | d;
        sub[r] = des_perm(cd, 56, DES_PC2, 48);
    }
}

static uint32_t des_f(uint32_t r, uint64_t subkey) {
    uint64_t exp = des_perm(r, 32, DES_E, 48) ^ subkey;
    uint32_t s_out = 0;
    for (int i = 0; i < 8; i++) {
        int chunk = (int)((exp >> (42 - 6 * i)) & 0x3F);
        int row = ((chunk & 0x20) >> 4) | (chunk & 1);
        int col = (chunk >> 1) & 0x0F;
        s_out = (s_out << 4) | DES_S[i][row * 16 + col];
    }
    return (uint32_t)des_perm(s_out, 32, DES_P, 32);
}

static void des_block(const unsigned char in[8], unsigned char out[8], const uint64_t sub[16]) {
    uint64_t block = 0;
    for (int i = 0; i < 8; i++)
        block = (block << 8) | in[i];
    uint64_t ip = des_perm(block, 64, DES_IP, 64);
    uint32_t l = (uint32_t)(ip >> 32), r = (uint32_t)ip;
    for (int i = 0; i < 16; i++) {
        uint32_t next = l ^ des_f(r, sub[i]);
        l = r;
        r = next;
    }
    uint64_t pre = ((uint64_t)r << 32) | l;
    uint64_t fp = des_perm(pre, 64, DES_FP, 64);
    for (int i = 0; i < 8; i++)
        out[i] = (unsigned char)(fp >> (56 - 8 * i));
}

/* Reproduce the portal DES/ECB/PKCS7 password encoding (key = first 8 bytes of the seed). */
int nsu_des_password_hex(const char *account, const char *password, char *out, size_t cap) {
    char seed[1100], keybuf[16];
    unsigned char key[8], plain[2048], block[8], encrypted[2048];
    uint64_t sub[16];
    size_t alen = strlen(account), plen = strlen(password), padded, used = 0;
    const char *tail = account + (alen > 4 ? alen - 4 : 0);
    int n = snprintf(seed, sizeof(seed), "%s%s12345678", tail, account);
    if (n < 0 || (size_t)n >= sizeof(seed))
        return 0;
    memset(keybuf, 0, sizeof(keybuf));
    memcpy(keybuf, seed, strlen(seed) < 8 ? strlen(seed) : 8);
    memcpy(key, keybuf, 8);
    des_subkeys(key, sub);
    if (plen >= sizeof(plain) - 8)
        return 0;
    memcpy(plain, password, plen);
    padded = plen;
    unsigned char pad = (unsigned char)(8 - (plen % 8));
    for (unsigned i = 0; i < pad; i++)
        plain[padded++] = pad;
    for (size_t off = 0; off < padded; off += 8) {
        des_block(plain + off, block, sub);
        memcpy(encrypted + off, block, 8);
    }
    if (cap < padded * 2 + 1)
        return 0;
    for (size_t i = 0; i < padded; i++)
        used += (size_t)snprintf(out + used, cap - used, "%02x", encrypted[i]);
    nsu_secure_zero(seed, sizeof(seed));
    nsu_secure_zero(keybuf, sizeof(keybuf));
    nsu_secure_zero(plain, sizeof(plain));
    return 1;
}

/* ----------------------------------------------------------------- SHA-256 */

static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void nsu_sha256(const unsigned char *data, size_t len, unsigned char out[32]) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t tail[128];
    size_t total = len, off = 0, tail_len = 0;
    uint32_t w[64];
    const uint8_t *p;
    while (off + 64 <= len) {
        p = data + off;
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
                   ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
        off += 64;
    }
    tail_len = len - off;
    if (tail_len)
        memcpy(tail, data + off, tail_len);
    tail[tail_len] = 0x80;
    size_t pad_len = tail_len + 1;
    size_t block_bytes = pad_len <= 56 ? 64 : 128;
    memset(tail + pad_len, 0, block_bytes - pad_len);
    uint64_t bits = (uint64_t)total * 8;
    for (int i = 0; i < 8; i++)
        tail[block_bytes - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t boff = 0; boff < block_bytes; boff += 64) {
        p = tail + boff;
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
                   ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)h[i];
    }
}

/* ----------------------------------------------------------- ChaCha20-Poly1305 */

static uint32_t load32_le(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void store32_le(unsigned char *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t rotl32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

#define CHACHA_QR(a, b, c, d)                                                                \
    do {                                                                                     \
        a += b; d ^= a; d = rotl32(d, 16);                                                   \
        c += d; b ^= c; b = rotl32(b, 12);                                                   \
        a += b; d ^= a; d = rotl32(d, 8);                                                    \
        c += d; b ^= c; b = rotl32(b, 7);                                                    \
    } while (0)

static void chacha_block(const unsigned char key[32], uint32_t counter, const unsigned char nonce[12],
                         unsigned char out[64]) {
    uint32_t state[16], x[16];
    state[0] = 0x61707865; state[1] = 0x3320646e; state[2] = 0x79622d32; state[3] = 0x6b206574;
    for (int i = 0; i < 8; i++)
        state[4 + i] = load32_le(key + i * 4);
    state[12] = counter;
    state[13] = load32_le(nonce);
    state[14] = load32_le(nonce + 4);
    state[15] = load32_le(nonce + 8);
    memcpy(x, state, sizeof(x));
    for (int i = 0; i < 10; i++) {
        CHACHA_QR(x[0], x[4], x[8], x[12]);
        CHACHA_QR(x[1], x[5], x[9], x[13]);
        CHACHA_QR(x[2], x[6], x[10], x[14]);
        CHACHA_QR(x[3], x[7], x[11], x[15]);
        CHACHA_QR(x[0], x[5], x[10], x[15]);
        CHACHA_QR(x[1], x[6], x[11], x[12]);
        CHACHA_QR(x[2], x[7], x[8], x[13]);
        CHACHA_QR(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; i++)
        store32_le(out + i * 4, x[i] + state[i]);
}

static void chacha_xor(const unsigned char key[32], uint32_t counter, const unsigned char nonce[12],
                       const unsigned char *in, unsigned char *out, size_t len) {
    unsigned char block[64];
    uint32_t c = counter;
    while (len > 0) {
        chacha_block(key, c++, nonce, block);
        size_t take = len < 64 ? len : 64;
        for (size_t i = 0; i < take; i++)
            out[i] = in[i] ^ block[i];
        in += take;
        out += take;
        len -= take;
    }
}

typedef struct {
    uint32_t r[5], h[5], pad[4];
} PolyState;

static void poly_init(PolyState *st, const unsigned char key[32]) {
    st->r[0] = load32_le(key + 0) & 0x3ffffff;
    st->r[1] = (load32_le(key + 3) >> 2) & 0x3ffff03;
    st->r[2] = (load32_le(key + 6) >> 4) & 0x3ffc0ff;
    st->r[3] = (load32_le(key + 9) >> 6) & 0x3f03fff;
    st->r[4] = (load32_le(key + 12) >> 8) & 0x00fffff;
    memset(st->h, 0, sizeof(st->h));
    for (int i = 0; i < 4; i++)
        st->pad[i] = load32_le(key + 16 + i * 4);
}

static void poly_blocks(PolyState *st, const unsigned char *m, size_t bytes, uint32_t hibit) {
    uint32_t r0 = st->r[0], r1 = st->r[1], r2 = st->r[2], r3 = st->r[3], r4 = st->r[4];
    uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    while (bytes >= 16) {
        h0 += load32_le(m + 0) & 0x3ffffff;
        h1 += (load32_le(m + 3) >> 2) & 0x3ffffff;
        h2 += (load32_le(m + 6) >> 4) & 0x3ffffff;
        h3 += (load32_le(m + 9) >> 6) & 0x3ffffff;
        h4 += (load32_le(m + 12) >> 8) | hibit;
        uint64_t d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 + (uint64_t)h3 * s2 +
                      (uint64_t)h4 * s1;
        uint64_t d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 + (uint64_t)h3 * s3 +
                      (uint64_t)h4 * s2;
        uint64_t d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 + (uint64_t)h3 * s4 +
                      (uint64_t)h4 * s3;
        uint64_t d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 + (uint64_t)h3 * r0 +
                      (uint64_t)h4 * s4;
        uint64_t d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 + (uint64_t)h3 * r1 +
                      (uint64_t)h4 * r0;
        uint32_t c;
        c = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & 0x3ffffff;
        d1 += c; c = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & 0x3ffffff;
        d2 += c; c = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & 0x3ffffff;
        d3 += c; c = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & 0x3ffffff;
        d4 += c; c = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & 0x3ffffff;
        h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
        m += 16;
        bytes -= 16;
    }
    st->h[0] = h0; st->h[1] = h1; st->h[2] = h2; st->h[3] = h3; st->h[4] = h4;
}

static void poly_update(PolyState *st, const unsigned char *m, size_t bytes) {
    size_t full = bytes & ~(size_t)15;
    if (full) {
        poly_blocks(st, m, full, 1u << 24);
        m += full;
        bytes -= full;
    }
    if (bytes) {
        unsigned char buf[16];
        memset(buf, 0, sizeof(buf));
        memcpy(buf, m, bytes);
        buf[bytes] = 1;
        poly_blocks(st, buf, 16, 0);
    }
}

static void poly_finish(PolyState *st, unsigned char mac[16]) {
    uint32_t h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    uint32_t c;
    c = h1 >> 26; h1 &= 0x3ffffff; h2 += c; c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c; c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    uint32_t g4 = h4 + c - (1u << 26);
    uint32_t mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
    uint64_t f0 = ((uint64_t)h0 | ((uint64_t)h1 << 26)) + st->pad[0];
    uint64_t f1 = ((uint64_t)(h1 >> 6) | ((uint64_t)h2 << 20)) + st->pad[1] + (f0 >> 32);
    uint64_t f2 = ((uint64_t)(h2 >> 12) | ((uint64_t)h3 << 14)) + st->pad[2] + (f1 >> 32);
    uint64_t f3 = ((uint64_t)(h3 >> 18) | ((uint64_t)h4 << 8)) + st->pad[3] + (f2 >> 32);
    store32_le(mac + 0, (uint32_t)f0);
    store32_le(mac + 4, (uint32_t)f1);
    store32_le(mac + 8, (uint32_t)f2);
    store32_le(mac + 12, (uint32_t)f3);
}

static void aead_tag(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *ct,
                     size_t len, unsigned char tag[16]) {
    unsigned char polykey[64];
    PolyState st;
    size_t pad = (16 - (len % 16)) % 16;
    size_t total = len + pad + 16;
    unsigned char *msg = (unsigned char *)malloc(total ? total : 1);
    chacha_block(key, 0, nonce, polykey);
    if (!msg) {
        memset(tag, 0, 16);
        return;
    }
    memcpy(msg, ct, len);
    memset(msg + len, 0, pad);
    memset(msg + len + pad, 0, 16);
    for (int i = 0; i < 8; i++)
        msg[len + pad + 8 + i] = (unsigned char)((uint64_t)len >> (8 * i));
    poly_init(&st, polykey);
    poly_update(&st, msg, total);
    poly_finish(&st, tag);
    nsu_secure_zero(polykey, sizeof(polykey));
    free(msg);
}

/* Seal: nonce(12) || ciphertext || tag(16). AAD is empty. */
int nsu_seal(const unsigned char key[32], const unsigned char *plain, size_t len, unsigned char *out,
             size_t *out_len) {
    unsigned char nonce[12], tag[16];
    if (!nsu_random_bytes(nonce, sizeof(nonce)))
        return 0;
    memcpy(out, nonce, 12);
    chacha_xor(key, 1, nonce, plain, out + 12, len);
    aead_tag(key, nonce, out + 12, len, tag);
    memcpy(out + 12 + len, tag, 16);
    if (out_len)
        *out_len = 12 + len + 16;
    return 1;
}

int nsu_open(const unsigned char key[32], const unsigned char *in, size_t len, unsigned char *plain,
             size_t *plain_len) {
    if (len < 32)
        return 0;
    size_t clen = len - 28;
    const unsigned char *nonce = in, *ct = in + 12, *tag = in + 12 + clen;
    unsigned char expect[16];
    aead_tag(key, nonce, ct, clen, expect);
    unsigned char diff = 0;
    for (int i = 0; i < 16; i++)
        diff |= (unsigned char)(expect[i] ^ tag[i]);
    if (diff)
        return 0;
    chacha_xor(key, 1, nonce, ct, plain, clen);
    if (plain_len)
        *plain_len = clen;
    return 1;
}

int nsu_random_bytes(unsigned char *out, size_t n) {
#ifdef _WIN32
    return BCryptGenRandom(NULL, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    size_t got;
    if (!f)
        return 0;
    got = fread(out, 1, n, f);
    fclose(f);
    return got == n;
#endif
}

/* Derive a per-machine, per-user key for encrypted config files on Unix-like systems. */
int nsu_machine_key(unsigned char key[32]) {
    unsigned char material[256];
    size_t used = 0;
    const char *salt = "NSU-NetLogin config key v2";
    memcpy(material, salt, strlen(salt));
    used += strlen(salt);
#ifdef _WIN32
    {
        char name[256];
        DWORD n = sizeof(name);
        if (!GetComputerNameA(name, &n))
            return 0;
        memcpy(material + used, name, n);
        used += n;
    }
#elif defined(__APPLE__)
    {
        uuid_t id;
        struct timespec wait = {5, 0};
        if (gethostuuid(id, &wait) != 0)
            return 0;
        memcpy(material + used, id, sizeof(id));
        used += sizeof(id);
    }
#else
    {
        const char *paths[] = {"/etc/machine-id", "/var/lib/dbus/machine-id"};
        char mid[128] = {0};
        for (int i = 0; i < 2 && !mid[0]; i++) {
            size_t n = 0;
            if (nsu_read_file(paths[i], mid, sizeof(mid) - 1, &n) && n > 0)
                mid[n] = '\0';
        }
        if (!mid[0])
            return 0;
        size_t n = strlen(mid);
        while (n && (mid[n - 1] == '\n' || mid[n - 1] == '\r'))
            mid[--n] = '\0';
        memcpy(material + used, mid, n);
        used += n;
    }
#endif
    {
        char uid[32];
        unsigned id = 0;
#ifndef _WIN32
        id = (unsigned)getuid();
#endif
        int n = snprintf(uid, sizeof(uid), ":%u", id);
        if (n > 0)
            memcpy(material + used, uid, (size_t)n);
        used += (size_t)(n > 0 ? n : 0);
    }
    nsu_sha256(material, used, key);
    nsu_secure_zero(material, sizeof(material));
    return 1;
}
