/* The backup image in a card file. The file never takes more than SAVE_MAX_BLOCKS blocks, whatever is in the image.
 *
 * Everything is coded with an adaptive binary range coder. The 24 ghosts are most of the image: positions every 32
 * frames. They are predicted from the two positions before. When all of them together still do not fit, the ghosts (and
 * nothing else) are rounded, first to 2 units (a car is 30 wide), then to 4 and so on; the last level leaves only
 * zeros, so the search always ends. The rest of the image is
 * small enough to fit even without any compression. No KOS calls here, so that it can be tested on a PC. */
#define SAVE_MAX_BLOCKS 29
#define SAVE_MAX_PACKED (SAVE_MAX_BLOCKS * 512 - 128 - 512 - 32)       /* package header, icon, header of save.c */
#define SAVE_WORK_SIZE (12 * 1024)

enum { GHOST_FIRST = 0x108 + 3 * 0x9b4 + 4 * 4 + 3 * 16, GHOST_BLOCK = 4 + 0x802, GHOST_COUNT = 24, GHOST_RECORDS = 256 };

typedef struct {
    u16 prob[SAVE_WORK_SIZE / 2];
    u64 low;                                    /* writer */
    u32 range, code, cacheCount;
    u8 cache;
    bool writing;
    u8 *out;
    const u8 *in;
    u32 pos, end;
    bool bad;                                   /* read past the end, or no room to write */
    u32 work;
} Pack;

static void breathe(void);

static int code_bit(Pack *p, u32 slot, int bit)
{
    u16 *q = &p->prob[slot];
    u32 bound = (p->range >> 12) * *q;
    if (!p->writing) bit = p->code >= bound;
    if (bit) {
        if (p->writing) p->low += bound; else p->code -= bound;
        p->range -= bound;
        *q -= *q >> 5;
    } else {
        p->range = bound;
        *q += (4096 - *q) >> 5;
    }
    while (p->range < 1u << 24) {
        p->range <<= 8;
        if (!p->writing) {
            if (p->pos >= p->end) p->bad = true;
            p->code = p->code << 8 | (p->pos < p->end ? p->in[p->pos] : 0);
            p->pos++;
            continue;
        }
        if ((u32)p->low < 0xff000000u || p->low >> 32) {
            u8 carry = p->low >> 32, c = p->cache;
            do {
                if (p->pos < p->end) p->out[p->pos] = c + carry; else p->bad = true;
                p->pos++;
                c = 0xff;
            } while (--p->cacheCount);
            p->cache = p->low >> 24;
        }
        p->cacheCount++;
        p->low = (u32)p->low << 8;
    }
    if (++p->work == 4096) {
        p->work = 0;
        breathe();
    }
    return bit;
}

/* Probability slots */
enum { S_BYTE = 0, S_NUMBER = 8 * 256, S_KIND = S_NUMBER + 5 * 64, S_LEVEL, S_COUNT = S_LEVEL + 16, S_END = S_COUNT + 512 };

static int code_byte(Pack *p, int context, int value)
{
    int m = 1;
    for (int i = 7; i >= 0; i--) m = m * 2 + code_bit(p, S_BYTE + context * 256 + m, value >> i & 1);
    return m & 0xff;
}

/* A signed number of up to 18 bits: its length, the sign and the bits; field 0 to 4 */
static s32 code_number(Pack *p, int field, s32 value)
{
    u32 base = S_NUMBER + field * 64, a = value < 0 ? -value : value;
    int length = 0, want = 0;
    while (a >> want) want++;
    while (length < 19 && code_bit(p, base + length, length < want)) length++;
    if (length == 0) return 0;
    int negative = code_bit(p, base + 20, value < 0);
    u32 r = 1;
    for (int i = length - 2; i >= 0; i--) {
        int depth = length - 2 - i;
        r = r * 2 + code_bit(p, depth == 0 ? base + 24 + length : base + 44, a >> i & 1);
    }
    return negative ? -(s32)r : (s32)r;
}

static u16 pack_crc16(const u8 *d, u32 n)
{
    u32 crc = 0;
    while (n--) {
        crc ^= *d++;
        for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xa001 : 0);
    }
    return crc;
}

static s32 root(s32 v)
{
    s32 r = 0;
    while ((r + 1) * (r + 1) <= v) r++;
    return r;
}

