/* The Windows cryptography calls of include/bcrypt.h for the Linux build: SHA-1 and SHA-256 (FIPS 180-4), AES-128 decryption in CBC (FIPS 197,
 * SP 800-38A) and the system's random bytes. Only what the setup and the save states ask for.
 * Nearest existing: rcheevos' md5 and aes (third_party/rl_achievements) - encryption and MD5 only. */
#include <bcrypt.h>
#include <unistd.h>
#include <sys/random.h>

typedef struct { int kind; uint32_t h[8]; uint64_t n; uint8_t b[64]; } Sha; /* kind: 1 SHA-1, 256 SHA-256 */
typedef struct { uint8_t w[176]; } Aes;
static int k_sha1 = 1, k_sha256 = 256, k_aes = 3;

static uint32_t rol(uint32_t x, int n) { return x << n | x >> (32 - n); }
static uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void sha_block(Sha *s, const uint8_t *p)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[80], v[8];
    int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    memcpy(v, s->h, sizeof v);
    if (s->kind == 1) {
        for (; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        for (i = 0; i < 80; i++) {
            uint32_t f = i < 20 ? (v[1] & v[2]) | (~v[1] & v[3]) : i >= 40 && i < 60 ? (v[1] & v[2]) | (v[1] & v[3]) | (v[2] & v[3]) : v[1] ^ v[2] ^ v[3];
            uint32_t t = rol(v[0], 5) + f + v[4] + w[i] + (i < 20 ? 0x5a827999u : i < 40 ? 0x6ed9eba1u : i < 60 ? 0x8f1bbcdcu : 0xca62c1d6u);
            v[4] = v[3], v[3] = v[2], v[2] = rol(v[1], 30), v[1] = v[0], v[0] = t;
        }
        for (i = 0; i < 5; i++) s->h[i] += v[i];
        return;
    }
    for (; i < 64; i++) w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (i = 0; i < 64; i++) {
        uint32_t a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
        uint32_t b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 28), v[4] += a, v[0] = a + b;
    }
    for (i = 0; i < 8; i++) s->h[i] += v[i];
}

static void sha_start(Sha *s, int kind)
{
    static const uint32_t a[8] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    static const uint32_t b[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    s->kind = kind, s->n = 0;
    memcpy(s->h, kind == 1 ? a : b, sizeof s->h);
}
static void sha_add(Sha *s, const uint8_t *p, size_t n)
{
    size_t at = s->n % 64;
    s->n += n;
    if (at) {
        size_t k = 64 - at < n ? 64 - at : n;
        memcpy(s->b + at, p, k), p += k, n -= k;
        if (at + k < 64) return;
        sha_block(s, s->b);
    }
    for (; n >= 64; p += 64, n -= 64) sha_block(s, p);
    memcpy(s->b, p, n);
}
static void sha_end(Sha *s, uint8_t *out, size_t n)
{
    uint64_t bits = s->n * 8;
    uint8_t pad[72] = {0x80}, len[8];
    size_t i;
    for (i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_add(s, pad, (s->n % 64 < 56 ? 56 : 120) - s->n % 64);
    sha_add(s, len, 8);
    for (i = 0; i < n; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

static uint8_t g_box[256], g_inv[256];
static uint8_t mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    for (; b; b >>= 1, a = (uint8_t)(a << 1 ^ (a & 0x80 ? 0x1b : 0))) if (b & 1) r ^= a;
    return r;
}
static void boxes(void)
{
    uint8_t p = 1, q = 1;
    if (g_inv[0x63] == 0 && g_box[0] == 0x63) return;
    do { /* p runs over every value by times 3, q by its inverse */
        p = (uint8_t)(p ^ p << 1 ^ (p & 0x80 ? 0x1b : 0));
        q ^= (uint8_t)(q << 1), q ^= (uint8_t)(q << 2), q ^= (uint8_t)(q << 4);
        if (q & 0x80) q ^= 9;
        uint8_t x = (uint8_t)(q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4) ^ 0x63);
        g_box[p] = x, g_inv[x] = p;
    } while (p != 1);
    g_inv[0x63] = 0, g_box[0] = 0x63;
}

NTSTATUS BCryptGenerateSymmetricKey(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE *k, PUCHAR obj, ULONG no, PUCHAR key, ULONG n, ULONG flags)
{
    Aes *s = a == &k_aes && n == 16 ? (Aes *)malloc(sizeof *s) : NULL;
    uint8_t c = 1;
    (void)obj, (void)no, (void)flags;
    if (!s) return -1;
    boxes();
    memcpy(s->w, key, 16);
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, s->w + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t f = t[0];
            t[0] = g_box[t[1]] ^ c, t[1] = g_box[t[2]], t[2] = g_box[t[3]], t[3] = g_box[f], c = mul(c, 2);
        }
        for (int j = 0; j < 4; j++) s->w[i + j] = s->w[i + j - 16] ^ t[j];
    }
    return *k = s, 0;
}

