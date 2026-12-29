/* hdmenus.pak: sharper menu pictures, stored only as differences.
 * Each entry belongs to one picture of the game, found by the FNV-1a hash of its pixels.  The
 * stored data is (sharp picture - enlarged original), compressed and then scrambled with a key
 * made from the original's pixels, so it is of no use without the player's own game files.
 * Shared by the DLL (reader) and tools/mkpack.c (writer). */
#include <stdint.h>
#define HP_MAGIC 0x31504444u            /* "DDP1" */
typedef struct { uint32_t kind, hash; uint16_t w, h, ow, oh; uint32_t off, len; } HPENT;

/* k[] = two 64-bit hashes of the original's 15-bit colours */
static void hp_key(const uint16_t *o, int n, uint64_t k[2])
{
    int i;
    k[0] = 0xcbf29ce484222325ull; k[1] = 0x9e3779b97f4a7c15ull;
    for (i = 0; i < n; i++) {
        k[0] = (k[0] ^ (o[i] & 0x7fff)) * 0x100000001b3ull;
        k[1] = (k[1] + (o[i] & 0x7fff) + i) * 0xd6e8feb86659fd93ull; k[1] ^= k[1] >> 32;
    }
    k[1] |= 1;
}
static void hp_scramble(uint8_t *d, uint32_t n, uint64_t k[2])
{
    uint32_t i; uint64_t r = 0;
    for (i = 0; i < n; i++) {
        if (!(i & 7)) {                  /* xorshift128+ */
            uint64_t s1 = k[0], s0 = k[1];
            r = s0 + s1; k[0] = s0; s1 ^= s1 << 23; k[1] = s1 ^ s0 ^ (s1 >> 18) ^ (s0 >> 5);
        }
        d[i] ^= (uint8_t)(r >> ((i & 7) * 8));
    }
}
/* one row of the original enlarged to w x h (bilinear, whole numbers only), BGRA with A = 0 */
static void hp_base_row(const uint16_t *o, int ow, int oh, int w, int h, int y, uint8_t *out)
{
    int x, c, fy = (int)(((int64_t)(2 * y + 1) * oh * 128) / h) - 128, y0, y1;
    if (fy < 0) fy = 0;
    y0 = fy >> 8; fy &= 255; if (y0 > oh - 1) y0 = oh - 1; y1 = y0 + 1 < oh ? y0 + 1 : y0;
    for (x = 0; x < w; x++) {
        int fx = (int)(((int64_t)(2 * x + 1) * ow * 128) / w) - 128, x0, x1;
        if (fx < 0) fx = 0;
        x0 = fx >> 8; fx &= 255; if (x0 > ow - 1) x0 = ow - 1; x1 = x0 + 1 < ow ? x0 + 1 : x0;
        for (c = 0; c < 3; c++) {
            int s = c * 5;
            int a = (o[y0 * ow + x0] >> s) & 31, b = (o[y0 * ow + x1] >> s) & 31;
            int d = (o[y1 * ow + x0] >> s) & 31, e = (o[y1 * ow + x1] >> s) & 31;
            int v = (a * (256 - fx) + b * fx) * (256 - fy) + (d * (256 - fx) + e * fx) * fy;
            out[x * 4 + c] = (uint8_t)((v / 31 * 255) >> 16);
        }
        out[x * 4 + 3] = 0;
    }
}
static int hp_paeth(int a, int b, int c)
{
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}