/* One ghost: crc[4], size[2], records of { s16 x, y, z; s8 dx, dz }. (dx, dz) is a direction of length 64. */
static void code_ghost(Pack *p, u8 *g, int level)
{
    u32 n = p->writing ? (g[4] | g[5] << 8) / 8 : 0;
    u32 m = 1;
    for (int i = 8; i >= 0; i--) m = m * 2 + code_bit(p, S_COUNT + (m & 0x1ff), n >> i & 1);
    n = m & 0x1ff;
    if (n > GHOST_RECORDS) { p->bad = true; return; }
    if (!p->writing) {
        memset(g, 0, GHOST_BLOCK);
        g[4] = (u8)(n * 8);
        g[5] = n * 8 >> 8;
    }
    if (level == 15) level = 17;                /* nothing is left of any number */
    int turn = level < 7 ? level : level < 17 ? 7 : 9;
    s32 last[3] = { 0 }, step[3] = { 0 }, dx = 0, dz = 0;
    s32 half = level ? 1 << (level - 1) : 0, halfTurn = turn ? 1 << (turn - 1) : 0;
    for (u32 i = 0; i < n; i++) {
        u8 *r = g + 6 + i * 8;
        for (int k = 0; k < 3; k++) {
            s32 v = ((s16)(r[2 * k] | r[2 * k + 1] << 8) + half) >> level;
            s32 guess = last[k] + step[k];
            v = guess + code_number(p, k, v - guess);
            step[k] = i ? v - last[k] : 0;
            last[k] = v;
            if (v < -32768 || v > 32768) { p->bad = true; return; }
            s64 whole = (s64)v * (1 << level);
            if (whole > 32767) whole = 32767;
            r[2 * k] = (u8)whole;
            r[2 * k + 1] = whole >> 8;
        }
        s32 v = ((s8)r[6] + halfTurn) >> turn;
        dx += code_number(p, 3, v - dx);
        if (dx < -128 || dx > 128) { p->bad = true; return; }
        s32 x = dx * (1 << turn), left = x < -64 || x > 64 ? 0 : 4096 - x * x;
        s32 guess = left > 0 ? root(left) : 0;
        if (dz < 0) guess = -guess;
        guess >>= turn;
        v = ((s8)r[7] + halfTurn) >> turn;
        dz = guess + code_number(p, 4, v - guess);
        s32 z = dz * (1 << turn);
        r[6] = (u8)(x > 127 ? 127 : x);
        r[7] = (u8)(z > 127 ? 127 : z);
    }
    if (!p->writing) {
        u32 crc = pack_crc16(g + 4, GHOST_BLOCK - 4);
        for (int i = 0; i < 4; i++) g[i] = crc >> 8 * i;
    }
}

/* A block with a wrong checksum is refused by the game: the same as an empty one. */
static bool ghost_valid(const u8 *g)
{
    u32 n = g[4] | g[5] << 8, crc = pack_crc16(g + 4, GHOST_BLOCK - 4);
    return n <= GHOST_RECORDS * 8 && (g[0] | g[1] << 8 | g[2] << 16 | (u32)g[3] << 24) == crc;
}

static void code_bytes(Pack *p, u8 *d, u32 n)
{
    int before = 0;
    for (u32 i = 0; i < n; i++) {
        int context = (i & 3) + (before != 0 ? 4 : 0);
        before = code_byte(p, context, p->writing ? d[i] : 0);
        if (!p->writing) d[i] = before;
    }
}

static void code_image(Pack *p, u8 *image, u32 size, int level)
{
    for (u32 i = 0; i < S_END; i++) p->prob[i] = 2048;
    p->range = 0xffffffff;
    p->cacheCount = 1;
    p->low = 0;
    p->cache = 0;
    p->pos = p->work = 0;
    p->bad = false;
    if (!p->writing) {
        p->code = 0;
        for (int i = 0; i < 5; i++) p->code = p->code << 8 | (p->pos < p->end ? p->in[p->pos] : 0), p->pos++;
    }
    int m = 1;
    for (int i = 3; i >= 0; i--) m = m * 2 + code_bit(p, S_LEVEL + (m & 15), level >> i & 1);
    level = m & 15;
    code_bytes(p, image, GHOST_FIRST);
    for (int i = 0; i < GHOST_COUNT && !p->bad; i++) {
        u8 *g = image + GHOST_FIRST + i * GHOST_BLOCK;
        if (code_bit(p, S_KIND, p->writing ? ghost_valid(g) : 0)) code_ghost(p, g, level);
        else if (!p->writing) memset(g, 0xff, GHOST_BLOCK);
        breathe();
    }
    if (!p->writing) memset(image + GHOST_FIRST + GHOST_COUNT * GHOST_BLOCK, 0xff, size - GHOST_FIRST - GHOST_COUNT * GHOST_BLOCK);
    if (p->writing) {
        for (int i = 0; i < 5; i++) {                       /* the rest of low */
            if ((u32)p->low < 0xff000000u || p->low >> 32) {
                u8 carry = p->low >> 32, c = p->cache;
                do {
                    if (p->pos < p->end) p->out[p->pos] = c + carry; else p->bad = true;
                    p->pos++;
                    c = 0xff;
                } while (--p->cacheCount);
                p->cache = p->low >> 24;
            }
            p->cacheCount++;
            p->low = (u32)p->low << 8;
        }
    }
}

/* Packs image into out (SAVE_MAX_PACKED bytes). copy, another image, is for the ghosts as they will be read. */
static u32 save_pack(const u8 *image, u8 *copy, u32 size, u8 *out, Pack *p)
{
    for (int level = 0; level < 16; level++) {
        memcpy(copy, image, size);
        p->writing = true;
        p->out = out;
        p->end = SAVE_MAX_PACKED;
        code_image(p, copy, size, level);
        if (!p->bad) return p->pos;
    }
    return 0;                                   /* cannot happen */
}

static bool save_unpack(const u8 *in, u32 packed, u8 *image, u32 size, Pack *p)
{
    p->writing = false;
    p->in = in;
    p->end = packed;
    code_image(p, image, size, 0);
    return !p->bad && p->pos == packed;
}