NTSTATUS BCryptDecrypt(BCRYPT_KEY_HANDLE k, PUCHAR in, ULONG n, void *pad, PUCHAR iv, ULONG niv, PUCHAR out, ULONG no, ULONG *got, ULONG flags)
{
    static uint32_t t[4][256]; /* the inverse mix of each byte at each row */
    const uint8_t *w = ((const Aes *)k)->w;
    (void)pad, (void)flags;
    if (n % 16 || niv != 16 || no < n) return -1;
    if (!t[0][1])
        for (int i = 255; i >= 0; i--)
            for (int r = 0; r < 4; r++) {
                static const uint8_t m[4] = {14, 9, 13, 11};
                uint8_t b[4];
                for (int j = 0; j < 4; j++) b[j] = mul((uint8_t)i, m[(j - r + 4) % 4]);
                memcpy(&t[r][i], b, 4);
            }
    for (ULONG at = 0; at < n; at += 16) {
        uint8_t s[16], x[16], keep[16];
        memcpy(keep, in + at, 16);
        for (int i = 0; i < 16; i++) s[i] = keep[i] ^ w[160 + i];
        for (int round = 9; round >= 0; round--) {
            for (int i = 0; i < 16; i++) x[i] = g_inv[s[(i - 4 * (i % 4) + 16) % 16]] ^ w[16 * round + i];
            if (!round) { memcpy(s, x, 16); break; }
            for (int col = 0; col < 4; col++) {
                uint32_t v = t[0][x[4 * col]] ^ t[1][x[4 * col + 1]] ^ t[2][x[4 * col + 2]] ^ t[3][x[4 * col + 3]];
                memcpy(s + 4 * col, &v, 4);
            }
        }
        for (int i = 0; i < 16; i++) out[at + i] = s[i] ^ iv[i];
        memcpy(iv, keep, 16);
    }
    if (got) *got = n;
    return 0;
}
NTSTATUS BCryptDestroyKey(BCRYPT_KEY_HANDLE k) { return explicit_bzero(k, sizeof(Aes)), free(k), 0; }

NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *a, const wchar_t *name, const wchar_t *who, ULONG flags)
{
    (void)who, (void)flags;
    *a = !wcscmp(name, BCRYPT_SHA1_ALGORITHM) ? &k_sha1 : !wcscmp(name, BCRYPT_SHA256_ALGORITHM) ? &k_sha256 : !wcscmp(name, BCRYPT_AES_ALGORITHM) ? &k_aes : NULL;
    return *a ? 0 : -1;
}
NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE a, ULONG flags) { return (void)a, (void)flags, 0; }
NTSTATUS BCryptSetProperty(BCRYPT_ALG_HANDLE a, const wchar_t *name, PUCHAR v, ULONG n, ULONG flags) { return (void)name, (void)v, (void)n, (void)flags, a == &k_aes ? 0 : -1; }
NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *h, PUCHAR obj, ULONG no, PUCHAR secret, ULONG ns, ULONG flags)
{
    Sha *s = (a == &k_sha1 || a == &k_sha256) && !ns ? (Sha *)malloc(sizeof *s) : NULL;
    (void)obj, (void)no, (void)secret, (void)flags;
    if (!s) return -1;
    sha_start(s, *(int *)a);
    return *h = s, 0;
}
NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR in, ULONG n, ULONG flags) { return (void)flags, sha_add((Sha *)h, in, n), 0; }
NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG n, ULONG flags) { return (void)flags, n != (((Sha *)h)->kind == 1 ? 20u : 32u) ? -1 : (sha_end((Sha *)h, out, n), 0); }
NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h) { return free(h), 0; }
NTSTATUS BCryptHash(BCRYPT_ALG_HANDLE a, PUCHAR secret, ULONG ns, PUCHAR in, ULONG n, PUCHAR out, ULONG no)
{
    BCRYPT_HASH_HANDLE h;
    NTSTATUS r;
    if (BCryptCreateHash(a, &h, NULL, 0, secret, ns, 0) < 0) return -1;
    BCryptHashData(h, in, n, 0), r = BCryptFinishHash(h, out, no, 0);
    return BCryptDestroyHash(h), r;
}
NTSTATUS BCryptGenRandom(BCRYPT_ALG_HANDLE a, PUCHAR out, ULONG n, ULONG flags) { return (void)a, (void)flags, getrandom(out, n, 0) == (ssize_t)n ? 0 : -1; }
